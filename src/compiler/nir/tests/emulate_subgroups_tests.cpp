/*
 * Copyright © 2026 Red Hat, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nir_test.h"

class nir_emulate_subgroups_test : public nir_test {
 public:
   nir_emulate_subgroups_test()
       : nir_test("nir_emulate_subgroups_tests", MESA_SHADER_KERNEL)
   {
      b->shader->info.workgroup_size[0] = 64;
      b->shader->info.workgroup_size[1] = 1;
      b->shader->info.workgroup_size[2] = 1;
   }

   /* Returns the value fed to the store_deref of a 32-bit variable with
    * the given component count, skipping the bool return-value stores
    * the guard inserts.
    */
   nir_def *find_stored_value(unsigned components)
   {
      nir_foreach_block(block, b->impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;
            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            if (intrin->intrinsic != nir_intrinsic_store_deref)
               continue;
            nir_deref_instr *deref = nir_src_as_deref(intrin->src[0]);
            if (glsl_get_bit_size(deref->type) == 32 &&
                glsl_get_components(deref->type) == components)
               return intrin->src[1].ssa;
         }
      }
      return NULL;
   }

   void store(nir_def *def)
   {
      const glsl_type *t = def->bit_size == 1
                               ? glsl_bool_type()
                               : glsl_vector_type(GLSL_TYPE_UINT, def->num_components);
      nir_variable *out =
         nir_variable_create(b->shader, nir_var_mem_global, t, "out");
      nir_store_var(b, out, def, BITFIELD_MASK(def->num_components));
   }

   /* Value stored to the global out variable, if it is constant. */
   nir_def *stored_global()
   {
      nir_foreach_block(block, b->impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;
            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            if (intrin->intrinsic != nir_intrinsic_store_deref)
               continue;
            nir_deref_instr *deref = nir_src_as_deref(intrin->src[0]);
            if (deref->modes == nir_var_mem_global)
               return intrin->src[1].ssa;
         }
      }
      return NULL;
   }

   unsigned count_intrinsic(nir_intrinsic_op op)
   {
      unsigned n = 0;
      nir_foreach_block(block, b->impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_intrinsic &&
                nir_instr_as_intrinsic(instr)->intrinsic == op)
               n++;
         }
      }
      return n;
   }

   unsigned count_ops(nir_op op)
   {
      unsigned n = 0;
      nir_foreach_block(block, b->impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_alu &&
                nir_instr_as_alu(instr)->op == op)
               n++;
         }
      }
      return n;
   }

   void opt()
   {
      bool progress;
      do {
         progress = false;
         NIR_PASS(progress, b->shader, nir_opt_copy_prop);
         NIR_PASS(progress, b->shader, nir_opt_constant_folding);
         NIR_PASS(progress, b->shader, nir_opt_algebraic);
         NIR_PASS(progress, b->shader, nir_opt_dead_cf);
         NIR_PASS(progress, b->shader, nir_opt_dce);
         NIR_PASS(progress, b->shader, nir_opt_cse);
      } while (progress);
   }

   /* What zink does for an emulated kernel pinned to wave size W. */
   void zink_lower_subgroups(unsigned wave)
   {
      nir_lower_subgroups_options o = {};
      o.subgroup_size = wave;
      o.ballot_bit_size = 32;
      o.ballot_components = 4;
      o.lower_to_scalar = true;
      o.lower_subgroup_masks = true;
      o.lower_inverse_ballot = true;
      NIR_PASS(_, b->shader, nir_lower_subgroups, &o);
   }
};

/* The CL frontend produces uvec4 ballots and ballot_bit_count_inclusive
 * has a scalar destination. Check that the pass emits a scalar.
 */
TEST_F(nir_emulate_subgroups_test, ballot_bit_count_inclusive_shape)
{
   nir_def *lane = nir_load_subgroup_invocation(b);
   nir_def *pred = nir_ilt_imm(b, lane, 4);
   nir_def *ballot = nir_ballot(b, 4, 32, pred);
   nir_def *count = nir_ballot_bit_count_inclusive(b, ballot);

   nir_variable *out =
      nir_local_variable_create(b->impl, glsl_uint_type(), "out");
   nir_store_var(b, out, count, 1);

   nir_validate_shader(b->shader, "before");

   bool progress = nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true);
   ASSERT_TRUE(progress);

   /* Find the store and check the shape of what feeds it. */
   nir_def *stored = find_stored_value(1);
   ASSERT_NE(stored, (nir_def *)NULL);
   EXPECT_EQ(stored->num_components, 1)
      << "ballot_bit_count_inclusive replacement must be scalar";
   EXPECT_EQ(stored->bit_size, 32);

   nir_validate_shader(b->shader, "after");
}

