/*
 * Copyright © 2018 Intel Corporation
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

#include "nir_control_flow.h"
#include "nir_defines.h"
#include "nir_exec.h"
#include "nir_test.h"

namespace {

class nir_exec_test : public nir_test {
 public:
   static constexpr int MAX_INPUTS = 10000;
   static constexpr int MAX_OUTPUTS = 32;

   int current_base = 0;
   nir_const_value inputs[MAX_INPUTS];
   uint32_t outputs[MAX_OUTPUTS][NIR_EXEC_WAVESIZE] = {};

   nir_exec_test();
   ~nir_exec_test();

   void run(nir_exec_mask_t active_mask = NIR_EXEC_LANE_FULL,
            nir_exec_mask_t non_helper_mask = NIR_EXEC_LANE_FULL);
   void run_until_barrier_then_resume(nir_exec_status *first,
                                      nir_exec_status *second);

   nir_def *uniform_input(nir_const_value val, uint32_t bit_size);
   nir_def *divergent_input(nir_const_value *val[NIR_EXEC_WAVESIZE],
                            uint32_t bit_size, uint32_t num_components);

   void assert_eq(nir_def *src0, nir_def *src1)
   {
      nir_unit_test_assert_eq(b, src0, src1);
   }

   void store_u32_output(int base, nir_def *src)
   {
      nir_store_output(b, src, nir_imm_int(b, 0),
                       base, 0, 0x1, 0, nir_type_uint32);
   }

   void expect_u32_output(unsigned base,
                          uint32_t v0, uint32_t v1,
                          uint32_t v2, uint32_t v3)
   {
      ASSERT_LT(base, (unsigned)MAX_OUTPUTS);
      EXPECT_EQ(outputs[base][0], v0);
      EXPECT_EQ(outputs[base][1], v1);
      EXPECT_EQ(outputs[base][2], v2);
      EXPECT_EQ(outputs[base][3], v3);
   }

 protected:
   nir_def *cond_per_lane(bool b0, bool b1, bool b2, bool b3)
   {
      nir_const_value v[NIR_EXEC_WAVESIZE] = { { .b = b0 }, { .b = b1 }, { .b = b2 }, { .b = b3 } };
      nir_const_value *p[NIR_EXEC_WAVESIZE] = { &v[0], &v[1], &v[2], &v[3] };
      return divergent_input(p, 1, 1);
   }

   nir_def *f32_per_lane(float v0, float v1, float v2, float v3)
   {
      nir_const_value v[NIR_EXEC_WAVESIZE] = { { .f32 = v0 }, { .f32 = v1 }, { .f32 = v2 }, { .f32 = v3 } };
      nir_const_value *p[NIR_EXEC_WAVESIZE] = { &v[0], &v[1], &v[2], &v[3] };
      return divergent_input(p, 32, 1);
   }

   nir_def *u32_per_lane(uint32_t v0, uint32_t v1, uint32_t v2, uint32_t v3)
   {
      nir_const_value v[NIR_EXEC_WAVESIZE] = { { .u32 = v0 }, { .u32 = v1 }, { .u32 = v2 }, { .u32 = v3 } };
      nir_const_value *p[NIR_EXEC_WAVESIZE] = { &v[0], &v[1], &v[2], &v[3] };
      return divergent_input(p, 32, 1);
   }

   nir_def *f32_uniform(float v)  { return uniform_input(nir_const_value{ .f32 = v }, 32); }
   nir_def *u32_uniform(uint32_t v) { return uniform_input(nir_const_value{ .u32 = v }, 32); }
   nir_def *bool_uniform(bool v)  { return uniform_input(nir_const_value{ .b = v }, 32); }

   nir_variable *new_scalar_var(const char *name)
   {
      return nir_local_variable_create(b->impl, glsl_float_type(), name);
   }

   nir_variable *new_u32_var(const char *name)
   {
      return nir_local_variable_create(b->impl, glsl_uint_type(), name);
   }
};

nir_exec_test::nir_exec_test()
    : nir_test::nir_test("nir_exec_test")
{
}

nir_exec_test::~nir_exec_test()
{
   if (HasFailure()) {
      printf("\nShader from the failed test:\n\n");
      nir_print_shader(b->shader, stdout);
   }
}

nir_def *
nir_exec_test::uniform_input(nir_const_value val, uint32_t bit_size)
{
   int base = current_base;
   for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      inputs[current_base].u32 = val.u32;
      current_base += 1;
   }
   return nir_unit_test_uniform_input(b, 1, bit_size, base);
}

nir_def *
nir_exec_test::divergent_input(nir_const_value *val[NIR_EXEC_WAVESIZE],
                               uint32_t bit_size,
                               uint32_t num_components)
{
   int base = current_base;
   for (uint32_t c = 0; c < num_components; c++) {
      for (int w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         nir_const_value *w_val = val[w];
         inputs[current_base].u32 = w_val[c].u32;
         current_base++;
      }
   }
   return nir_unit_test_divergent_input(b, num_components, bit_size, base);
}

static void
exec_load_input(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   nir_exec_test *test = (nir_exec_test *)state->exec->private_data;
   nir_const_value *u = &test->inputs[nir_intrinsic_base(instr)];
   for (int c = 0; c < instr->def.num_components; c++) {
      uint32_t *ssa = nir_exec_def_storage(state, &instr->def, c);
      nir_exec_foreach_wave(w)
         ssa[w] = u[c * NIR_EXEC_WAVESIZE + w].u32;
   }
}

static void
exec_assert_eq(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   assert(instr->intrinsic == nir_intrinsic_unit_test_assert_eq);
   for (int c = 0; c < instr->num_components; c++) {
      uint32_t *ssa0 = nir_exec_def_storage(state, instr->src[0].ssa, c);
      uint32_t *ssa1 = nir_exec_def_storage(state, instr->src[1].ssa, c);
      nir_exec_foreach_wave(w)
         ASSERT_EQ(ssa0[w], ssa1[w]);
   }
}

static void
exec_store_output(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   nir_exec_test *test = (nir_exec_test *)state->exec->private_data;
   unsigned base = nir_intrinsic_base(instr);
   unsigned write_mask = nir_intrinsic_write_mask(instr);

   ASSERT_LT(base + instr->num_components, (unsigned)nir_exec_test::MAX_OUTPUTS);

   for (int c = 0; c < instr->num_components; c++) {
      if (!(write_mask & (1u << c)))
         continue;

      uint32_t *src = nir_exec_def_storage(state, instr->src[0].ssa, c);
      nir_exec_foreach_active(w, state->cursor.exec_mask)
         test->outputs[base + c][w] = src[w];
   }
}

static nir_exec_callbacks callbacks = {
   .unit_test_uniform_input = exec_load_input,
   .unit_test_divergent_input = exec_load_input,
   .unit_test_assert_eq = exec_assert_eq,
   .store_output = exec_store_output,
};

static nir_exec_option exec_option{};

void
nir_exec_test::run(nir_exec_mask_t active_mask,
                   nir_exec_mask_t non_helper_mask)
{
   nir_exec *exec = nir_exec_create(b->shader, &callbacks, &exec_option, this);
   nir_exec_state *state = nir_exec_create_state(exec);
   nir_exec_run(exec, state, active_mask, non_helper_mask);
   nir_exec_destroy(exec);
}

void
nir_exec_test::run_until_barrier_then_resume(nir_exec_status *first,
                                             nir_exec_status *second)
{
   nir_exec *exec = nir_exec_create(b->shader, &callbacks, &exec_option, this);
   nir_exec_state *state = nir_exec_create_state(exec);
   *first = nir_exec_run(exec, state, NIR_EXEC_LANE_FULL, NIR_EXEC_LANE_FULL);
   *second = nir_exec_resume(exec, state);
   nir_exec_destroy(exec);
}

} /* namespace */

