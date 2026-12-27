#include "nir_test.h"

class nir_opt_copy_prop_test : public nir_test {
protected:
   nir_opt_copy_prop_test() : nir_test("nir_opt_copy_prop_test") {}
};

TEST_F(nir_opt_copy_prop_test, constant_extract)
{
   nir_def *vec = nir_unit_test_uniform_input(b, 4, 32);
   unsigned swizzle[] = { 3, 2 };
   nir_def *indices = nir_imm_ivec2(b, 0, 1);
   nir_def *value = nir_extract_vec2(b, nir_swizzle(b, vec, swizzle, 2), indices);
   nir_def_as_alu(value)->src[1].swizzle[0] = 1;

   nir_intrinsic_instr *output = nir_unit_test_output(b, value);
   nir_alu_instr *add = nir_def_as_alu(nir_iadd_imm(b, value, 1));
   nir_unit_test_output(b, &add->def);

   ASSERT_TRUE(nir_opt_copy_prop(b->shader));

   nir_alu_instr *mov = nir_src_as_alu(output->src[0]);
   ASSERT_EQ(mov->op, nir_op_mov);
   EXPECT_EQ(mov->src[0].src.ssa, vec);
   EXPECT_EQ(mov->src[0].swizzle[0], 2);

   EXPECT_EQ(add->src[0].src.ssa, vec);
   EXPECT_EQ(add->src[0].swizzle[0], 2);
   EXPECT_TRUE(nir_def_is_unused(indices));
   nir_validate_shader(b->shader, "constant extraction copies");
}

TEST_F(nir_opt_copy_prop_test, constant_extract_from_vec)
{
   nir_def *x = nir_unit_test_uniform_input(b, 1, 32);
   nir_def *y = nir_unit_test_uniform_input(b, 1, 32);
   nir_def *index = nir_imm_int(b, 1);
   nir_intrinsic_instr *output = nir_unit_test_output(b, nir_extract_vec2(b, nir_vec2(b, x, y), index));

   ASSERT_TRUE(nir_opt_copy_prop(b->shader));

   EXPECT_EQ(output->src[0].ssa, y);
   EXPECT_TRUE(nir_def_is_unused(index));
   nir_validate_shader(b->shader, "constant extraction from vec2");
}

TEST_F(nir_opt_copy_prop_test, constant_extract_out_of_bounds)
{
   nir_def *vec = nir_unit_test_uniform_input(b, 3, 32);
   nir_intrinsic_instr *output = nir_unit_test_output(b, nir_extract_vec3(b, vec, nir_imm_int(b, 3)));

   ASSERT_TRUE(nir_opt_copy_prop(b->shader));

   nir_alu_instr *mov = nir_src_as_alu(output->src[0]);
   ASSERT_NE(mov, nullptr);
   ASSERT_EQ(mov->op, nir_op_mov);
   EXPECT_EQ(mov->src[0].src.ssa, vec);
   EXPECT_EQ(mov->src[0].swizzle[0], 2);
   nir_validate_shader(b->shader, "out-of-bounds constant extraction");
}

TEST_F(nir_opt_copy_prop_test, preserve_dynamic_extract)
{
   nir_def *vec = nir_unit_test_uniform_input(b, 3, 32);
   nir_def *dynamic = nir_extract_vec3(b, vec, nir_load_subgroup_invocation(b));
   nir_unit_test_output(b, dynamic);

   EXPECT_FALSE(nir_opt_copy_prop(b->shader));

   EXPECT_EQ(nir_def_as_alu(dynamic)->op, nir_op_extract_vec3);
   nir_validate_shader(b->shader, "dynamic extraction index");
}
