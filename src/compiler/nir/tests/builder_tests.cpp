/*
 * Copyright © 2018 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include <cfloat>
#include <cmath>

#include "nir_builtin_builder.h"
#include "nir_test.h"

namespace {

class nir_builder_test : public nir_test {
private:
   const glsl_type *type_for_def(nir_def *def)
   {
      switch (def->bit_size) {
      case 8:  return glsl_u8vec_type(def->num_components);
      case 16: return glsl_u16vec_type(def->num_components);
      case 32: return glsl_uvec_type(def->num_components);
      case 64: return glsl_u64vec_type(def->num_components);
      default: UNREACHABLE("Invalid bit size");
      }
   }

protected:
   nir_builder_test()
      : nir_test::nir_test("nir_builder_test")
   {
   }

   void store_test_val(nir_def *val)
   {
      nir_variable *var = nir_variable_create(b->shader, nir_var_mem_ssbo,
                                              type_for_def(val), NULL);
      nir_intrinsic_instr *store =
         nir_intrinsic_instr_create(b->shader, nir_intrinsic_store_deref);
      store->num_components = val->num_components;
      store->src[0] = nir_src_for_ssa(&nir_build_deref_var(b, var)->def);
      store->src[1] = nir_src_for_ssa(val);
      nir_intrinsic_set_write_mask(store, ((1 << val->num_components) - 1));
      nir_builder_instr_insert(b, &store->instr);

      stores.push_back(store);
   }

   nir_def *test_val(unsigned idx)
   {
      return stores[idx]->src[1].ssa;
   }

   std::vector<nir_intrinsic_instr *> stores;
};

/* Allow grouping the tests while still sharing the helpers. */
class nir_extract_bits_test : public nir_builder_test {};

struct nextafter_case {
   uint64_t x, y, result;
};

class nir_nextafter_test : public nir_builder_test {
protected:
   /* Folds nir_nextafter(..) of the bit_size constants of each case and
    * compares the bits of the result.
    */
   void check(unsigned bit_size, const nextafter_case *cases, unsigned count)
   {
      for (unsigned i = 0; i < count; i++) {
         nir_def *x = nir_imm_intN_t(b, cases[i].x, bit_size);
         nir_def *y = nir_imm_intN_t(b, cases[i].y, bit_size);
         store_test_val(nir_nextafter(b, x, y));
      }

      NIR_PASS(_, b->shader, nir_opt_constant_folding);

      for (unsigned i = 0; i < count; i++) {
         EXPECT_EQ(nir_src_as_uint(nir_src_for_ssa(test_val(i))),
                   cases[i].result)
            << std::hex << cases[i].x << ", " << cases[i].y;
      }
   }
};

} // namespace

// TODO: Re-enable this once we get vec8 support in NIR
TEST_F(nir_extract_bits_test, DISABLED_unaligned8)
{
   nir_def *srcs[] = {
      nir_imm_int(b, 0x03020100),
      nir_imm_ivec2(b, 0x07060504, 0x0b0a0908),
   };

   store_test_val(nir_extract_bits(b, srcs, 2, 24, 1, 64));

   NIR_PASS(_, b->shader, nir_opt_constant_folding);

   nir_src val = nir_src_for_ssa(test_val(0));

   ASSERT_EQ(nir_src_as_uint(val), 0x0a09080706050403);
}

TEST_F(nir_extract_bits_test, unaligned16_disabled)
{
   nir_def *srcs[] = {
      nir_imm_int(b, 0x03020100),
      nir_imm_ivec2(b, 0x07060504, 0x0b0a0908),
   };

   store_test_val(nir_extract_bits(b, srcs, 2, 16, 1, 64));

   NIR_PASS(_, b->shader, nir_opt_constant_folding);

   nir_src val = nir_src_for_ssa(test_val(0));

   ASSERT_EQ(nir_src_as_uint(val), 0x0908070605040302);
}

TEST_F(nir_extract_bits_test, mixed_bit_sizes)
{
   nir_def *srcs[] = {
      nir_imm_int(b, 0x03020100),
      nir_imm_intN_t(b, 0x04, 8),
      nir_imm_intN_t(b, 0x08070605, 32),
      nir_vec2(b, nir_imm_intN_t(b, 0x0a09, 16),
                  nir_imm_intN_t(b, 0x0c0b, 16)),
   };

   store_test_val(nir_extract_bits(b, srcs, 4, 24, 2, 32));

   NIR_PASS(_, b->shader, nir_opt_constant_folding);

   nir_src val = nir_src_for_ssa(test_val(0));

   ASSERT_EQ(nir_src_comp_as_uint(val, 0), 0x06050403);
   ASSERT_EQ(nir_src_comp_as_uint(val, 1), 0x0a090807);
}

/* Steps go through denorms and signed zeros. x == y returns y, so the sign
 * of a zero comes from y. A NaN source is the result.
 */
