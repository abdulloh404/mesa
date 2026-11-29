/*
 * Copyright © 2026 Mike Lothian
 *
 * SPDX-License-Identifier: MIT
 */

/* Lowers SSBO access with 64-bit offsets (VK_EXT_shader_64bit_indexing) to global access.  The
 * buffer index of such access is a uint64_t vec2 holding the base address and size.
 *
 * With robustness, bounds checking is done once for a group of loads or stores of the same buffer,
 * using the largest offset + access size of the group, so that the in-bounds path keeps the
 * accesses together and they can form a hardware clause.  If that check fails, each component of each
 * access is checked on its own.
 */

#include "nir.h"
#include "nir_builder.h"
#include "radv_nir.h"

/* Limit how far values are kept live by moving accesses of a group together. */
#define MAX_GROUP_SIZE 16
/* The number of buffers which can have loads collected at the same time. */
#define MAX_GROUPS 4

struct access_group {
   nir_intrinsic_instr *instrs[MAX_GROUP_SIZE];
   unsigned count;
};

static bool
is_64bit_ssbo_access(const nir_intrinsic_instr *intrin)
{
   switch (intrin->intrinsic) {
   case nir_intrinsic_load_ssbo:
   case nir_intrinsic_ssbo_atomic:
   case nir_intrinsic_ssbo_atomic_swap:
      return intrin->src[1].ssa->bit_size == 64;
   case nir_intrinsic_store_ssbo:
      return intrin->src[2].ssa->bit_size == 64;
   default:
      return false;
   }
}

static nir_def *
get_index(const nir_intrinsic_instr *intrin)
{
   return intrin->src[intrin->intrinsic == nir_intrinsic_store_ssbo].ssa;
}

static nir_def *
get_offset(const nir_intrinsic_instr *intrin)
{
   return intrin->src[intrin->intrinsic == nir_intrinsic_store_ssbo ? 2 : 1].ssa;
}

static unsigned
get_access_size(const nir_intrinsic_instr *intrin)
{
   if (intrin->intrinsic == nir_intrinsic_store_ssbo)
      return intrin->src[0].ssa->bit_size / 8 * intrin->src[0].ssa->num_components;

   return intrin->def.bit_size / 8 * intrin->def.num_components;
}

/* A global access mustn't be hoisted out of its bounds check or the application's own control flow,
 * since nothing would catch an invalid address.
 */
static enum gl_access_qualifier
global_access(const nir_intrinsic_instr *intrin)
{
   return nir_intrinsic_access(intrin) & ~ACCESS_CAN_SPECULATE;
}

static nir_def *
build_address(nir_builder *b, nir_intrinsic_instr *intrin)
{
   return nir_iadd(b, nir_channel(b, get_index(intrin), 0), get_offset(intrin));
}

/* Emits the global access replacing an SSBO access.  Returns NULL for stores. */
static nir_def *
build_global_access(nir_builder *b, nir_intrinsic_instr *intrin)
{
   nir_def *addr = build_address(b, intrin);
   const enum gl_access_qualifier access = global_access(intrin);

   switch (intrin->intrinsic) {
   case nir_intrinsic_load_ssbo:
      return nir_load_global(b, intrin->def.num_components, intrin->def.bit_size, addr, .access = access,
                             .align_mul = nir_intrinsic_align_mul(intrin),
                             .align_offset = nir_intrinsic_align_offset(intrin));
   case nir_intrinsic_store_ssbo:
      nir_store_global(b, intrin->src[0].ssa, addr, .write_mask = nir_intrinsic_write_mask(intrin), .access = access,
                       .align_mul = nir_intrinsic_align_mul(intrin),
                       .align_offset = nir_intrinsic_align_offset(intrin));
      return NULL;
   case nir_intrinsic_ssbo_atomic:
      return nir_global_atomic(b, intrin->def.bit_size, addr, intrin->src[2].ssa, .access = access,
                               .atomic_op = nir_intrinsic_atomic_op(intrin));
   case nir_intrinsic_ssbo_atomic_swap:
      return nir_global_atomic_swap(b, intrin->def.bit_size, addr, intrin->src[2].ssa, intrin->src[3].ssa,
                                    .access = access, .atomic_op = nir_intrinsic_atomic_op(intrin));
   default:
      UNREACHABLE("Not an SSBO access");
   }
}

/* Returns whether the first "end" bytes of the access are within the buffer. */
static nir_def *
build_bounds_check(nir_builder *b, nir_intrinsic_instr *intrin, unsigned end)
{
   nir_def *size = nir_channel(b, get_index(intrin), 1);
   return nir_uge(b, size, nir_uadd_sat(b, get_offset(intrin), nir_imm_int64(b, end)));
}

