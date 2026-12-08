/*
 * Copyright © 2020 Google, Inc.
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
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "ir3/ir3_assembler.h"
#include "ir3/ir3_compiler.h"
#include "ir3/ir3_nir.h"

#include "ir3_asm.h"

static void
upload_shader(struct ir3_compiler *c, struct ir3_shader_variant *v)
{
   unsigned sz = v->info.size;

   v->bo = fd_bo_new(c->dev, sz, FD_BO_NOMAP, "%s", ir3_shader_stage(v));

   fd_bo_upload(v->bo, v->bin, 0, sz);

   /* Always include shaders in kernel crash dumps. */
   fd_bo_mark_for_dump(v->bo);
}

struct ir3_kernel *
ir3_asm_assemble(struct ir3_compiler *c, FILE *in)
{
   struct ir3_kernel *kernel = (struct ir3_kernel *)calloc(1, sizeof(*kernel));
   struct ir3_shader *shader = ir3_parse_asm(c, &kernel->info, in);
   if (!shader)
      errx(-1, "assembler failed");
   struct ir3_shader_variant *v = shader->variants;

   kernel->v = v;
   kernel->bin = v->bin;

   kernel->base.local_size[0] = v->local_size[0];
   kernel->base.local_size[1] = v->local_size[1];
   kernel->base.local_size[2] = v->local_size[2];
   kernel->base.num_bufs = kernel->info.num_bufs;
   memcpy(kernel->base.buf_types, kernel->info.buf_types,
          sizeof(kernel->base.buf_sizes));
   memcpy(kernel->base.buf_sizes, kernel->info.buf_sizes,
          sizeof(kernel->base.buf_sizes));
   memcpy(kernel->base.buf_addr_regs, kernel->info.buf_addr_regs,
          sizeof(kernel->base.buf_addr_regs));
   memcpy(kernel->base.buf_init_data, kernel->info.buf_init_data,
          sizeof(kernel->base.buf_init_data));

   upload_shader(c, v);

   return kernel;
}

struct ir3_kernel *
ir3_nir_kernel_create(struct ir3_compiler *c, nir_shader *nir)
{
   struct ir3_kernel *kernel = (struct ir3_kernel *)calloc(1, sizeof(*kernel));

   struct ir3_shader_options options = {
      .api_wavesize = IR3_SINGLE_OR_DOUBLE,
      .real_wavesize = IR3_SINGLE_OR_DOUBLE,
   };
   ir3_finalize_nir(c, &options.nir_options, nir);
   kernel->shader = ir3_shader_from_nir(c, nir, &options);

   struct ir3_shader_key key = {};
   struct ir3_shader_variant *v =
      ir3_shader_get_variant(kernel->shader, &key, false, false, NULL, NULL);
   if (!v)
      errx(-1, "compile failed");

   /* The backends only upload the immediates, so make sure the shader
    * doesn't expect any other consts.
    */
   const struct ir3_const_state *const_state = ir3_const_state(v);
   for (unsigned i = 0; i < IR3_CONST_ALLOC_MAX; i++) {
      if (const_state->allocs.consts[i].size_vec4 != 0)
         errx(-1, "shader uses const allocation type %u", i);
   }

   kernel->v = v;
   kernel->bin = v->bin;
   kernel->info.numwg = INVALID_REG;
   for (unsigned i = 0; i < MAX_BUFS; i++)
      kernel->base.buf_addr_regs[i] = INVALID_REG;
   for (unsigned i = 0; i < 3; i++)
      kernel->base.local_size[i] = v->local_size[i];

   return kernel;
}

void
ir3_nir_kernel_upload(struct ir3_kernel *kernel)
{
   upload_shader(kernel->shader->compiler, kernel->v);
}

void
ir3_kernel_destroy(struct ir3_kernel *kernel)
{
   if (kernel->v->bo)
      fd_bo_del(kernel->v->bo);
   kernel->v->bo = NULL;
   if (kernel->shader)
      ir3_shader_destroy(kernel->shader);
   free(kernel);
}

void
ir3_asm_disassemble(struct ir3_kernel *k, struct ir3_disasm_options *options)
{
   ir3_shader_disasm_options(k->v, (uint32_t *)k->bin, options);
}