TEST_F(nir_exec_test, uniform_inputs)
{
   nir_def *one = uniform_input(nir_const_value{ .f32 = 1 }, 32);
   nir_def *two = uniform_input(nir_const_value{ .f32 = 2 }, 32);
   nir_def *three = uniform_input(nir_const_value{ .f32 = 3 }, 32);
   assert_eq(nir_fadd(b, one, two), three);
   run();
}

TEST_F(nir_exec_test, divergent_inputs)
{
   nir_const_value vec0[NIR_EXEC_WAVESIZE]{ { .f32 = 1 }, { .f32 = 1 }, { .f32 = 1 }, { .f32 = 1 } };
   nir_const_value vec1[NIR_EXEC_WAVESIZE]{ { .f32 = 2 }, { .f32 = 2 }, { .f32 = 2 }, { .f32 = 2 } };
   nir_const_value vec2[NIR_EXEC_WAVESIZE]{ { .f32 = 3 }, { .f32 = 3 }, { .f32 = 3 }, { .f32 = 3 } };
   nir_const_value vec3[NIR_EXEC_WAVESIZE]{ { .f32 = 4 }, { .f32 = 4 }, { .f32 = 4 }, { .f32 = 4 } };
   nir_const_value r0[NIR_EXEC_WAVESIZE]{ { .f32 = 2 }, { .f32 = 2 }, { .f32 = 2 }, { .f32 = 2 } };
   nir_const_value r1[NIR_EXEC_WAVESIZE]{ { .f32 = 4 }, { .f32 = 4 }, { .f32 = 4 }, { .f32 = 4 } };
   nir_const_value r2[NIR_EXEC_WAVESIZE]{ { .f32 = 6 }, { .f32 = 6 }, { .f32 = 6 }, { .f32 = 6 } };
   nir_const_value r3[NIR_EXEC_WAVESIZE]{ { .f32 = 8 }, { .f32 = 8 }, { .f32 = 8 }, { .f32 = 8 } };

   nir_const_value *vec[NIR_EXEC_WAVESIZE]{
      /*        src0    src1    result*/
      vec0, //  wave0   lane0:  1234 1234 2468
      vec1, //  wave1   lane1:  1234 1234 2468
      vec2, //  wave2   lane2:  1234 1234 2468
      vec3, //  wave3   lane3:  1234 1234 2468
   };
   nir_const_value *result[NIR_EXEC_WAVESIZE]{ r0, r1, r2, r3 };

   nir_def *v1 = divergent_input(vec, 32, 3);
   nir_def *v2 = divergent_input(vec, 32, 3);
   assert_eq(nir_fadd(b, v1, v2), divergent_input(result, 32, 3));
   run();
}

