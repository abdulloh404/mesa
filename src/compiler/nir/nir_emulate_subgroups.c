/*
 * Copyright © 2026 Red Hat, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nir.h"
#include "nir_builder.h"

/**
 * \file nir_emulate_subgroups.c
 *
 * Emulate smaller subgroup sizes on hardware with larger native waves.
 *
 * When a kernel requests subgroup size L on hardware with wave size W (L < W),
 * this pass enables correct subgroup semantics by:
 *
 * 1. Inserting an exec guard at kernel entry that kills lanes >= L. Only the
 *    first L lanes per wave execute the kernel body.
 *
 * 2. Rewriting identity values (subgroup_size) and ballot/vote/mask operations
 *    to reflect the L-lane logical subgroup.
 *
 * Because only L lanes are active, hardware subgroup operations (shuffle,
 * reduce, scan, vote, elect, etc.) naturally scope to those lanes via the
 * execution mask. These operations do NOT need rewriting — the hardware
 * handles them. Exceptions are operations whose lane arithmetic is
 * relative to the subgroup size rather than absolute: rotate and the
 * two-argument Intel shuffle_up/down wrap at the subgroup edge, so they
 * are rewritten to explicit shuffles with computed logical indices, and
 * ballot consumers whose result depends on bits at or above L, which are
 * masked to the logical width.
 *
 * The driver must inflate dispatch to launch ceil(workgroup_size / L) waves
 * instead of ceil(workgroup_size / W), and must adjust local_invocation_index
 * computation accordingly.
 *
 * The wave mapping makes subgroup_id and num_subgroups pass through
 * unchanged: each wave hosts exactly one logical subgroup, so the wave
 * index is the logical subgroup index and the wave count is the logical
 * subgroup count. This relies on the driver pinning the wave size (see
 * nir_intrinsic_ballot below): without a pin the implementation could
 * split a workgroup into more, narrower waves than the logical subgroup
 * count, and num_subgroups would over-report. The final wave may be
 * partial; lanes beyond the logical subgroup in it are dead either way.
 *
 * Barriers: the entry guard makes dead lanes return before any
 * workgroup barrier in the kernel body, so barriers are only executed
 * by the live lanes of each wave. This is outside what SPIR-V
 * guarantees (all invocations of the workgroup must execute the
 * barrier); it works on hardware where a wave is considered to have
 * reached the barrier when any of its lanes does, which was verified
 * empirically on ANV. Treat with care on other backends.
 *
 * Preconditions:
 * - logical_size and physical_size are both powers of two
 * - logical_size < physical_size
 * - logical_size >= 4 (quad ops need at least 4 lanes)
 * - ballot_bit_size/ballot_components match the representation the
 *   frontend produced for subgroup ballots and masks (uvec4 for
 *   spirv_to_nir kernels and zink)
 */

typedef struct {
   uint8_t logical_size;
   uint8_t physical_size;
   uint8_t packing_ratio; /* physical_size / logical_size */
   uint8_t ballot_bit_size;
   uint8_t ballot_components;
   bool lower_cs_system_values;
} nir_emulate_subgroups_options;

/* Total number of work items in the workgroup as the shader sees it.
 *
 * For fixed-size workgroups this is a compile-time constant. For
 * variable-size workgroups the runtime workgroup size is the inflated
 * dispatch size, so dimension 0 must be scaled back down by the
 * physical/logical ratio. That is only knowable in the frontend
 * (dispatch inflation) mode; in native-driver mode the driver owns
 * the variable workgroup geometry.
 */
static nir_def *
logical_workgroup_total(nir_builder *b,
                        const nir_emulate_subgroups_options *opts)
{
   if (!b->shader->info.workgroup_size_variable) {
      const uint16_t *ws = b->shader->info.workgroup_size;
      return nir_imm_int(b, ws[0] * ws[1] * ws[2]);
   }

   const unsigned ratio = opts->physical_size / opts->logical_size;
   nir_def *wg = nir_load_workgroup_size(b);
   nir_def *x = nir_udiv_imm(b, nir_channel(b, wg, 0), ratio);
   return nir_imul(b, x, nir_imul(b, nir_channel(b, wg, 1), nir_channel(b, wg, 2)));
}

/* True when the workgroup may contain a partial final subgroup and
 * its logical size is computable, so tails can be masked.
 */
