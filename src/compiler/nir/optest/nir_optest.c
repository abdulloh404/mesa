/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

#include "nir_optest.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

#include "util/bitscan.h"
#include "util/hash_table.h"
#include "util/rand_xor.h"
#include "nir_builder.h"
#include "nir_constant_expressions.h"

static uint64_t
bits_mask(unsigned bits)
{
   return bits >= 64 ? ~0ull : (1ull << bits) - 1;
}

static unsigned
type_bits(nir_alu_type type, unsigned bit_size)
{
   unsigned size = nir_alu_type_get_type_size(type);
   return size ? size : bit_size;
}

/* Whether the case is one of the wide vector opcodes (vec5+, ball/bany of
 * vec5+).  Their components don't interact, so they need each value in each
 * component rather than a cross product of them, and they're expensive to
 * compile and run with a modifier variant per source.
 */
static bool
case_is_wide(const struct nir_optest_case *c)
{
   const nir_op_info *info = &nir_op_infos[c->op];
   if (info->num_inputs > 4)
      return true;
   for (unsigned i = 0; i < info->num_inputs; i++) {
      if (info->input_sizes[i] > 4)
         return true;
   }
   return false;
}

static void
setup_layout(struct nir_optest_test *test, const struct nir_optest_case *c)
{
   const nir_op_info *info = &nir_op_infos[c->op];

   test->c = c;
   for (unsigned i = 0; i < info->num_inputs; i++) {
      test->src_bit_size[i] = type_bits(info->input_types[i], c->bit_size);
      test->src_components[i] = MAX2(info->input_sizes[i], 1);
   }
   test->dest_bit_size = type_bits(info->output_type, c->bit_size);
   test->dest_components = MAX2(info->output_size, 1);

   /* The unmodified opcode, then each modifier on each source that isn't
    * entirely constant (where the modifier would be constant-folded).  Only
    * inot makes sense for booleans, and nothing for floats.  The wide
    * opcodes only get them on their first source, since the narrower forms
    * of the opcodes cover the rest.
    */
   test->variants[0] = (struct nir_optest_variant){ NIR_OPTEST_MOD_NONE, 0 };
   test->num_variants = 1;
   unsigned slot = 0;
   unsigned num_mod_srcs = case_is_wide(c) ? 1 : info->num_inputs;
   for (unsigned i = 0; i < num_mod_srcs; i++) {
      uint32_t slots = BITFIELD_RANGE(slot, test->src_components[i]);
      slot += test->src_components[i];
      if ((c->const_slots & slots) == slots)
         continue;

      nir_alu_type base = nir_alu_type_get_base_type(info->input_types[i]);
      if (base == nir_type_float)
         continue;
      bool is_bool = base == nir_type_bool || test->src_bit_size[i] == 1;

      for (enum nir_optest_src_mod mod = NIR_OPTEST_MOD_INEG;
           mod <= NIR_OPTEST_MOD_INOT; mod++) {
         if (is_bool && mod != NIR_OPTEST_MOD_INOT)
            continue;
         assert(test->num_variants < NIR_OPTEST_MAX_VARIANTS);
         test->variants[test->num_variants++] =
            (struct nir_optest_variant){ mod, i };
      }
   }

   test->in_stride = c->num_slots * sizeof(uint64_t);
   test->out_stride =
      test->num_variants * test->dest_components * sizeof(uint64_t);
}

unsigned
nir_optest_mod_ops(enum nir_optest_src_mod mod, nir_op ops[2])
{
   switch (mod) {
   case NIR_OPTEST_MOD_NONE:
      return 0;
   case NIR_OPTEST_MOD_INEG:
      ops[0] = nir_op_ineg;
      return 1;
   case NIR_OPTEST_MOD_IABS:
      ops[0] = nir_op_iabs;
      return 1;
   case NIR_OPTEST_MOD_INEG_IABS:
      ops[0] = nir_op_iabs;
      ops[1] = nir_op_ineg;
      return 2;
   case NIR_OPTEST_MOD_INOT:
      ops[0] = nir_op_inot;
      return 1;
   }
   UNREACHABLE("bad modifier");
}

