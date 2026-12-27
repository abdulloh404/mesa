#include "nir_test.h"

class nir_lower_bit_size_test : public nir_test {
protected:
   nir_lower_bit_size_test() : nir_test("nir_lower_bit_size_test") {}

   static unsigned lower_size(const nir_instr *instr, void *data)
   {
      if (instr->type != nir_instr_type_alu)
         return 0;

      const nir_alu_instr *alu = nir_instr_as_alu(instr);
      unsigned bits = *(const unsigned *)data;

      return nir_op_is_extract_vec(alu->op) && alu->def.bit_size < bits ? bits : 0;
   }
};

TEST_F(nir_lower_bit_size_test, extract_packed_shift)
{
   for (unsigned bits : { 8u, 16u }) {
      nir_def *source = nir_unit_test_uniform_input(b, 3, bits);
      nir_def *index = nir_load_subgroup_invocation(b);
      nir_intrinsic_instr *output = nir_unit_test_output(b, nir_extract_vec3(b, source, index));

      unsigned target = bits * 4;
      ASSERT_TRUE(nir_lower_bit_size(b->shader, lower_size, &target));
      EXPECT_FALSE(nir_lower_bit_size(b->shader, lower_size, &target));

      nir_alu_instr *convert = nir_src_as_alu(output->src[0]);
      ASSERT_EQ(convert->op, bits == 8 ? nir_op_u2u8 : nir_op_u2u16);

      nir_alu_instr *shift = nir_src_as_alu(convert->src[0].src);
      ASSERT_EQ(shift->op, nir_op_ushr);
      EXPECT_EQ(shift->def.bit_size, target);

      nir_alu_instr *scale = nir_src_as_alu(shift->src[1].src);
      ASSERT_EQ(scale->op, nir_op_ishl);
      nir_scalar shift_index = nir_scalar_resolved(scale->src[0].src.ssa, scale->src[0].swizzle[0]);
      EXPECT_TRUE(nir_scalar_equal(shift_index, nir_get_scalar(index, 0)));
      EXPECT_EQ(nir_src_as_uint(scale->src[1].src), bits == 8 ? 3u : 4u);

      nir_alu_instr *pack = nir_src_as_alu(shift->src[0].src);
      ASSERT_EQ(pack->op, bits == 8 ? nir_op_pack_32_4x8 : nir_op_pack_64_4x16);
      for (unsigned c = 0; c < 3; c++) {
         nir_scalar component = nir_scalar_resolved(pack->src[0].src.ssa, pack->src[0].swizzle[c]);
         EXPECT_TRUE(nir_scalar_equal(component, nir_get_scalar(source, c)));
      }
      nir_scalar padding = nir_scalar_resolved(pack->src[0].src.ssa, pack->src[0].swizzle[3]);
      EXPECT_TRUE(nir_def_is_undef(padding.def));
   }

   nir_validate_shader(b->shader, "packed extraction shift");
}