TEST_F(nir_exec_test, if_else_partitions_parent_mask)
{
   /* Then and else masks must split the current parent mask per lane. */
   nir_variable *res = new_scalar_var("res");
   nir_store_var(b, res, f32_uniform(0.0f), 0x1);

   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   nir_store_var(b, res, f32_uniform(1.0f), 0x1);
   nir_if *else_ = nir_push_else(b, if_);
   nir_store_var(b, res, f32_uniform(2.0f), 0x1);
   nir_pop_if(b, else_);

   assert_eq(nir_load_var(b, res), f32_per_lane(1.0f, 2.0f, 1.0f, 2.0f));
   run();
}

TEST_F(nir_exec_test, if_without_else_preserves_untaken_lanes)
{
   /* With no else block, lanes outside the then mask must keep old storage. */
   nir_variable *res = new_scalar_var("res");
   nir_store_var(b, res, f32_uniform(9.0f), 0x1);

   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   nir_store_var(b, res, f32_uniform(7.0f), 0x1);
   nir_pop_if(b, if_);

   assert_eq(nir_load_var(b, res), f32_per_lane(7.0f, 9.0f, 7.0f, 9.0f));
   run();
}

TEST_F(nir_exec_test, nested_if_restores_parent_mask)
{
   /* Leaving an inner if must restore the outer condition mask exactly. */
   nir_variable *res = new_scalar_var("res");
   nir_store_var(b, res, f32_uniform(0.0f), 0x1);

   nir_if *outer = nir_push_if(b, cond_per_lane(true, true, false, false));
   nir_if *inner = nir_push_if(b, cond_per_lane(true, false, true, false));
   nir_store_var(b, res, f32_uniform(1.0f), 0x1);
   nir_if *inner_else = nir_push_else(b, inner);
   nir_store_var(b, res, f32_uniform(2.0f), 0x1);
   nir_pop_if(b, inner_else);
   nir_if *outer_else = nir_push_else(b, outer);
   nir_store_var(b, res, f32_uniform(3.0f), 0x1);
   nir_pop_if(b, outer_else);

   assert_eq(nir_load_var(b, res), f32_per_lane(1.0f, 2.0f, 3.0f, 3.0f));
   run();
}

TEST_F(nir_exec_test, loop_break_is_lane_local)
{
   /* break clears loop_mask only for currently executing lanes. */
   nir_variable *counter = new_u32_var("counter");
   nir_store_var(b, counter, u32_uniform(0), 0x1);
   nir_def *limit = u32_per_lane(1, 2, 3, 4);

   nir_push_loop(b);
   nir_def *next = nir_iadd_imm(b, nir_load_var(b, counter), 1);
   nir_store_var(b, counter, next, 0x1);
   nir_push_if(b, nir_ieq(b, next, limit));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_pop_loop(b, NULL);

   assert_eq(nir_load_var(b, counter), u32_per_lane(1, 2, 3, 4));
   run();
}