/* Emits a single access, returning zero for out of bounds loads and atomics.  Vectors are checked
 * per component: vectorization may have combined accesses which are partly out of bounds, and the
 * ones which aren't must still happen.
 */
static nir_def *
build_checked_access(nir_builder *b, nir_intrinsic_instr *intrin)
{
   const bool is_load = intrin->intrinsic == nir_intrinsic_load_ssbo;
   const bool is_store = intrin->intrinsic == nir_intrinsic_store_ssbo;
   const unsigned num_components =
      is_store ? intrin->src[0].ssa->num_components : (is_load ? intrin->def.num_components : 1);

   if (num_components == 1) {
      nir_def *zero = is_store ? NULL : nir_imm_zero(b, 1, intrin->def.bit_size);

      nir_push_if(b, build_bounds_check(b, intrin, get_access_size(intrin)));
      nir_def *res = build_global_access(b, intrin);
      nir_pop_if(b, NULL);

      return is_store ? NULL : nir_if_phi(b, res, zero);
   }

   const unsigned bytes = get_access_size(intrin) / num_components;
   const unsigned align_mul = nir_intrinsic_align_mul(intrin);
   const enum gl_access_qualifier access = global_access(intrin);
   nir_def *comps[NIR_MAX_VEC_COMPONENTS];

   for (unsigned i = 0; i < num_components; i++) {
      if (is_store && !(nir_intrinsic_write_mask(intrin) & BITFIELD_BIT(i)))
         continue;

      const unsigned align_offset = (nir_intrinsic_align_offset(intrin) + i * bytes) % align_mul;
      nir_def *zero = is_load ? nir_imm_zero(b, 1, intrin->def.bit_size) : NULL;

      nir_push_if(b, build_bounds_check(b, intrin, (i + 1) * bytes));
      nir_def *addr = nir_iadd_imm(b, build_address(b, intrin), i * bytes);
      if (is_load) {
         comps[i] = nir_load_global(b, 1, intrin->def.bit_size, addr, .access = access, .align_mul = align_mul,
                                    .align_offset = align_offset);
      } else {
         nir_store_global(b, nir_channel(b, intrin->src[0].ssa, i), addr, .write_mask = 0x1, .access = access,
                          .align_mul = align_mul, .align_offset = align_offset);
      }
      nir_pop_if(b, NULL);

      if (is_load)
         comps[i] = nir_if_phi(b, comps[i], zero);
   }

   return is_load ? nir_vec(b, comps, num_components) : NULL;
}

/* An offset split into "var * mul + add", which holds in modular 64-bit arithmetic. */
struct offset_parts {
   nir_scalar var;
   uint64_t mul;
   uint64_t add;
};

static struct offset_parts
split_offset(nir_scalar offset)
{
   struct offset_parts parts = {.var = offset, .mul = 1, .add = 0};

   for (unsigned depth = 0; depth < 8; depth++) {
      parts.var = nir_scalar_chase_movs(parts.var);

      if (nir_scalar_is_const(parts.var)) {
         parts.add += nir_scalar_as_uint(parts.var) * parts.mul;
         parts.var = nir_get_scalar(NULL, 0);
         break;
      }

      if (!nir_scalar_is_alu(parts.var))
         break;

      const nir_op op = nir_scalar_alu_op(parts.var);
      if (op != nir_op_iadd && op != nir_op_imul && op != nir_op_ishl)
         break;

      nir_scalar src0 = nir_scalar_chase_alu_src(parts.var, 0);
      nir_scalar src1 = nir_scalar_chase_alu_src(parts.var, 1);
      if (op != nir_op_ishl && nir_scalar_is_const(src0))
         SWAP(src0, src1);
      if (!nir_scalar_is_const(src1))
         break;

      const uint64_t c = nir_scalar_as_uint(src1);
      if (op == nir_op_iadd)
         parts.add += c * parts.mul;
      else if (op == nir_op_imul)
         parts.mul *= c;
      else
         parts.mul <<= c & 63;
      parts.var = src0;
   }

   return parts;
}

/* Returns the largest offset + access size of the group.  Accesses which only differ by a constant
 * share one addition: if "var * mul + largest constant + size" doesn't exceed the buffer size, none
 * of the smaller ones can wrap or be out of bounds.  The additions saturate, so a wrapping offset
 * fails the combined check and is then handled by the per-access checks.
 */
