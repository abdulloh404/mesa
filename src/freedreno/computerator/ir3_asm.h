/*
 * Copyright © 2020 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef __IR3_ASM_H__
#define __IR3_ASM_H__

#include "main.h"

#include "ir3/ir3_parser.h"
#include "ir3/ir3_shader.h"

struct ir3_kernel {
   struct kernel base;
   struct ir3_kernel_info info;
   struct backend *backend;
   struct ir3_shader_variant *v;
   void *bin;

   /* Set for kernels compiled from NIR, which own their shader. */
   struct ir3_shader *shader;
};
define_cast(kernel, ir3_kernel);

struct ir3_kernel *ir3_asm_assemble(struct ir3_compiler *c, FILE *in);
/* Compiles a NIR compute shader (taking ownership of it) whose buffers are
 * its SSBOs.  The caller fills in the kernel's buffer info and backend.  Only
 * touches the CPU; the shader is uploaded by ir3_nir_kernel_upload().
 */
struct ir3_kernel *ir3_nir_kernel_create(struct ir3_compiler *c,
                                         nir_shader *nir);
void ir3_nir_kernel_upload(struct ir3_kernel *kernel);
void ir3_kernel_destroy(struct ir3_kernel *kernel);
void ir3_asm_disassemble(struct ir3_kernel *k,
                         struct ir3_disasm_options *options);

#endif /* __IR3_ASM_H__ */