static bool
tail_masking_possible(const nir_shader *shader,
                      const nir_emulate_subgroups_options *opts)
{
   if (shader->info.workgroup_size_variable)
      return opts->lower_cs_system_values;

   const uint16_t *ws = shader->info.workgroup_size;
   return (ws[0] * ws[1] * ws[2]) % opts->logical_size != 0;
}

/* Tail-aware logical subgroup size: the number of real work items in
 * this wave's subgroup. Each wave hosts one logical subgroup covering
 * items [subgroup_id * L, subgroup_id * L + L); when the workgroup
 * size is not a multiple of L the last subgroup is partial.
 */
static nir_def *
emulated_subgroup_size(nir_builder *b,
                       const nir_emulate_subgroups_options *opts)
{
   if (!tail_masking_possible(b->shader, opts))
      return nir_imm_int(b, opts->logical_size);

   nir_def *total = logical_workgroup_total(b, opts);
   nir_def *sg_id = nir_load_subgroup_id(b);
   nir_def *remaining = nir_isub(b, total,
                                 nir_imul_imm(b, sg_id, opts->logical_size));
   return nir_umin(b, remaining, nir_imm_int(b, opts->logical_size));
}

/* Broadcast a component-0 mask to the ballot representation, zeroing
 * the remaining components.
 */
static nir_def *
ballot_mask_vec(nir_builder *b, nir_def *comp0,
                const nir_emulate_subgroups_options *opts)
{
   assert(comp0->num_components == 1);
   assert(comp0->bit_size == opts->ballot_bit_size);

   if (opts->ballot_components == 1)
      return comp0;

   nir_def *zero = nir_imm_intN_t(b, 0, opts->ballot_bit_size);
   switch (opts->ballot_components) {
   case 2:
      return nir_vec2(b, comp0, zero);
   case 3:
      return nir_vec3(b, comp0, zero, zero);
   default:
      return nir_vec4(b, comp0, zero, zero, zero);
   }
}

/* The ballot-consuming intrinsics must arrive in the representation
 * the options describe; a mismatch would silently produce wrongly
 * shaped (or wrongly counted) code.
 */
static bool
ballot_shape_matches(const nir_def *ballot,
                     const nir_emulate_subgroups_options *opts)
{
   return ballot->num_components == opts->ballot_components &&
          ballot->bit_size == opts->ballot_bit_size;
}

/* Sum of the per-component popcounts, as nir_lower_subgroups does. */
static nir_def *
vec_bit_count(nir_builder *b, nir_def *value)
{
   nir_def *vec_result = nir_bit_count(b, value);
   nir_def *result = nir_channel(b, vec_result, 0);
   for (unsigned i = 1; i < value->num_components; i++)
      result = nir_iadd(b, result, nir_channel(b, vec_result, i));
   return result;
}

/* Ballot mask covering every real item of this (possibly partial)
 * subgroup: (1 << subgroup_size) - 1 in the first component, zero
 * elsewhere, matching the emulated ballot representation.
 */
static nir_def *
full_ballot_mask(nir_builder *b,
                 const nir_emulate_subgroups_options *opts)
{
   nir_def *sg_size = emulated_subgroup_size(b, opts);
   if (sg_size->bit_size != opts->ballot_bit_size)
      sg_size = nir_u2uN(b, sg_size, opts->ballot_bit_size);

   nir_def *one = nir_imm_intN_t(b, 1, opts->ballot_bit_size);
   nir_def *mask = nir_isub(b, nir_ishl(b, one, sg_size), one);

   return ballot_mask_vec(b, mask, opts);
}

static nir_def *
emulated_ballot(nir_builder *b, nir_def *src,
                const nir_emulate_subgroups_options *opts)
{
   nir_def *full = nir_ballot(b, opts->ballot_components,
                              opts->ballot_bit_size, src);

   if (opts->ballot_components == 1) {
      return nir_iand_imm(b, full,
                          (1ull << opts->logical_size) - 1);
   }

   assert(opts->logical_size <= opts->ballot_bit_size &&
          "logical_size > ballot_bit_size not yet implemented");

   /* Mask component 0 to L bits, zero the rest. */
   nir_def *comp0 = nir_iand_imm(b, nir_channel(b, full, 0),
                                 (1ull << opts->logical_size) - 1);
   return ballot_mask_vec(b, comp0, opts);
}