static void
compute_expected(struct nir_optest_test *test)
{
   const struct nir_optest_case *c = test->c;
   const nir_op_info *info = &nir_op_infos[c->op];
   unsigned eval_bit_size = c->bit_size ? c->bit_size : 32;

   unsigned num_results = test->num_vectors * test->num_variants;

   test->expected =
      calloc(num_results * test->dest_components, sizeof(uint64_t));
   test->poison = calloc(num_results, sizeof(*test->poison));

   for (unsigned v = 0; v < test->num_vectors; v++) {
      for (unsigned k = 0; k < test->num_variants; k++) {
         const struct nir_optest_variant *var = &test->variants[k];
         nir_const_value srcs[NIR_MAX_VEC_COMPONENTS][NIR_MAX_VEC_COMPONENTS];
         nir_const_value *src_ptrs[NIR_MAX_VEC_COMPONENTS];
         const uint64_t *slot = &test->in[v * c->num_slots];

         memset(srcs, 0, sizeof(srcs));
         for (unsigned i = 0; i < info->num_inputs; i++) {
            for (unsigned j = 0; j < test->src_components[i]; j++) {
               srcs[i][j] =
                  nir_const_value_for_raw_uint(*slot++, test->src_bit_size[i]);
            }
            src_ptrs[i] = srcs[i];
         }

         nir_op mod_ops[2];
         unsigned num_mod_ops = nir_optest_mod_ops(var->mod, mod_ops);
         for (unsigned m = 0; m < num_mod_ops; m++) {
            nir_const_value tmp[NIR_MAX_VEC_COMPONENTS];
            nir_const_value *tmp_src = srcs[var->src];
            memset(tmp, 0, sizeof(tmp));
            nir_eval_const_opcode(mod_ops[m], tmp, NULL,
                                  test->src_components[var->src],
                                  test->src_bit_size[var->src], &tmp_src, 0);
            memcpy(srcs[var->src], tmp, sizeof(tmp));
         }

         unsigned r = v * test->num_variants + k;
         nir_const_value dest[NIR_MAX_VEC_COMPONENTS];
         memset(dest, 0, sizeof(dest));
         nir_eval_const_opcode(c->op, dest, &test->poison[r],
                               test->dest_components, eval_bit_size, src_ptrs,
                               0);

         for (unsigned j = 0; j < test->dest_components; j++) {
            test->expected[r * test->dest_components + j] =
               nir_const_value_as_uint(dest[j], test->dest_bit_size);
         }
      }
   }
}

/* Generates the case's input vectors, num_slots values each: the full cross
 * product of the slot value sets
 * if it fits in max_vectors, otherwise the cross product of a prefix of each
 * set (the generator puts the most interesting values first), topped up
 * with a deterministic random sample.
 */
static uint64_t *
generate_vectors(const struct nir_optest_case *c, unsigned max_vectors,
                 unsigned *out_count)
{
   uint64_t product = 1;
   for (unsigned s = 0; s < c->num_slots; s++) {
      product *= c->slots[s].count;
      if (product > max_vectors)
         break;
   }

   /* Per-slot number of values to take for the enumerated part. */
   unsigned prefix[NIR_OPTEST_MAX_SLOTS];
   unsigned num_enumerated = 1;
   if (product <= max_vectors) {
      for (unsigned s = 0; s < c->num_slots; s++)
         prefix[s] = c->slots[s].count;
      num_enumerated = product;
   } else {
      /* Largest per-slot prefix length k whose cross product is at most
       * max_vectors / 2.  This terminates before k reaches the largest set,
       * since the full product is larger than max_vectors.
       */
      unsigned k = 1;
      while (true) {
         uint64_t p = 1;
         for (unsigned s = 0; s < c->num_slots && p <= max_vectors; s++)
            p *= MIN2(k + 1, c->slots[s].count);
         if (p > max_vectors / 2)
            break;
         k++;
      }
      for (unsigned s = 0; s < c->num_slots; s++) {
         prefix[s] = MIN2(k, c->slots[s].count);
         num_enumerated *= prefix[s];
      }
   }

   unsigned count = product <= max_vectors ? num_enumerated : max_vectors;
   uint64_t *vecs = calloc(count, c->num_slots * sizeof(uint64_t));

   for (unsigned v = 0; v < num_enumerated; v++) {
      unsigned idx = v;
      for (unsigned s = 0; s < c->num_slots; s++) {
         vecs[v * c->num_slots + s] = c->slots[s].values[idx % prefix[s]];
         idx /= prefix[s];
      }
   }

   uint64_t seed[2] = { _mesa_hash_string(c->name), 0x6e69725f6f707465ull };
   for (unsigned v = num_enumerated; v < count; v++) {
      for (unsigned s = 0; s < c->num_slots; s++) {
         uint64_t r = rand_xorshift128plus(seed);
         vecs[v * c->num_slots + s] =
            c->slots[s].values[r % c->slots[s].count];
      }
   }

   *out_count = count;
   return vecs;
}