TEST_F(nir_exec_test, loop_continue_rejoins_at_back_edge)
{
   /* continue clears cont_mask for this iteration, then restores it at back edge. */
   nir_variable *counter = new_u32_var("counter");
   nir_variable *sum = new_u32_var("sum");
   nir_store_var(b, counter, u32_uniform(0), 0x1);
   nir_store_var(b, sum, u32_uniform(0), 0x1);

   nir_loop *loop = nir_push_loop(b);
   nir_loop_add_continue_construct(loop);
   nir_def *next = nir_iadd_imm(b, nir_load_var(b, counter), 1);
   nir_store_var(b, counter, next, 0x1);
   nir_push_if(b, nir_i2b(b, nir_iand_imm(b, next, 1)));
   nir_jump(b, nir_jump_continue);
   nir_pop_if(b, NULL);
   nir_push_if(b, nir_ieq_imm(b, next, 4));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_store_var(b, sum, nir_iadd(b, nir_load_var(b, sum), next), 0x1);
   nir_pop_loop(b, NULL);

   assert_eq(nir_load_var(b, sum), u32_uniform(2));
   run();
}

TEST_F(nir_exec_test, nested_loop_restores_outer_loop_mask)
{
   /* Exiting an inner loop must restore the outer loop and continue masks. */
   nir_variable *outer = new_u32_var("outer");
   nir_variable *inner_total = new_u32_var("inner_total");
   nir_store_var(b, outer, u32_uniform(0), 0x1);
   nir_store_var(b, inner_total, u32_uniform(0), 0x1);

   nir_push_loop(b);
   nir_def *outer_next = nir_iadd_imm(b, nir_load_var(b, outer), 1);
   nir_store_var(b, outer, outer_next, 0x1);

   nir_variable *inner = new_u32_var("inner");
   nir_store_var(b, inner, u32_uniform(0), 0x1);
   nir_push_loop(b);
   nir_def *inner_next = nir_iadd_imm(b, nir_load_var(b, inner), 1);
   nir_store_var(b, inner, inner_next, 0x1);
   nir_store_var(b, inner_total,
                 nir_iadd_imm(b, nir_load_var(b, inner_total), 1), 0x1);
   nir_push_if(b, nir_ieq_imm(b, inner_next, 2));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_pop_loop(b, NULL);

   nir_push_if(b, nir_ieq_imm(b, outer_next, 3));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_pop_loop(b, NULL);

   assert_eq(nir_load_var(b, outer), u32_uniform(3));
   assert_eq(nir_load_var(b, inner_total), u32_uniform(6));
   run();
}

TEST_F(nir_exec_test, alu_fills_inactive_lanes_for_derivatives)
{
   /* ALU must write inactive lanes too, because derivatives read helper lanes. */
   nir_variable *res = new_scalar_var("res");
   nir_store_var(b, res, f32_uniform(99.0f), 0x1);

   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   nir_def *src = f32_per_lane(1.0f, 2.0f, 4.0f, 8.0f);
   nir_store_var(b, res, nir_ddx_fine(b, nir_fmul_imm(b, src, 2.0f)), 0x1);
   nir_pop_if(b, if_);

   assert_eq(nir_load_var(b, res), f32_per_lane(2.0f, 99.0f, 8.0f, 99.0f));
   run();
}

TEST_F(nir_exec_test, active_mask_limits_side_effects)
{
   /* Entry active_mask is the root mask for side effects. */
   store_u32_output(0, u32_uniform(1));

   run(0x5);
   expect_u32_output(0, 1, 0, 1, 0);
}

TEST_F(nir_exec_test, if_exit_restores_mask_for_following_store)
{
   /* After an if, later side effects must see the parent mask again. */
   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   store_u32_output(0, u32_uniform(1));
   nir_if *else_ = nir_push_else(b, if_);
   store_u32_output(0, u32_uniform(2));
   nir_pop_if(b, else_);

   store_u32_output(1, u32_uniform(3));

   run();
   expect_u32_output(0, 1, 2, 1, 2);
   expect_u32_output(1, 3, 3, 3, 3);
}

TEST_F(nir_exec_test, loop_enter_uses_parent_mask)
{
   /* A loop entered under an if may execute only lanes in that parent mask. */
   nir_variable *counter = new_u32_var("counter");
   nir_store_var(b, counter, u32_uniform(0), 0x1);

   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   nir_push_loop(b);
   nir_def *next = nir_iadd_imm(b, nir_load_var(b, counter), 1);
   nir_store_var(b, counter, next, 0x1);
   nir_push_if(b, nir_ieq_imm(b, next, 2));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_pop_loop(b, NULL);
   store_u32_output(0, nir_load_var(b, counter));
   nir_if *else_ = nir_push_else(b, if_);
   store_u32_output(0, u32_uniform(9));
   nir_pop_if(b, else_);

   run();
   expect_u32_output(0, 2, 9, 2, 9);
}

