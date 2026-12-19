/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

/* Runs the NIR opcode hardware tests (src/compiler/nir/optest) through ir3
 * and the computerator backend's dispatch.
 */

#include "ir3/ir3_compiler.h"
#include "ir3/ir3_nir.h"
#include "util/u_math.h"

#include "ir3_optest.h"

#include "ir3_asm.h"
#include "main.h"

struct computerator_optest {
   struct nir_optest_backend base;
   struct backend *backend;
   struct ir3_compiler *compiler;
   struct fd_device *dev;
   struct fd_pipe *pipe;
};

static const struct computerator_optest *
to_optest(const struct nir_optest_backend *b)
{
   return (const struct computerator_optest *)b;
}

static void *
optest_compile(const struct nir_optest_backend *b,
               const struct nir_optest_test *test)
{
   const struct computerator_optest *o = to_optest(b);

   nir_shader *nir =
      nir_optest_build_shader(test, ir3_get_compiler_options(o->compiler));
   struct ir3_kernel *kernel = ir3_nir_kernel_create(o->compiler, nir);
   kernel->backend = o->backend;

   struct kernel *k = &kernel->base;
   k->num_bufs = 2;
   k->buf_types[0] = KERNEL_BUF_UAV;
   k->buf_types[1] = KERNEL_BUF_UAV;
   k->buf_sizes[0] = test->num_vectors * test->in_stride / 4;
   k->buf_sizes[1] = test->num_vectors * test->out_stride / 4;

   return kernel;
}

static bool
optest_run(const struct nir_optest_backend *b, void *compiled,
           const struct nir_optest_test *test, uint64_t *out)
{
   const struct computerator_optest *o = to_optest(b);
   struct ir3_kernel *kernel = (struct ir3_kernel *)compiled;
   struct kernel *k = &kernel->base;

   ir3_nir_kernel_upload(kernel);

   for (unsigned i = 0; i < k->num_bufs; i++)
      k->bufs[i] = fd_bo_new(o->dev, k->buf_sizes[i] * 4, 0, "buf[%u]", i);

   fd_bo_cpu_prep(k->bufs[0], o->pipe, FD_BO_PREP_WRITE);
   memcpy(fd_bo_map(k->bufs[0]), test->in, k->buf_sizes[0] * 4);

   /* Fill the output with a pattern, so unwritten results don't pass by
    * accident.
    */
   fd_bo_cpu_prep(k->bufs[1], o->pipe, FD_BO_PREP_WRITE);
   memset(fd_bo_map(k->bufs[1]), 0xa5, k->buf_sizes[1] * 4);

   uint32_t grid[3] = {test->num_workgroups, 1, 1};
   struct fd_submit *submit = fd_submit_new(o->pipe);
   o->backend->emit_grid(k, grid, submit);
   struct fd_fence *fence = fd_submit_flush(submit, -1, false);
   fd_fence_flush(fence);
   fd_fence_del(fence);
   fd_submit_del(submit);

   bool ok = fd_bo_cpu_prep(k->bufs[1], o->pipe, FD_BO_PREP_READ) == 0;
   if (ok)
      memcpy(out, fd_bo_map(k->bufs[1]), k->buf_sizes[1] * 4);

   for (unsigned i = 0; i < k->num_bufs; i++) {
      fd_bo_del(k->bufs[i]);
      k->bufs[i] = NULL;
   }

   return ok;
}

static void
optest_destroy(const struct nir_optest_backend *b, void *compiled)
{
   ir3_kernel_destroy((struct ir3_kernel *)compiled);
}

int
nir_optest_main(struct backend *backend, struct fd_device *dev,
                struct fd_pipe *pipe)
{
   if (!backend->get_compiler)
      errx(1, "--nir-optest is not supported on this GPU generation");

   struct ir3_compiler *compiler = backend->get_compiler(backend);
   struct computerator_optest o = {
      .base =
         {
            .name = "ir3",
            .vendors = ir3_optest_vendors,
            .bool32 = false,
            .compile = optest_compile,
            .run = optest_run,
            .destroy = optest_destroy,
         },
      .backend = backend,
      .compiler = compiler,
      .dev = dev,
      .pipe = pipe,
   };

   struct nir_optest_options options = {
      .fork_compile = true,
      /* Only worth it where ir3 uses the scalar ALU for uniform values. */
      .uniform = compiler->info->props.has_scalar_alu,
      .max_vectors = 4096,
      .max_wide_vectors = 256,
      .max_failures_printed = 8,
   };

   util_dynarray_init(&o.base.unsupported, NULL);
   ir3_optest_unsupported(compiler, &o.base.unsupported);

   int ret = nir_optest_gtest_run(&o.base, &options);
   util_dynarray_fini(&o.base.unsupported);
   return ret;
}