/* Sets up a test of the selected vectors, padded out to whole workgroups by
 * repeating the first one.
 */
static void
init_test(struct nir_optest_test *test, const struct nir_optest_case *c,
          const uint64_t *vecs, const unsigned *sel, unsigned count)
{
   setup_layout(test, c);
   test->num_vectors = align(count, NIR_OPTEST_LOCAL_SIZE);
   test->local_size = NIR_OPTEST_LOCAL_SIZE;
   test->num_workgroups = test->num_vectors / NIR_OPTEST_LOCAL_SIZE;
   test->in = calloc(test->num_vectors, test->in_stride);
   for (unsigned v = 0; v < test->num_vectors; v++) {
      memcpy(&test->in[v * c->num_slots],
             &vecs[sel[v < count ? v : 0] * c->num_slots], test->in_stride);
   }
   compute_expected(test);
}

/* Whether every result of the test is poison, so that there is nothing to
 * check.  Such shaders can't be expected to compile, either: an opcode whose
 * constant source makes it poison (like extract_u8 of a byte beyond the
 * source) may be rejected by the backend.
 */
static bool
all_poison(const struct nir_optest_test *test)
{
   nir_component_mask_t all = nir_component_mask(test->dest_components);
   for (unsigned r = 0; r < test->num_vectors * test->num_variants; r++) {
      if ((test->poison[r] & all) != all)
         return false;
   }
   return true;
}

static nir_def *
load_slot(nir_builder *b, nir_def *base, unsigned slot, unsigned bit_size)
{
   nir_def *offset = nir_iadd_imm(b, base, slot * sizeof(uint64_t));

   if (bit_size == 64) {
      nir_def *v = nir_load_ssbo(b, 2, 32, nir_imm_int(b, 0), offset,
                                 .access = ACCESS_NON_WRITEABLE |
                                           ACCESS_CAN_REORDER,
                                 .align_mul = 8);
      return nir_pack_64_2x32_split(b, nir_channel(b, v, 0),
                                    nir_channel(b, v, 1));
   }

   nir_def *v = nir_load_ssbo(b, 1, 32, nir_imm_int(b, 0), offset,
                              .access = ACCESS_NON_WRITEABLE |
                                        ACCESS_CAN_REORDER,
                              .align_mul = 8);
   if (bit_size == 1)
      return nir_ine_imm(b, v, 0);
   return nir_u2uN(b, v, bit_size);
}

static void
store_slot(nir_builder *b, nir_def *base, unsigned slot, nir_def *v)
{
   nir_def *offset = nir_iadd_imm(b, base, slot * sizeof(uint64_t));

   if (v->bit_size == 64) {
      v = nir_vec2(b, nir_unpack_64_2x32_split_x(b, v),
                   nir_unpack_64_2x32_split_y(b, v));
   } else if (v->bit_size == 1) {
      v = nir_b2i32(b, v);
   } else {
      v = nir_u2u32(b, v);
   }

   nir_store_ssbo(b, v, nir_imm_int(b, 1), offset, .align_mul = 8);
}