/* Logical local invocation index: subgroup_id * L + lane. */
static nir_def *
emulated_local_invocation_index(nir_builder *b,
                                const nir_emulate_subgroups_options *opts)
{
   return nir_iadd(b,
                   nir_imul_imm(b, nir_load_subgroup_id(b),
                                opts->logical_size),
                   nir_load_subgroup_invocation(b));
}

/* Logical local invocation id, decomposed from the index. Only dimension 0
 * of the dispatch is inflated, and it is deflated the same way here.
 */
static nir_def *
emulated_local_invocation_id(nir_builder *b,
                             const nir_emulate_subgroups_options *opts)
{
   nir_def *index = emulated_local_invocation_index(b, opts);
   nir_def *size_x, *size_y;
   if (!b->shader->info.workgroup_size_variable) {
      size_x = nir_imm_int(b, b->shader->info.workgroup_size[0]);
      size_y = nir_imm_int(b, b->shader->info.workgroup_size[1]);
   } else {
      nir_def *wg = nir_load_workgroup_size(b);
      size_x = nir_udiv_imm(b, nir_channel(b, wg, 0), opts->packing_ratio);
      size_y = nir_channel(b, wg, 1);
   }
   nir_def *id_x = nir_umod(b, index, size_x);
   nir_def *id_y = nir_umod(b, nir_udiv(b, index, size_x), size_y);
   nir_def *id_z = nir_udiv(b, index, nir_imul(b, size_x, size_y));
   return nir_vec3(b, id_x, id_y, id_z);
}

/* Logical global invocation id. nir_lower_compute_system_values adds the
 * base workgroup id by rewriting load_global_invocation_id itself; this
 * pass removes that intrinsic first, so the base has to be added here or
 * grid splitting (rusticl) would compute aliased global ids. When the
 * frontend does not use a base workgroup id, the load is lowered to zero.
 */
static nir_def *
emulated_global_invocation_id(nir_builder *b, unsigned bit_size,
                              const nir_emulate_subgroups_options *opts)
{
   nir_def *local_id = emulated_local_invocation_id(b, opts);
   nir_def *wg_size;
   if (!b->shader->info.workgroup_size_variable) {
      wg_size = nir_imm_ivec3(b,
                              b->shader->info.workgroup_size[0],
                              b->shader->info.workgroup_size[1],
                              b->shader->info.workgroup_size[2]);
   } else {
      nir_def *wg = nir_load_workgroup_size(b);
      nir_def *x = nir_udiv_imm(b, nir_channel(b, wg, 0), opts->packing_ratio);
      wg_size = nir_vector_insert_imm(b, wg, x, 0);
   }
   nir_def *group_id = nir_iadd(b, nir_load_workgroup_id(b),
                                nir_load_base_workgroup_id(b, 32));

   if (bit_size > 32) {
      /* Widen before the multiply: workgroup_id * workgroup_size can
       * overflow 32 bits for large global sizes.
       */
      return nir_iadd(b,
                      nir_imul(b, nir_u2uN(b, group_id, bit_size),
                               nir_u2uN(b, wg_size, bit_size)),
                      nir_u2uN(b, local_id, bit_size));
   }
   return nir_iadd(b, nir_imul(b, group_id, wg_size), local_id);
}