TEST_F(nir_nextafter_test, fp32)
{
   const nextafter_case cases[] = {
      { fui(0.0f), fui(1.0f), 0x00000001 },
      { fui(0.0f), fui(-1.0f), 0x80000001 },
      { fui(-0.0f), fui(1.0f), 0x00000001 },
      { fui(-0.0f), fui(0.0f), 0x00000000 },
      { fui(0.0f), fui(-0.0f), 0x80000000 },
      { 0x00000001, fui(0.0f), 0x00000000 },
      { 0x80000001, fui(0.0f), 0x80000000 },
      { 0x80000001, fui(1.0f), 0x80000000 },
      { 0x007fffff, fui(1.0f), 0x00800000 },
      { fui(1.0f), fui(2.0f), 0x3f800001 },
      { fui(1.0f), fui(0.0f), 0x3f7fffff },
      { fui(-1.0f), fui(0.0f), 0xbf7fffff },
      { fui(-1.0f), fui(-2.0f), 0xbf800001 },
      { fui(1.0f), fui(-1.0f), 0x3f7fffff },
      { fui(FLT_MAX), fui(INFINITY), 0x7f800000 },
      { fui(INFINITY), fui(0.0f), 0x7f7fffff },
      { fui(-INFINITY), fui(INFINITY), 0xff7fffff },
      { fui(5.0f), fui(5.0f), 0x40a00000 },
      { fui(NAN), fui(1.0f), fui(NAN) },
      { fui(1.0f), fui(NAN), fui(NAN) },
   };
   check(32, cases, ARRAY_SIZE(cases));
}

/* In flush-to-zero mode a denorm source counts as zero, and the smallest
 * normal comes right after zero.
 */
TEST_F(nir_nextafter_test, fp32_ftz)
{
   b->shader->info.float_controls_execution_mode =
      FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP32;

   const nextafter_case cases[] = {
      { fui(0.0f), fui(1.0f), 0x00800000 },
      { fui(0.0f), fui(-1.0f), 0x80800000 },
      { fui(-0.0f), fui(1.0f), 0x00800000 },
      { 0x00000005, fui(1.0f), 0x00800000 },
      { 0x80000005, fui(1.0f), 0x00800000 },
      { 0x00000005, 0x00000002, 0x00000000 },
      { 0x00000005, 0x80000005, 0x80000000 },
      { fui(0.0f), 0x00000005, 0x00000000 },
      { 0x00800000, fui(1.0f), 0x00800001 },
      { fui(1.0f), fui(2.0f), 0x3f800001 },
      { fui(1.0f), 0x00000005, 0x3f7fffff },
      { fui(NAN), fui(1.0f), fui(NAN) },
   };
   check(32, cases, ARRAY_SIZE(cases));
}

TEST_F(nir_nextafter_test, fp16_ftz)
{
   b->shader->info.float_controls_execution_mode =
      FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP16;

   const nextafter_case cases[] = {
      { 0x0000, 0x3c00, 0x0400 },
      { 0x0001, 0xbc00, 0x8400 },
   };
   check(16, cases, ARRAY_SIZE(cases));
}

TEST_F(nir_nextafter_test, fp64_ftz)
{
   b->shader->info.float_controls_execution_mode =
      FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP64;

   const nextafter_case cases[] = {
      { 0x0, 0x3ff0000000000000ull, 0x0010000000000000ull },
      { 0x1, 0xbff0000000000000ull, 0x8010000000000000ull },
   };
   check(64, cases, ARRAY_SIZE(cases));
}

TEST_F(nir_nextafter_test, fp16)
{
   const nextafter_case cases[] = {
      { 0x0000, 0x3c00, 0x0001 },
      { 0x0000, 0xbc00, 0x8001 },
      { 0x8000, 0x0000, 0x0000 },
      { 0x3c00, 0x4000, 0x3c01 },
      { 0x3c00, 0x0000, 0x3bff },
      { 0x7bff, 0x7c00, 0x7c00 },
      { 0x7c00, 0x0000, 0x7bff },
   };
   check(16, cases, ARRAY_SIZE(cases));
}

TEST_F(nir_nextafter_test, fp64)
{
   const nextafter_case cases[] = {
      { 0x0, 0x3ff0000000000000ull, 0x1 },
      { 0x0, 0xbff0000000000000ull, 0x8000000000000001ull },
      { 0x0, 0x8000000000000000ull, 0x8000000000000000ull },
      { 0x3ff0000000000000ull, 0x4000000000000000ull, 0x3ff0000000000001ull },
      { 0x3ff0000000000000ull, 0x0, 0x3fefffffffffffffull },
      { 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7ff0000000000000ull },
      { 0x8000000000000001ull, 0x0, 0x8000000000000000ull },
   };
   check(64, cases, ARRAY_SIZE(cases));
}