/* Same for the exclusive variant. */
TEST_F(nir_emulate_subgroups_test, ballot_bit_count_exclusive_shape)
{
   nir_def *lane = nir_load_subgroup_invocation(b);
   nir_def *pred = nir_ilt_imm(b, lane, 4);
   nir_def *ballot = nir_ballot(b, 4, 32, pred);
   nir_def *count = nir_ballot_bit_count_exclusive(b, ballot);

   nir_variable *out =
      nir_local_variable_create(b->impl, glsl_uint_type(), "out");
   nir_store_var(b, out, count, 1);

   bool progress = nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true);
   ASSERT_TRUE(progress);

   nir_def *stored = find_stored_value(1);
   ASSERT_NE(stored, (nir_def *)NULL);
   EXPECT_EQ(stored->num_components, 1)
      << "ballot_bit_count_exclusive replacement must be scalar";

   nir_validate_shader(b->shader, "after");
}

/* The subgroup mask system values are ballot-shaped (uvec4 for zink). */
TEST_F(nir_emulate_subgroups_test, subgroup_eq_mask_shape)
{
   nir_def *mask = nir_load_subgroup_eq_mask(b, 4, 32);

   nir_variable *out =
      nir_local_variable_create(b->impl, glsl_uvec4_type(), "out");
   nir_store_var(b, out, mask, 0xf);

   bool progress = nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true);
   ASSERT_TRUE(progress);

   nir_def *stored = find_stored_value(4);
   ASSERT_NE(stored, (nir_def *)NULL);
   EXPECT_EQ(stored->num_components, 4)
      << "load_subgroup_eq_mask replacement must keep the ballot shape";
   EXPECT_EQ(stored->bit_size, 32);

   nir_validate_shader(b->shader, "after");
}

/* Votes pass through unrewritten: the entry guard makes lanes >= L inactive
 * before the body runs, so the hardware vote is already scoped to the live
 * lanes. A ballot rewrite comparing against the full logical mask would
 * return false in divergent control flow.
 */
TEST_F(nir_emulate_subgroups_test, vote_all_passes_through_in_divergent_cf)
{
   nir_def *lane = nir_load_subgroup_invocation(b);
   nir_push_if(b, nir_ult_imm(b, lane, 4));
   store(nir_vote_all(b, 1, nir_imm_true(b)));
   nir_pop_if(b, NULL);

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   EXPECT_EQ(count_intrinsic(nir_intrinsic_vote_all), 1u)
      << "vote_all must survive as an intrinsic";
   EXPECT_EQ(count_intrinsic(nir_intrinsic_ballot), 0u)
      << "vote_all was rewritten to ballot(x) == full_mask, which is false "
         "whenever any lane of the logical subgroup is inactive";
}

/* vote_ieq has src_comp=[0]; a vector source must not be fed to a ballot. */
TEST_F(nir_emulate_subgroups_test, vote_ieq_vector_source_passes_through)
{
   nir_def *lane = nir_load_subgroup_invocation(b);
   store(nir_vote_ieq(b, 32, nir_vec2(b, lane, lane)));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   EXPECT_EQ(count_intrinsic(nir_intrinsic_vote_ieq), 1u);
   nir_validate_shader(b->shader, "after");
}

/* sub_group_ballot_bit_count only counts bits that represent work items of
 * the sub-group: under sg8 emulation on a wave-16 device, bits 8..15 of a
 * user-constructed ballot must not be counted.
 */
TEST_F(nir_emulate_subgroups_test, ballot_bit_count_reduce_masks_to_logical_size)
{
   nir_def *ballot = nir_imm_ivec4(b, -1, 0, 0, 0);
   store(nir_ballot_bit_count_reduce(b, ballot));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 16, 32, 4, true));
   zink_lower_subgroups(16);
   opt();

   nir_def *v = stored_global();
   ASSERT_TRUE(v && nir_src_is_const(nir_src_for_ssa(v)));
   EXPECT_EQ(nir_scalar_as_uint(nir_get_scalar(v, 0)), 8u);
}

TEST_F(nir_emulate_subgroups_test, ballot_find_msb_masks_to_logical_size)
{
   nir_def *ballot = nir_imm_ivec4(b, -1, 0, 0, 0);
   store(nir_ballot_find_msb(b, ballot));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 16, 32, 4, true));
   zink_lower_subgroups(16);
   opt();

   nir_def *v = stored_global();
   ASSERT_TRUE(v && nir_src_is_const(nir_src_for_ssa(v)));
   EXPECT_EQ(nir_scalar_as_uint(nir_get_scalar(v, 0)), 7u);
}

/* get_max_sub_group_size() is the logical size for an emulated kernel, with
 * or without nir_lower_system_values having folded it first.
 */
TEST_F(nir_emulate_subgroups_test, max_subgroup_size_is_logical)
{
   b->shader->info.api_subgroup_size = 8;
   store(nir_load_max_subgroup_size(b));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   nir_def *v = stored_global();
   ASSERT_TRUE(v && nir_src_is_const(nir_src_for_ssa(v)));
   EXPECT_EQ(nir_scalar_as_uint(nir_get_scalar(v, 0)), 8u);
}

/* spirv_to_nir sets min/max_subgroup_size = api size; the pass resets them
 * to the physical size, or range analysis proves the entry guard true and
 * nir_opt_uub folds it away.
 */
