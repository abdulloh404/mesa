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

#include <vector>
#include <initializer_list>

#include "nir_exec.h"
#include "nir_test.h"

namespace {

class nir_exec_test : public nir_test {
 public:
   nir_exec_test();
   ~nir_exec_test() override;

   void run(unsigned expected_checks = NIR_EXEC_WAVESIZE);

   unsigned checks = 0;
   std::vector<nir_const_value> uniform_inputs;
   std::vector<nir_exec_vector> divergent_inputs;
   nir_exec_callbacks resources = {};
   nir_exec_buffer_info buffer = {};
   nir_exec_mask_t active_mask = NIR_EXEC_LANE_FULL;
   nir_exec_mask_t non_helper_mask = NIR_EXEC_LANE_FULL;
   nir_exec_options exec_options = {};
   uint64_t texels[NIR_EXEC_WAVESIZE] = {};
  

   nir_def *uniform_input(nir_const_value val, uint32_t bit_size);
   nir_def *divergent_input(std::initializer_list<uint64_t> lanes, unsigned bit_size = 32);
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
   const int base = uniform_inputs.size();
   uniform_inputs.push_back(val);
   return nir_unit_test_uniform_input(b, 1, bit_size, base);
}

nir_def *
nir_exec_test::divergent_input(std::initializer_list<uint64_t> lanes, unsigned bit_size)
{
   const int base = divergent_inputs.size();

   nir_exec_vector value = {
      .ncomp = 1,
      .bit_size = bit_size,
   };
   unsigned w = 0;
   for (uint64_t lane : lanes)
      value.value[0][w++] = nir_const_value_for_raw_uint(lane, bit_size);
   divergent_inputs.push_back(value);
   return nir_unit_test_divergent_input(b, 1, bit_size, base);
}

static void
exec_divergent_input(void *data, unsigned base, nir_exec_vector *result)
{
   nir_exec_test *test = (nir_exec_test *)data;
   *result = test->divergent_inputs[base];
}

static void
exec_uniform_input(void *data, unsigned base, nir_exec_vector *result)
{
   nir_exec_test *test = (nir_exec_test *)data;
   const nir_const_value value = test->uniform_inputs[base];
   for (unsigned c = 0; c < result->ncomp; c++) {
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
         result->value[c][w] = value;
   }
}

static void
exec_assert_eq(void *data, const nir_exec_vector *actual,
               const nir_exec_vector *expected, nir_exec_mask_t mask)
{
   nir_exec_test *test = (nir_exec_test *)data;
   ASSERT_EQ(actual->ncomp, expected->ncomp);
   ASSERT_EQ(actual->bit_size, expected->bit_size);
   for (unsigned c = 0; c < actual->ncomp; c++) {
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         if (!(mask & (1u << w)))
            continue;
         test->checks++;
         if (actual->bit_size == 64)
            EXPECT_EQ(actual->value[c][w].u64, expected->value[c][w].u64);
         else
            EXPECT_EQ(actual->value[c][w].u32, expected->value[c][w].u32);
      }
   }
}

void
nir_exec_test::run(unsigned expected_checks)
{
   nir_exec_callbacks callbacks = resources;
   callbacks.unit_test_uniform_input = exec_uniform_input;
   callbacks.unit_test_divergent_input = exec_divergent_input;
   callbacks.unit_test_assert_eq = exec_assert_eq;

   nir_exec *exec = nir_exec_create(b->shader, &callbacks, this, &exec_options);
   if (buffer.ptr) {
      exec->num_storage_buffers = 1;
      exec->storage_buffer_infos = &buffer;
   }

   nir_exec_state *state = nir_exec_create_state(exec);
   EXPECT_EQ(nir_exec_run(state, active_mask, non_helper_mask), NIR_EXEC_STATUS_HALT);
   EXPECT_EQ(checks, expected_checks);

   nir_exec_destroy_state(state);
   nir_exec_destroy(exec);
}

} // namespace

TEST_F(nir_exec_test, add_uniform_inputs)
{
   nir_def *one = uniform_input(nir_const_value{ .u32 = 1 }, 32);
   nir_def *two = uniform_input(nir_const_value{ .u32 = 2 }, 32);
   nir_def *three = uniform_input(nir_const_value{ .u32 = 3 }, 32);
   nir_unit_test_assert_eq(b, nir_iadd(b, one, two), three);

   run();
}