TEST_F(nir_exec_test, loop_continue_is_lane_local)
{
   /* continue masks only current lanes; skipped lanes rejoin next iteration. */
   nir_variable *counter = new_u32_var("counter");
   nir_variable *sum = new_u32_var("sum");
   nir_store_var(b, counter, u32_uniform(0), 0x1);
   nir_store_var(b, sum, u32_uniform(0), 0x1);

   nir_def *skip_first = cond_per_lane(true, false, true, false);
   nir_loop *loop = nir_push_loop(b);
   nir_loop_add_continue_construct(loop);
   nir_def *next = nir_iadd_imm(b, nir_load_var(b, counter), 1);
   nir_store_var(b, counter, next, 0x1);
   nir_push_if(b, nir_iand(b, skip_first, nir_ieq_imm(b, next, 1)));
   nir_jump(b, nir_jump_continue);
   nir_pop_if(b, NULL);
   nir_store_var(b, sum, nir_iadd_imm(b, nir_load_var(b, sum), 1), 0x1);
   nir_push_if(b, nir_ieq_imm(b, next, 2));
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_pop_loop(b, NULL);

   store_u32_output(0, nir_load_var(b, sum));

   run();
   expect_u32_output(0, 1, 2, 1, 2);
}

TEST_F(nir_exec_test, return_kills_only_current_lanes)
{
   /* return must kill current lanes without stopping still-live lanes. */
   nir_if *if_ = nir_push_if(b, cond_per_lane(true, false, true, false));
   store_u32_output(0, u32_uniform(1));
   nir_jump(b, nir_jump_return);
   nir_pop_if(b, if_);

   store_u32_output(0, u32_uniform(2));

   run();
   expect_u32_output(0, 1, 2, 1, 2);
}

TEST_F(nir_exec_test, undef_is_concretized_to_zero)
{
   /* SSA undef executes as zero so later ALU has deterministic storage. */
   assert_eq(nir_undef(b, 1, 32), u32_uniform(0));
   run();
}

TEST_F(nir_exec_test, quad_derivatives_use_expected_neighbors)
{
   /* ddx/ddy map lanes as TL, TR, BL, BR within the 2x2 quad. */
   nir_def *src = f32_per_lane(1.0f, 3.0f, 10.0f, 14.0f);

   assert_eq(nir_ddx_fine(b, src), f32_per_lane(2.0f, 2.0f, 4.0f, 4.0f));
   assert_eq(nir_ddy_fine(b, src), f32_per_lane(9.0f, 11.0f, 9.0f, 11.0f));
   assert_eq(nir_ddx(b, src), f32_uniform(4.0f));
   assert_eq(nir_ddy(b, src), f32_uniform(9.0f));
   run();
}

TEST_F(nir_exec_test, terminate_if_kills_only_matching_lanes)
{
   /* terminate_if removes matching lanes from all later side effects. */
   store_u32_output(0, u32_uniform(1));
   nir_terminate_if(b, cond_per_lane(true, false, true, false));
   store_u32_output(0, u32_uniform(2));

   run();
   expect_u32_output(0, 1, 2, 1, 2);
}

TEST_F(nir_exec_test, demote_if_marks_helpers_without_killing_lanes)
{
   /* demote_if updates helper state but leaves exec_mask active. */
   nir_demote_if(b, cond_per_lane(true, false, true, false));
   assert_eq(nir_b2i32(b, nir_load_helper_invocation(b, 1)),
             u32_per_lane(1, 0, 1, 0));
   store_u32_output(0, u32_uniform(7));

   run();
   expect_u32_output(0, 7, 7, 7, 7);
}

TEST_F(nir_exec_test, barrier_stops_and_resume_continues_after_it)
{
   /* A barrier returns BARRIER once; resume continues at the next instruction. */
   store_u32_output(0, u32_uniform(1));
   nir_barrier(b, SCOPE_WORKGROUP, SCOPE_NONE,
               (nir_memory_semantics)0, (nir_variable_mode)0);
   store_u32_output(1, u32_uniform(2));

   nir_exec_status first, second;
   run_until_barrier_then_resume(&first, &second);

   EXPECT_EQ(first, NIR_EXEC_STATUS_BARRIER);
   EXPECT_EQ(second, NIR_EXEC_STATUS_HALT);
   expect_u32_output(0, 1, 1, 1, 1);
   expect_u32_output(1, 2, 2, 2, 2);
}
