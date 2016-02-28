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

#include "nir_exec.h"
#include "nir_test.h"

namespace {

class nir_exec_test : public nir_test {
 public:
   nir_exec_test();
   ~nir_exec_test();

   void run();

   std::vector<nir_const_value> uniform_inputs;

   nir_def *uniform_input(nir_const_value val, uint32_t bit_size);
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
   int base = uniform_inputs.size();
   uniform_inputs.push_back(val);
   return nir_unit_test_uniform_input(b, 1, bit_size, base);
}

static void
exec_uniform_input(nir_intrinsic_instr *instr, void *src, void *data)
{
   nir_exec_test *test = (nir_exec_test *)data;

   nir_const_value u = test->uniform_inputs[nir_intrinsic_base(instr)];

   for (int c = 0; c < instr->def.num_components; c++) {
      for (int i = 0; i < NIR_EXEC_WAVESIZE; i++) {
         ((uint32_t *)src)[c * NIR_EXEC_WAVESIZE + i] = u.u32;
      }
   }
}

nir_exec_callbacks callbacks = {
   .unit_test_uniform_input = exec_uniform_input,
};

void
nir_exec_test::run()
{
   nir_exec_state *exec = nir_exec_create(b->shader, &callbacks, this);
   nir_exec_shader(exec);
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