TEST_F(nir_emulate_subgroups_test, entry_guard_survives_nir_opt_uub)
{
   b->shader->info.api_subgroup_size = 8;
   b->shader->info.min_subgroup_size = 8;
   b->shader->info.max_subgroup_size = 8;
   store(nir_load_subgroup_invocation(b));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 16, 32, 4, true));
   opt();

   nir_opt_uub_options uo = {};
   NIR_PASS(_, b->shader, nir_opt_uub, &uo);
   opt();

   EXPECT_EQ(count_intrinsic(nir_intrinsic_load_subgroup_invocation), 1u)
      << "the kernel body must still be guarded";
}

/* get_global_id() must include the base workgroup id rusticl uses when it
 * splits a launch into several grids; nir_lower_compute_system_values adds
 * it by rewriting load_global_invocation_id, which the emulation pass
 * removes first.
 */
TEST_F(nir_emulate_subgroups_test, global_id_keeps_base_workgroup_id)
{
   store(nir_load_global_invocation_id(b, 32));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   nir_lower_compute_system_values_options o = {};
   o.has_base_workgroup_id = true;
   o.has_global_size = true;
   NIR_PASS(_, b->shader, nir_lower_compute_system_values, &o);

   EXPECT_GT(count_intrinsic(nir_intrinsic_load_base_workgroup_id), 0u);
   nir_validate_shader(b->shader, "after");
}

/* get_global_linear_id() is load_global_invocation_index, which the compute
 * lowering expands from a fresh load_global_invocation_id; the pass lowers
 * it from the logical ids so no physical local id appears.
 */
TEST_F(nir_emulate_subgroups_test, global_linear_id_uses_logical_ids)
{
   store(nir_load_global_invocation_index(b, 32));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   nir_lower_compute_system_values_options o = {};
   o.has_base_workgroup_id = true;
   o.has_global_size = true;
   NIR_PASS(_, b->shader, nir_lower_compute_system_values, &o);

   EXPECT_EQ(count_intrinsic(nir_intrinsic_load_local_invocation_id), 0u)
      << "physical local_invocation_id survives";
   EXPECT_EQ(count_intrinsic(nir_intrinsic_load_global_invocation_id), 0u);
}

/* rotate and the two-argument Intel shuffles wrap at the (possibly partial)
 * subgroup size: with a ragged workgroup the wrap must use the varying size,
 * with an aligned one it folds to a constant.
 */
TEST_F(nir_emulate_subgroups_test, rotate_wraps_at_tail_aware_size)
{
   b->shader->info.workgroup_size[0] = 48; /* 6 subgroups of 8, tail of 0? 48 = 6*8 */
   nir_def *val = nir_load_subgroup_invocation(b);
   store(nir_rotate(b, val, nir_imm_int(b, 1)));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   /* 48 % 8 == 0: no tail, the wrap divisor is constant. */
   nir_foreach_block(block, b->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_alu)
            continue;
         nir_alu_instr *alu = nir_instr_as_alu(instr);
         if (alu->op == nir_op_umod)
            EXPECT_TRUE(nir_src_is_const(nir_src_for_ssa(alu->src[1].src.ssa)));
      }
   }
}

TEST_F(nir_emulate_subgroups_test, rotate_ragged_workgroup_uses_varying_size)
{
   b->shader->info.workgroup_size[0] = 52; /* 6 full subgroups + tail of 4 */
   nir_def *val = nir_load_subgroup_invocation(b);
   store(nir_rotate(b, val, nir_imm_int(b, 1)));

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   /* The wrap divisor must vary with the subgroup id, or the tail
    * subgroup's rotate reads dead lanes.
    */
   bool found_varying_umod = false;
   nir_foreach_block(block, b->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_alu)
            continue;
         nir_alu_instr *alu = nir_instr_as_alu(instr);
         if (alu->op == nir_op_umod &&
             !nir_src_is_const(nir_src_for_ssa(alu->src[1].src.ssa)))
            found_varying_umod = true;
      }
   }
   EXPECT_TRUE(found_varying_umod);
}

TEST_F(nir_emulate_subgroups_test, intel_shuffle_ragged_workgroup_uses_varying_size)
{
   b->shader->info.workgroup_size[0] = 52;
   nir_def *val = nir_load_subgroup_invocation(b);
   nir_def *sh = nir_shuffle_down_intel(b, val, val, nir_imm_int(b, 1));
   store(sh);

   ASSERT_TRUE(nir_emulate_subgroups(b->shader, 8, 32, 32, 4, true));

   /* The bcsel against the subgroup size must use the varying size. */
   bool found_varying_ilt = false;
   nir_foreach_block(block, b->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_alu)
            continue;
         nir_alu_instr *alu = nir_instr_as_alu(instr);
         if (alu->op == nir_op_ilt &&
             !nir_src_is_const(nir_src_for_ssa(alu->src[1].src.ssa)))
            found_varying_ilt = true;
      }
   }
   EXPECT_TRUE(found_varying_ilt);
   nir_validate_shader(b->shader, "after");
}