nir_shader *
nir_optest_build_shader(const struct nir_optest_test *test,
                        const nir_shader_compiler_options *options)
{
   const struct nir_optest_case *c = test->c;
   const nir_op_info *info = &nir_op_infos[c->op];

   nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, options,
                                                  "optest %s", c->name);
   /* These are the shaders under test, so let driver debug flags see them. */
   b.shader->info.internal = false;
   b.shader->info.workgroup_size[0] = test->local_size;
   b.shader->info.workgroup_size[1] = 1;
   b.shader->info.workgroup_size[2] = 1;
   b.shader->info.num_ssbos = 2;

   nir_def *idx = nir_channel(&b, nir_load_workgroup_id(&b), 0);
   if (!test->uniform) {
      nir_def *lid = nir_channel(&b, nir_load_local_invocation_id(&b), 0);
      idx = nir_iadd(&b, nir_imul_imm(&b, idx, test->local_size), lid);
   }
   nir_def *in_base = nir_imul_imm(&b, idx, test->in_stride);
   nir_def *out_base = nir_imul_imm(&b, idx, test->out_stride);

   nir_def *srcs[NIR_MAX_VEC_COMPONENTS];
   unsigned slot = 0;
   for (unsigned i = 0; i < info->num_inputs; i++) {
      nir_def *comps[NIR_MAX_VEC_COMPONENTS];
      for (unsigned j = 0; j < test->src_components[i]; j++, slot++) {
         unsigned bits = test->src_bit_size[i];
         if (c->const_slots & BITFIELD_BIT(slot)) {
            comps[j] = bits == 1 ? nir_imm_bool(&b, test->in[slot])
                                 : nir_imm_intN_t(&b, test->in[slot], bits);
         } else {
            comps[j] = load_slot(&b, in_base, slot, bits);
         }
      }
      srcs[i] = nir_vec(&b, comps, test->src_components[i]);
   }

   for (unsigned k = 0; k < test->num_variants; k++) {
      const struct nir_optest_variant *var = &test->variants[k];
      nir_alu_instr *alu = nir_alu_instr_create(b.shader, c->op);
      for (unsigned i = 0; i < info->num_inputs; i++)
         alu->src[i].src = nir_src_for_ssa(srcs[i]);

      nir_op mod_ops[2];
      unsigned num_mod_ops = nir_optest_mod_ops(var->mod, mod_ops);
      if (num_mod_ops) {
         nir_def *src = srcs[var->src];
         for (unsigned m = 0; m < num_mod_ops; m++)
            src = nir_build_alu1(&b, mod_ops[m], src);
         alu->src[var->src].src = nir_src_for_ssa(src);
      }

      nir_def_init(&alu->instr, &alu->def, test->dest_components,
                   test->dest_bit_size);
      nir_builder_instr_insert(&b, &alu->instr);

      for (unsigned j = 0; j < test->dest_components; j++) {
         store_slot(&b, out_base, k * test->dest_components + j,
                    nir_channel(&b, &alu->def, j));
      }
   }

   nir_validate_shader(b.shader, "nir_optest");

   return b.shader;
}

void
nir_optest_add_unsupported(struct util_dynarray *unsupported, nir_op op,
                           uint32_t bit_sizes, const char *reason)
{
   struct nir_optest_unsupported u = { op, bit_sizes, reason };
   util_dynarray_append(unsupported, u);
}

void
nir_optest_options_unsupported(const nir_shader_compiler_options *o,
                               struct util_dynarray *u)
{
#define GATE(gated, op, bit_sizes, reason)                     \
   do {                                                        \
      if (gated)                                               \
         nir_optest_add_unsupported(u, op, bit_sizes, reason); \
   } while (0)