static nir_def *
build_group_end(nir_builder *b, const struct access_group *group)
{
   struct offset_parts bases[MAX_GROUP_SIZE];
   unsigned num_bases = 0;

   for (unsigned i = 0; i < group->count; i++) {
      nir_scalar offset = nir_get_scalar(get_offset(group->instrs[i]), 0);
      struct offset_parts parts = split_offset(offset);

      /* Keep large (or negative) constants as part of the variable offset. */
      if (parts.add > UINT32_MAX)
         parts = (struct offset_parts){.var = offset, .mul = 1, .add = 0};
      parts.add += get_access_size(group->instrs[i]);

      unsigned j = 0;
      while (j < num_bases && !(bases[j].var.def == parts.var.def && bases[j].var.comp == parts.var.comp &&
                                (!parts.var.def || bases[j].mul == parts.mul)))
         j++;
      if (j == num_bases)
         bases[num_bases++] = parts;
      else
         bases[j].add = MAX2(bases[j].add, parts.add);
   }

   nir_def *max_end = NULL;
   for (unsigned i = 0; i < num_bases; i++) {
      nir_def *end = nir_imm_int64(b, bases[i].add);
      if (bases[i].var.def)
         end = nir_uadd_sat(b, nir_imul_imm(b, nir_mov_scalar(b, bases[i].var), bases[i].mul), end);
      max_end = max_end ? nir_umax(b, max_end, end) : end;
   }

   return max_end;
}

static bool
is_scalar_access(const nir_intrinsic_instr *intrin)
{
   if (intrin->intrinsic == nir_intrinsic_store_ssbo)
      return intrin->src[0].ssa->num_components == 1;

   return intrin->def.num_components == 1;
}

/* Replaces a group with checked global access.  Loads are emitted at the first access of the group,
 * where all their sources are available, and stores at the last one.
 */
static void
lower_group(nir_builder *b, struct access_group *group, bool bounds_check)
{
   if (!group->count)
      return;

   const bool is_store = group->instrs[0]->intrinsic == nir_intrinsic_store_ssbo;
   nir_def *res[MAX_GROUP_SIZE] = {NULL};

   b->cursor = nir_before_instr(&group->instrs[is_store ? group->count - 1 : 0]->instr);

   if (!bounds_check) {
      for (unsigned i = 0; i < group->count; i++)
         res[i] = build_global_access(b, group->instrs[i]);
   } else if (group->count == 1 && is_scalar_access(group->instrs[0])) {
      res[0] = build_checked_access(b, group->instrs[0]);
   } else {
      nir_def *size = nir_channel(b, get_index(group->instrs[0]), 1);
      nir_def *fast[MAX_GROUP_SIZE], *slow[MAX_GROUP_SIZE];

      nir_push_if(b, nir_uge(b, size, build_group_end(b, group)));
      for (unsigned i = 0; i < group->count; i++)
         fast[i] = build_global_access(b, group->instrs[i]);
      nir_push_else(b, NULL);
      for (unsigned i = 0; i < group->count; i++)
         slow[i] = build_checked_access(b, group->instrs[i]);
      nir_pop_if(b, NULL);

      for (unsigned i = 0; i < group->count && !is_store; i++)
         res[i] = nir_if_phi(b, fast[i], slow[i]);
   }

   for (unsigned i = 0; i < group->count; i++) {
      if (res[i])
         nir_def_replace(&group->instrs[i]->def, res[i]);
      else
         nir_instr_remove(&group->instrs[i]->instr);
   }

   group->count = 0;
}

/* Moves the instructions computing "def" before "leader", if that is possible. */
static bool
move_before(nir_def *def, nir_instr *leader, unsigned depth)
{
   nir_instr *instr = nir_def_instr(def);

   /* Instruction indices follow program order, and moved instructions take the leader's index. */
   if (instr->block != leader->block || (instr != leader && instr->index <= leader->index))
      return true;

   if (depth > 32)
      return false;

   if (instr->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      for (unsigned i = 0; i < nir_op_infos[alu->op].num_inputs; i++) {
         if (!move_before(alu->src[i].src.ssa, leader, depth + 1))
            return false;
      }
   } else if (instr->type != nir_instr_type_load_const && instr->type != nir_instr_type_undef) {
      return false;
   }

   nir_instr_move(nir_before_instr(leader), instr);
   instr->index = leader->index;
   return true;
}

static bool
same_buffer(const nir_intrinsic_instr *a, const nir_intrinsic_instr *c)
{
   for (unsigned i = 0; i < 2; i++) {
      nir_scalar x = nir_scalar_resolved(get_index(a), i);
      nir_scalar y = nir_scalar_resolved(get_index(c), i);
      if (x.def != y.def || x.comp != y.comp)
         return false;
   }
   return true;
}

static bool
flush_groups(nir_builder *b, struct access_group *groups, bool bounds_check)
{
   bool progress = false;

   for (unsigned i = 0; i < MAX_GROUPS; i++) {
      progress |= groups[i].count > 0;
      lower_group(b, &groups[i], bounds_check);
   }

   return progress;
}