static nir_def *
emulate_subgroups_instr(nir_builder *b, nir_intrinsic_instr *intrin,
                        const nir_emulate_subgroups_options *opts)
{
   switch (intrin->intrinsic) {

   case nir_intrinsic_load_subgroup_size:
      return emulated_subgroup_size(b, opts);

   case nir_intrinsic_load_max_subgroup_size:
      /* The maximum size of a subgroup of this shader is the requested
       * (logical) size, whether or not nir_lower_system_values already
       * folded it from api_subgroup_size before this pass cleared it.
       */
      return nir_imm_int(b, opts->logical_size);

   case nir_intrinsic_load_subgroup_eq_mask: {
      assert(ballot_shape_matches(&intrin->def, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *comp0 = nir_ishl(b, nir_imm_intN_t(b, 1, opts->ballot_bit_size), lane);
      return ballot_mask_vec(b, comp0, opts);
   }

   case nir_intrinsic_load_subgroup_ge_mask: {
      assert(ballot_shape_matches(&intrin->def, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *comp0 = nir_iand_imm(b,
                                    nir_ishl(b, nir_imm_intN_t(b, ~0ull, opts->ballot_bit_size), lane),
                                    (1ull << opts->logical_size) - 1);
      return ballot_mask_vec(b, comp0, opts);
   }

   case nir_intrinsic_load_subgroup_gt_mask: {
      assert(ballot_shape_matches(&intrin->def, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *comp0 = nir_iand_imm(b,
                                    nir_ishl(b, nir_imm_intN_t(b, ~1ull, opts->ballot_bit_size), lane),
                                    (1ull << opts->logical_size) - 1);
      return ballot_mask_vec(b, comp0, opts);
   }

   case nir_intrinsic_load_subgroup_le_mask: {
      assert(ballot_shape_matches(&intrin->def, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *next = nir_iadd_imm(b, lane, 1);
      nir_def *comp0 = nir_bcsel(b, nir_uge_imm(b, next, opts->ballot_bit_size),
                                 nir_imm_intN_t(b, ~0ull, opts->ballot_bit_size),
                                 nir_iadd_imm(b, nir_ishl(b, nir_imm_intN_t(b, 1, opts->ballot_bit_size), next), -1));
      return ballot_mask_vec(b, comp0, opts);
   }

   case nir_intrinsic_load_subgroup_lt_mask: {
      assert(ballot_shape_matches(&intrin->def, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *comp0 = nir_bcsel(b, nir_ieq_imm(b, lane, 0),
                                 nir_imm_intN_t(b, 0, opts->ballot_bit_size),
                                 nir_iadd_imm(b, nir_ishl(b, nir_imm_intN_t(b, 1, opts->ballot_bit_size), lane), -1));
      return ballot_mask_vec(b, comp0, opts);
   }

      /* Votes, elect and first_invocation need no rewriting: the entry guard
       * has made every lane >= logical_size inactive by the time the kernel
       * body runs (nir_lower_returns moves the body into the else branch of
       * the guard), so the hardware operations are already scoped to the live
       * lanes of the logical subgroup. Rewriting them with ballot arithmetic
       * would be both more code and wrong: a vote comparing against the full
       * logical mask returns false whenever a lane is inactive, e.g. in
       * divergent control flow.
       */

   case nir_intrinsic_ballot:
      assert(ballot_shape_matches(&intrin->def, opts));
      return emulated_ballot(b, intrin->src[0].ssa, opts);

   case nir_intrinsic_ballot_bit_count_reduce: {
      /* Bits at or above the logical size do not represent work items;
       * mask them off like nir_lower_subgroups masks to the subgroup size.
       */
      nir_def *ballot = intrin->src[0].ssa;
      assert(ballot_shape_matches(ballot, opts));
      nir_def *masked = nir_iand(b, ballot, full_ballot_mask(b, opts));
      if (ballot->num_components == 1)
         return nir_bit_count(b, masked);
      return nir_ballot_bit_count_reduce(b, masked);
   }

   case nir_intrinsic_ballot_bit_count_inclusive: {
      nir_def *ballot = intrin->src[0].ssa;
      assert(ballot_shape_matches(ballot, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *le_mask = nir_iadd_imm(b,
                                      nir_ishl(b, nir_imm_intN_t(b, 2, opts->ballot_bit_size), lane),
                                      -1);
      nir_def *masked = nir_iand(b, ballot, ballot_mask_vec(b, le_mask, opts));
      return vec_bit_count(b, masked);
   }

   case nir_intrinsic_ballot_bit_count_exclusive: {
      nir_def *ballot = intrin->src[0].ssa;
      assert(ballot_shape_matches(ballot, opts));
      nir_def *lane = nir_load_subgroup_invocation(b);
      nir_def *lt_mask = nir_bcsel(b, nir_ieq_imm(b, lane, 0),
                                   nir_imm_intN_t(b, 0, opts->ballot_bit_size),
                                   nir_iadd_imm(b, nir_ishl(b, nir_imm_intN_t(b, 1, opts->ballot_bit_size), lane), -1));
      nir_def *masked = nir_iand(b, ballot, ballot_mask_vec(b, lt_mask, opts));
      return vec_bit_count(b, masked);
   }

   case nir_intrinsic_ballot_find_msb: {
      /* The most significant work item bit must not be a bit above the
       * logical size.
       */
      nir_def *ballot = intrin->src[0].ssa;
      assert(ballot_shape_matches(ballot, opts));
      nir_def *masked = nir_iand(b, ballot, full_ballot_mask(b, opts));
      if (ballot->num_components == 1)
         return nir_ufind_msb(b, masked);
      return nir_ballot_find_msb(b, masked);
   }

   case nir_intrinsic_load_local_invocation_index:
      if (!opts->lower_cs_system_values)
         return NULL;
      return emulated_local_invocation_index(b, opts);

   case nir_intrinsic_load_local_invocation_id:
      if (!opts->lower_cs_system_values)
         return NULL;
      return emulated_local_invocation_id(b, opts);

   case nir_intrinsic_load_global_invocation_id:
      if (!opts->lower_cs_system_values)
         return NULL;
      return emulated_global_invocation_id(b, intrin->def.bit_size, opts);

   case nir_intrinsic_load_global_invocation_index: {
      /* get_global_linear_id(). nir_lower_compute_system_values lowers this
       * intrinsic from a fresh load_global_invocation_id that this pass
       * never sees, so it would be computed from the inflated dispatch;
       * lower it here from the logical ids, with the same formula the
       * compute lowering uses. The global size is not inflated, so it can
       * be used as-is.
       */
      if (!opts->lower_cs_system_values)
         return NULL;
      nir_def *gid = emulated_global_invocation_id(b, 32, opts);
      nir_def *global_size = nir_load_global_size(b, 32);
      nir_def *index =
         nir_iadd(b, nir_channel(b, gid, 0),
                  nir_imul(b, nir_iadd(b, nir_channel(b, gid, 1), nir_imul(b, nir_channel(b, gid, 2), nir_channel(b, global_size, 1))),
                           nir_channel(b, global_size, 0)));
      return nir_u2uN(b, index, intrin->def.bit_size);
   }

   case nir_intrinsic_rotate: {
      /* The lane arithmetic is relative to the subgroup size: rotate
       * returns the value from lane (lane + delta) mod N where N is the
       * maximum subgroup size. Hardware does the modulo at the physical
       * wave width, which reads the dead lanes between the logical
       * subgroup and the wave edge. Rewrite to an explicit shuffle with
       * the logical index.
       */
      nir_def *delta = intrin->src[1].ssa;
      nir_def *lane = nir_load_subgroup_invocation(b);
      const unsigned cluster_size = nir_intrinsic_cluster_size(intrin);

      /* A cluster wrapping the whole subgroup is the same as no cluster;
       * treat a cluster that is at least the subgroup size that way so the
       * generated index stays within the logical subgroup.
       */
      if (cluster_size && cluster_size < opts->logical_size) {
         nir_def *mask = nir_imm_int(b, cluster_size - 1);
         nir_def *index = nir_iadd(b, lane, delta);
         index = nir_iand(b, index, mask);
         index = nir_iadd(b, index, nir_iand(b, lane, nir_inot(b, mask)));
         return nir_shuffle(b, intrin->src[0].ssa, index);
      }

      /* Wrap at the (possibly partial) subgroup size, not the compile-time
       * logical size: in a ragged tail subgroup the lanes at the tail edge
       * are dead, and wrapping at L would read them. emulated_subgroup_size
       * folds to a constant when the workgroup is a multiple of L.
       */
      nir_def *size = emulated_subgroup_size(b, opts);
      nir_def *index = nir_umod(b, nir_iadd(b, lane, delta), size);
      return nir_shuffle(b, intrin->src[0].ssa, index);
   }

   case nir_intrinsic_shuffle_up_intel:
   case nir_intrinsic_shuffle_down_intel: {
      /* The two-argument Intel shuffles wrap at the subgroup edge: past
       * lane N-1 the result comes from the second operand at the low
       * lanes. Hardware wraps at the physical wave edge instead, so wrap
       * explicitly at the emulated subgroup size, mirroring
       * lower_intel_shuffle() (which uses load_subgroup_size): wrapping at
       * the compile-time L would read the dead lanes of a ragged tail
       * subgroup, and emulated_subgroup_size folds to a constant when
       * there is no tail.
       *
       *   UP(a, b, delta) == DOWN(a, b, N - delta)
       *
       * and DOWN's operands are (Current, Next) while UP's are
       * (Previous, Current), so the operand order needs no flipping.
       */
      nir_def *size = emulated_subgroup_size(b, opts);
      nir_def *delta = intrin->src[2].ssa;

      if (intrin->intrinsic == nir_intrinsic_shuffle_up_intel)
         delta = nir_isub(b, size, delta);

      nir_def *index = nir_iadd(b, nir_load_subgroup_invocation(b), delta);
      nir_def *current = nir_shuffle(b, intrin->src[0].ssa, index);
      nir_def *next =
         nir_shuffle(b, intrin->src[1].ssa, nir_isub(b, index, size));
      return nir_bcsel(b, nir_ilt(b, index, size), current, next);
   }

   case nir_intrinsic_load_workgroup_size:
      if (!opts->lower_cs_system_values)
         return NULL;
      if (!b->shader->info.workgroup_size_variable)
         return NULL; /* already folded to constant — correct as-is */
      /* Variable workgroup size: the runtime value will be inflated by
       * the packing ratio. Deflate dimension 0 back to original.
       */
      {
         nir_def *wg_size = nir_load_workgroup_size(b);
         nir_def *x = nir_udiv_imm(b, nir_channel(b, wg_size, 0),
                                   opts->packing_ratio);
         return nir_vector_insert_imm(b, wg_size, x, 0);
      }

   default:
      return NULL;
   }
}

bool
nir_emulate_subgroups(nir_shader *shader,
                      unsigned logical_size,
                      unsigned physical_size,
                      unsigned ballot_bit_size,
                      unsigned ballot_components,
                      bool lower_cs_system_values)
{
   assert(util_is_power_of_two_nonzero(logical_size));
   assert(util_is_power_of_two_nonzero(physical_size));
   assert(logical_size < physical_size);
   assert(logical_size >= 4);

   nir_emulate_subgroups_options opts = {
      .logical_size = logical_size,
      .physical_size = physical_size,
      .packing_ratio = physical_size / logical_size,
      .ballot_bit_size = ballot_bit_size,
      .ballot_components = ballot_components,
      .lower_cs_system_values = lower_cs_system_values,
   };

   bool progress = false;
   nir_foreach_function_impl(impl, shader) {
      bool impl_progress = false;
      nir_builder b = nir_builder_create(impl);

      nir_foreach_block(block, impl) {
         nir_foreach_instr_safe(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;

            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            b.cursor = nir_before_instr(instr);

            nir_def *replacement =
               emulate_subgroups_instr(&b, intrin, &opts);

            if (replacement) {
               nir_def_rewrite_uses(&intrin->def, replacement);
               nir_instr_remove(instr);
               impl_progress = true;
            }
         }
      }

      /* Exec guard: lanes that do not correspond to a real work item
       * must not execute the kernel body.
       *
       * Every wave hosts one L-item logical subgroup in its low lanes,
       * so lanes >= L are dead in all of them. Additionally, when the
       * workgroup size is not a multiple of L, the final subgroup is
       * partial and the inflated dispatch gives its absent items live
       * lanes. Their deflated local and global IDs alias real items,
       * so they must be killed explicitly — the second masking layer
       * on top of the lane < L guard.
       *
       * The guard is inserted after the instruction walk above: the
       * loads it emits must not be visited by the walk, or the
       * workgroup size deflation would apply twice to the guard's own
       * total computation.
       */
      b.cursor = nir_before_impl(impl);
      nir_def *lane = nir_load_subgroup_invocation(&b);
      nir_def *active = nir_ult_imm(&b, lane, logical_size);
      if (tail_masking_possible(shader, &opts)) {
         nir_def *total = logical_workgroup_total(&b, &opts);
         nir_def *linear = nir_iadd(&b,
                                    nir_imul_imm(&b,
                                                 nir_load_subgroup_id(&b),
                                                 logical_size),
                                    lane);
         active = nir_iand(&b, active, nir_ult(&b, linear, total));
      }
      nir_push_if(&b, nir_inot(&b, active));
      nir_jump(&b, nir_jump_return);
      nir_pop_if(&b, NULL);
      nir_lower_returns_impl(impl);
      impl_progress = true;

      /* The guard insertion and nir_lower_returns_impl add blocks, so
       * no control-flow metadata survives.
       */
      progress |= nir_progress(impl_progress, impl,
                               nir_metadata_none);
   }

   if (progress) {
      shader->info.subgroups_emulated = true;
      shader->info.emulated_subgroup_size = logical_size;
      shader->info.api_subgroup_size = 0;
      /* Lanes up to physical_size-1 exist after emulation; describing the
       * shader with the logical range would let range analysis prove the
       * entry guard's lane < L true and fold it away (nir_opt_uub).
       */
      shader->info.min_subgroup_size = physical_size;
      shader->info.max_subgroup_size = physical_size;
   }

   return progress;
}