   GATE(!o->has_bfi, nir_op_bfi, 0, "!has_bfi");
   GATE(!o->has_bfe, nir_op_ibfe, 0, "!has_bfe");
   GATE(!o->has_bfe, nir_op_ubfe, 0, "!has_bfe");
   GATE(!o->has_bfm, nir_op_bfm, 0, "!has_bfm");
   GATE(!o->has_bitfield_select, nir_op_bitfield_select, 0,
        "!has_bitfield_select");
   GATE(!o->has_bit_test, nir_op_bitz, 0, "!has_bit_test");
   GATE(!o->has_bit_test, nir_op_bitnz, 0, "!has_bit_test");
   /* bitz/bitnz are only formed from iand, by late algebraic, which comes
    * after a driver's int64 lowering would have split a 64-bit iand.
    */
   GATE(o->has_bit_test && (o->lower_int64_options & nir_lower_logic64),
        nir_op_bitz, NIR_OPTEST_BITS(64), "lower_int64_options logic64");
   GATE(o->has_bit_test && (o->lower_int64_options & nir_lower_logic64),
        nir_op_bitnz, NIR_OPTEST_BITS(64), "lower_int64_options logic64");
   GATE(!o->has_msad, nir_op_msad_4x8, 0, "!has_msad");
   GATE(!o->has_msad, nir_op_mqsad_4x8, 0, "!has_msad");
   GATE(!o->has_shfr32, nir_op_shfr, 0, "!has_shfr32");
   GATE(!o->has_fused_comp_and_csel, nir_op_i32csel_ge, 0,
        "!has_fused_comp_and_csel");
   GATE(!o->has_fused_comp_and_csel, nir_op_i32csel_gt, 0,
        "!has_fused_comp_and_csel");
   GATE(!o->has_pack_32_4x8, nir_op_pack_32_4x8_split, 0, "!has_pack_32_4x8");
   GATE(!o->has_iadd3, nir_op_iadd3, 0, "!has_iadd3");
   GATE(o->has_iadd3 && (o->lower_int64_options & nir_lower_iadd3_64),
        nir_op_iadd3, NIR_OPTEST_BITS(64), "lower_int64_options iadd3_64");
   GATE(!o->has_imad8, nir_op_imad, NIR_OPTEST_BITS(8), "!has_imad8");
   GATE(!o->has_imad16, nir_op_imad, NIR_OPTEST_BITS(16), "!has_imad16");
   GATE(!o->has_imad32, nir_op_imad, NIR_OPTEST_BITS(32), "!has_imad32");
   GATE(true, nir_op_imad, NIR_OPTEST_BITS(64), "NIR never forms 64-bit imad");
   GATE(!o->has_icsel_eqz16, nir_op_icsel_eqz,
        NIR_OPTEST_BITS(8) | NIR_OPTEST_BITS(16), "!has_icsel_eqz16");
   GATE(!o->has_icsel_eqz32, nir_op_icsel_eqz, NIR_OPTEST_BITS(32),
        "!has_icsel_eqz32");
   GATE(!o->has_icsel_eqz64, nir_op_icsel_eqz, NIR_OPTEST_BITS(64),
        "!has_icsel_eqz64");
   GATE(!o->has_find_msb_rev, nir_op_ifind_msb_rev, 0, "!has_find_msb_rev");
   GATE(!o->has_find_msb_rev, nir_op_ufind_msb_rev, 0, "!has_find_msb_rev");
   GATE(o->has_find_msb_rev, nir_op_ufind_msb_rev, NIR_OPTEST_BITS(64),
        "NIR only forms 32-bit ufind_msb_rev");
   GATE(!o->has_uclz, nir_op_uclz, 0, "!has_uclz");
   GATE(!o->has_imul24, nir_op_imul24, 0, "!has_imul24");
   GATE(!o->has_umul_16x16, nir_op_umul_16x16, 0, "!has_umul_16x16");
   GATE(o->lower_insert_byte, nir_op_insert_u8, 0, "lower_insert_byte");
   GATE(o->lower_insert_word, nir_op_insert_u16, 0, "lower_insert_word");
#undef GATE
}

void
nir_optest_uadd_carry_unsupported(unsigned bit_sizes, struct util_dynarray *u)
{
   uint32_t skipped = 0;
   for (unsigned b = 8; b <= 64; b *= 2) {
      if (!(bit_sizes & b))
         skipped |= NIR_OPTEST_BITS(b);
   }
   if (!skipped)
      return;

   const char *reason = bit_sizes ? "nir_opt_uadd_carry not run at this size"
                                  : "nir_opt_uadd_carry not used";
   nir_optest_add_unsupported(u, nir_op_uadd_with_carry_out, skipped, reason);
   nir_optest_add_unsupported(u, nir_op_usub_with_borrow_out, skipped, reason);
}

static bool
backend_has_vendor(const struct nir_optest_backend *backend,
                   const char *vendor)
{
   if (!backend->vendors)
      return false;
   for (const char *const *v = backend->vendors; *v; v++) {
      if (strcmp(*v, vendor) == 0)
         return true;
   }
   return false;
}