/* Collects accesses into groups: either one group of stores, or one group of loads per buffer. */
static bool
lower_block(nir_builder *b, nir_block *block, bool bounds_check)
{
   struct access_group groups[MAX_GROUPS] = {0};
   bool progress = false;

   /* Lowering a group splits the block, but the walk continues with the following instructions. */
   nir_foreach_instr_safe (instr, block) {
      if (instr->type == nir_instr_type_alu || instr->type == nir_instr_type_load_const ||
          instr->type == nir_instr_type_undef || instr->type == nir_instr_type_deref)
         continue;

      nir_intrinsic_instr *intrin = instr->type == nir_instr_type_intrinsic ? nir_instr_as_intrinsic(instr) : NULL;
      const bool is_ssbo_load = intrin && intrin->intrinsic == nir_intrinsic_load_ssbo;
      const bool is_volatile =
         intrin && nir_intrinsic_has_access(intrin) && (nir_intrinsic_access(intrin) & ACCESS_VOLATILE);
      const bool is_ours = intrin && is_64bit_ssbo_access(intrin);
      const bool is_load = is_ours && is_ssbo_load && !is_volatile;
      const bool is_store = is_ours && intrin->intrinsic == nir_intrinsic_store_ssbo && !is_volatile;
      const bool have_stores = groups[0].count && groups[0].instrs[0]->intrinsic == nir_intrinsic_store_ssbo;

      if (is_store) {
         /* Stores are moved down to the last one, so nothing but stores to the same buffer may be
          * between them.
          */
         if (!have_stores || !same_buffer(groups[0].instrs[0], intrin) || groups[0].count == MAX_GROUP_SIZE)
            progress |= flush_groups(b, groups, bounds_check);
         groups[0].instrs[groups[0].count++] = intrin;
         continue;
      }

      if (have_stores)
         progress |= flush_groups(b, groups, bounds_check);

      if (is_load) {
         unsigned i = 0;
         while (i < MAX_GROUPS && groups[i].count && !same_buffer(groups[i].instrs[0], intrin))
            i++;

         if (i < MAX_GROUPS && groups[i].count) {
            nir_instr *leader = &groups[i].instrs[0]->instr;
            if (groups[i].count < MAX_GROUP_SIZE && move_before(get_offset(intrin), leader, 0) &&
                move_before(get_index(intrin), leader, 0)) {
               groups[i].instrs[groups[i].count++] = intrin;
               continue;
            }
            progress |= flush_groups(b, groups, bounds_check);
            i = 0;
         } else if (i == MAX_GROUPS) {
            progress |= flush_groups(b, groups, bounds_check);
            i = 0;
         }

         groups[i].instrs[groups[i].count++] = intrin;
         continue;
      }

      /* Loads may be moved up across other loads and instructions without side effects.  Nothing
       * else is moved across.
       */
      const bool crossable =
         intrin && !is_ours && !is_volatile &&
         (is_ssbo_load || (nir_intrinsic_infos[intrin->intrinsic].flags & NIR_INTRINSIC_CAN_REORDER));
      if (!crossable)
         progress |= flush_groups(b, groups, bounds_check);

      if (is_ours) {
         struct access_group single = {.instrs = {intrin}, .count = 1};
         lower_group(b, &single, bounds_check);
         progress = true;
      }
   }

   progress |= flush_groups(b, groups, bounds_check);

   return progress;
}

bool
radv_nir_lower_64bit_ssbo(nir_shader *shader, bool bounds_check)
{
   bool progress = false;

   nir_foreach_function_impl (impl, shader) {
      nir_builder b = nir_builder_create(impl);
      bool impl_progress = false;

      /* The buffer size is part of the index. */
      nir_foreach_block_safe (block, impl) {
         nir_foreach_instr_safe (instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;

            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            if (intrin->intrinsic != nir_intrinsic_get_ssbo_size || intrin->src[0].ssa->bit_size != 64)
               continue;

            b.cursor = nir_before_instr(instr);
            nir_def_replace(&intrin->def, nir_u2uN(&b, nir_channel(&b, intrin->src[0].ssa, 1), intrin->def.bit_size));
            impl_progress = true;
         }
      }

      /* Lowering splits blocks and adds new ones, so gather the original blocks first. */
      nir_metadata_require(impl, nir_metadata_block_index);
      const unsigned num_blocks = impl->num_blocks;
      nir_block **blocks = malloc(num_blocks * sizeof(*blocks));
      unsigned i = 0;
      nir_foreach_block (block, impl)
         blocks[i++] = block;

      nir_index_instrs(impl);
      for (i = 0; i < num_blocks; i++)
         impl_progress |= lower_block(&b, blocks[i], bounds_check);

      free(blocks);
      progress |= nir_progress(impl_progress, impl, nir_metadata_none);
   }

   return progress;
}