static const struct nir_optest_unsupported *
find_unsupported(const struct nir_optest_backend *backend,
                 const struct nir_optest_case *c)
{
   util_dynarray_foreach(&backend->unsupported,
                         const struct nir_optest_unsupported, u) {
      if (u->op == c->op &&
          (!u->bit_sizes || (u->bit_sizes & NIR_OPTEST_BITS(c->bit_size))))
         return u;
   }
   return NULL;
}

const char *
nir_optest_skip_reason(const struct nir_optest_backend *backend,
                       const struct nir_optest_case *c)
{
   const struct nir_optest_unsupported *u = find_unsupported(backend, c);
   if (u)
      return u->reason;

   struct nir_optest_test test = { 0 };
   setup_layout(&test, c);
   uint32_t sizes = NIR_OPTEST_BITS(test.dest_bit_size);
   for (unsigned i = 0; i < nir_op_infos[c->op].num_inputs; i++)
      sizes |= NIR_OPTEST_BITS(test.src_bit_size[i]);
   if (sizes & backend->unsupported_bit_sizes)
      return "unsupported bit size";

   return NULL;
}

/* Compiles in a child process, so that a compiler abort() doesn't take the
 * whole run down.  Returns true if the compile succeeded.
 */
static bool
probe_compile(const struct nir_optest_backend *backend,
              const struct nir_optest_test *test, const char *name,
              FILE *log)
{
   fflush(stdout);
   fflush(stderr);
   fflush(log);

   pid_t pid = fork();
   if (pid < 0) {
      fprintf(log, "%s: fork failed: %s\n", name, strerror(errno));
      return false;
   }
   if (pid == 0) {
      backend->compile(backend, test);
      fflush(stdout);
      fflush(stderr);
      _exit(0);
   }

   int status;
   if (waitpid(pid, &status, 0) < 0) {
      fprintf(log, "%s: waitpid failed: %s\n", name, strerror(errno));
      return false;
   }
   if (WIFSIGNALED(status)) {
      fprintf(log, "%s: compile killed by signal %d\n", name,
              WTERMSIG(status));
      return false;
   }
   if (WEXITSTATUS(status) != 0) {
      fprintf(log, "%s: compile exited with status %d\n", name,
              WEXITSTATUS(status));
      return false;
   }
   return true;
}

static const char *
mod_name(enum nir_optest_src_mod mod)
{
   switch (mod) {
   case NIR_OPTEST_MOD_NONE:
      return "none";
   case NIR_OPTEST_MOD_INEG:
      return "ineg";
   case NIR_OPTEST_MOD_IABS:
      return "iabs";
   case NIR_OPTEST_MOD_INEG_IABS:
      return "ineg(iabs)";
   case NIR_OPTEST_MOD_INOT:
      return "inot";
   }
   UNREACHABLE("bad modifier");
}

/* Prints the variant's application of the opcode to vector v, like
 * "iadd(ineg(0x5), 0x3)".
 */
static void
print_vector(FILE *log, const struct nir_optest_test *test, unsigned v,
             unsigned k)
{
   const nir_op_info *info = &nir_op_infos[test->c->op];
   const struct nir_optest_variant *var = &test->variants[k];
   const uint64_t *slot = &test->in[v * test->c->num_slots];

   fprintf(log, "%s(", nir_op_infos[test->c->op].name);
   for (unsigned i = 0; i < info->num_inputs; i++) {
      if (i)
         fprintf(log, ", ");

      nir_op mod_ops[2];
      unsigned num_mod_ops = 0;
      if (var->mod != NIR_OPTEST_MOD_NONE && var->src == i)
         num_mod_ops = nir_optest_mod_ops(var->mod, mod_ops);
      for (unsigned m = num_mod_ops; m-- > 0;)
         fprintf(log, "%s(", nir_op_infos[mod_ops[m]].name);

      if (test->src_components[i] > 1)
         fprintf(log, "(");
      for (unsigned j = 0; j < test->src_components[i]; j++)
         fprintf(log, "%s0x%" PRIx64, j ? ", " : "", *slot++);
      if (test->src_components[i] > 1)
         fprintf(log, ")");

      for (unsigned m = 0; m < num_mod_ops; m++)
         fprintf(log, ")");
   }
   fprintf(log, ")");
}

static bool
result_matches(const struct nir_optest_test *test, const uint64_t *out,
               unsigned v, unsigned k)
{
   uint64_t mask = bits_mask(test->dest_bit_size);
   unsigned r = v * test->num_variants + k;

   for (unsigned j = 0; j < test->dest_components; j++) {
      unsigned idx = r * test->dest_components + j;
      if (!(test->poison[r] & BITFIELD_BIT(j)) &&
          (out[idx] & mask) != (test->expected[idx] & mask))
         return false;
   }
   return true;
}

static void
print_mismatch(FILE *log, const struct nir_optest_test *test,
               const uint64_t *out, unsigned v, unsigned k)
{
   uint64_t mask = bits_mask(test->dest_bit_size);
   unsigned r = v * test->num_variants + k;

   fprintf(log, "      ");
   print_vector(log, test, v, k);
   fprintf(log, ": expected");
   for (unsigned j = 0; j < test->dest_components; j++) {
      unsigned idx = r * test->dest_components + j;
      if (test->poison[r] & BITFIELD_BIT(j))
         fprintf(log, " poison");
      else
         fprintf(log, " 0x%" PRIx64, test->expected[idx] & mask);
   }
   fprintf(log, ", got");
   for (unsigned j = 0; j < test->dest_components; j++) {
      unsigned idx = r * test->dest_components + j;
      fprintf(log, " 0x%" PRIx64, out[idx] & mask);
   }
   fprintf(log, "\n");
}

/* Prints the result, and returns whether all vectors matched.  Failures are
 * listed by variant, since a broken source modifier usually fails just its
 * own variants.
 */
static bool
check_results(const struct nir_optest_test *test, const uint64_t *out,
              const char *name, const struct nir_optest_options *options,
              FILE *log)
{
   unsigned failures[NIR_OPTEST_MAX_VARIANTS] = { 0 };
   unsigned failing_variants = 0;
   for (unsigned k = 0; k < test->num_variants; k++) {
      for (unsigned v = 0; v < test->num_vectors; v++)
         failures[k] += !result_matches(test, out, v, k);
      failing_variants += failures[k] != 0;
   }

   if (!failing_variants)
      return true;

   fprintf(log, "%s: FAIL (%u/%u variants)\n", name, failing_variants,
           test->num_variants);
   unsigned max_printed =
      MAX2(options->max_failures_printed / failing_variants, 1);
   for (unsigned k = 0; k < test->num_variants; k++) {
      if (!failures[k])
         continue;

      const struct nir_optest_variant *var = &test->variants[k];
      if (var->mod == NIR_OPTEST_MOD_NONE)
         fprintf(log, "   unmodified");
      else
         fprintf(log, "   %s on src%u", mod_name(var->mod), var->src);
      fprintf(log, ": %u/%u vectors\n", failures[k], test->num_vectors);

      unsigned printed = 0;
      for (unsigned v = 0; v < test->num_vectors && printed < max_printed;
           v++) {
         if (!result_matches(test, out, v, k)) {
            print_mismatch(log, test, out, v, k);
            printed++;
         }
      }
   }
   return false;
}

static void
free_test(struct nir_optest_test *test)
{
   free(test->in);
   free(test->expected);
   free(test->poison);
}

/* Compiles, runs, and checks one test. */
static bool
run_test(const struct nir_optest_backend *backend,
         const struct nir_optest_options *options,
         const struct nir_optest_test *test, const char *name, FILE *log)
{
   if (options->fork_compile && !probe_compile(backend, test, name, log)) {
      fprintf(log, "%s: FAIL (compile)\n", name);
      return false;
   }

   void *compiled = backend->compile(backend, test);
   if (!compiled) {
      fprintf(log, "%s: FAIL (compile)\n", name);
      return false;
   }

   bool result = false;
   uint64_t *out = calloc(test->num_vectors, test->out_stride);
   if (!backend->run(backend, compiled, test, out))
      fprintf(log, "%s: FAIL (execution)\n", name);
   else if (check_results(test, out, name, options, log))
      result = true;
   free(out);
   backend->destroy(backend, compiled);

   return result;
}

static bool
same_const_slots(const struct nir_optest_case *c, const uint64_t *a,
                 const uint64_t *b)
{
   u_foreach_bit(s, c->const_slots) {
      if (a[s] != b[s])
         return false;
   }
   return true;
}

/* Runs a case.  Vectors are grouped by the values of the case's const slots,
 * since each group needs its own shader.
 */
static bool
run_case(const struct nir_optest_backend *backend,
         const struct nir_optest_options *options,
         const struct nir_optest_case *c, FILE *log)
{
   unsigned count;
   unsigned max_vectors =
      case_is_wide(c) ? options->max_wide_vectors : options->max_vectors;
   uint64_t *vecs = generate_vectors(c, max_vectors, &count);
   unsigned *sel = calloc(count, sizeof(*sel));
   bool *done = calloc(count, sizeof(*done));
   bool result = true;

   for (unsigned first = 0; first < count; first++) {
      if (done[first])
         continue;

      unsigned n = 0;
      for (unsigned v = first; v < count; v++) {
         if (!done[v] && same_const_slots(c, &vecs[first * c->num_slots],
                                          &vecs[v * c->num_slots])) {
            sel[n++] = v;
            done[v] = true;
         }
      }

      /* Name the group by its const slot values, like "extract_u8@32
       * slot1=0x2".
       */
      char name[128];
      size_t len = snprintf(name, sizeof(name), "%s", c->name);
      const char *sep = " ";
      u_foreach_bit(s, c->const_slots) {
         if (len < sizeof(name)) {
            len += snprintf(name + len, sizeof(name) - len,
                            "%sslot%u=0x%" PRIx64, sep, s,
                            vecs[first * c->num_slots + s]);
         }
         sep = ",";
      }

      struct nir_optest_test test = { 0 };
      init_test(&test, c, vecs, sel, n);
      if (!all_poison(&test)) {
         if (!run_test(backend, options, &test, name, log))
            result = false;

         /* Again with one invocation per workgroup, so that everything is
          * uniform.
          */
         if (options->uniform) {
            test.uniform = true;
            test.local_size = 1;
            test.num_workgroups = test.num_vectors;
            if (len < sizeof(name))
               snprintf(name + len, sizeof(name) - len, " (uniform)");
            if (!run_test(backend, options, &test, name, log))
               result = false;
         }
      }
      free_test(&test);
   }

   free(done);
   free(sel);
   free(vecs);
   return result;
}

/* Runs a case in a child process, so that a crash only fails that case. */
static bool
run_case_forked(const struct nir_optest_backend *backend,
                const struct nir_optest_options *options,
                const struct nir_optest_case *c, FILE *log)
{
   fflush(stdout);
   fflush(stderr);
   fflush(log);

   pid_t pid = fork();
   if (pid < 0) {
      fprintf(log, "%s: fork failed: %s\n", c->name, strerror(errno));
      return false;
   }
   if (pid == 0) {
      bool pass = run_case(backend, options, c, log);
      fflush(stdout);
      fflush(stderr);
      fflush(log);
      _exit(pass ? 0 : 1);
   }

   int status;
   if (waitpid(pid, &status, 0) < 0) {
      fprintf(log, "%s: waitpid failed: %s\n", c->name, strerror(errno));
      return false;
   }
   if (WIFSIGNALED(status)) {
      fprintf(log, "%s: FAIL (killed by signal %d)\n", c->name,
              WTERMSIG(status));
      return false;
   }
   return WEXITSTATUS(status) == 0;
}

bool
nir_optest_case_applies(const struct nir_optest_backend *backend,
                        const struct nir_optest_case *c)
{
   if (c->vendors) {
      bool found = false;
      for (const char *const *v = c->vendors; *v; v++)
         found |= backend_has_vendor(backend, *v);
      if (!found)
         return false;
   }
   if (c->bool_size == 32 && !backend->bool32)
      return false;
   return true;
}

bool
nir_optest_run_case(const struct nir_optest_backend *backend,
                    const struct nir_optest_options *options,
                    const struct nir_optest_case *c, FILE *log)
{
   if (!options->fork_cases)
      return run_case(backend, options, c, log);

   /* The child's output has to land after anything the parent wrote, and
    * the other way around.
    */
   int fd = fileno(log);
   int flags = fcntl(fd, F_GETFL);
   if (flags >= 0)
      fcntl(fd, F_SETFL, flags | O_APPEND);

   return run_case_forked(backend, options, c, log);
}
