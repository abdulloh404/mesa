/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _NIR_EXEC_H
#define _NIR_EXEC_H

#include "nir.h"

#ifdef __cplusplus
extern "C" {
#endif

/* For nir_exec, we run 4 instances of the shader at a time, so we can do
 * ddx/ddy and texture LOD selection correctly.  It also reduces some of the
 * overhead of control flow for switching on alu operations.
 */
#define NIR_EXEC_WAVESIZE 4

typedef struct nir_exec_callbacks {
   void (*unit_test_uniform_input)(nir_intrinsic_instr *instr, void *def, void *private_data);
} nir_exec_callbacks;

typedef struct nir_exec_state {
   /* Storage for SSA values and registers. */
   uint32_t *storage;

   /* Mapping from ssa index to offset in @storage */
   uint32_t *ssa;

   nir_exec_callbacks *callbacks;

   nir_shader *s;
   nir_function_impl *impl;
   void *uniforms;
   void *inputs;

   void *private_data;
} nir_exec_state;

nir_exec_state *nir_exec_create(nir_shader *s, nir_exec_callbacks *callbacks,
                                void *private_data);
void nir_exec_shader(struct nir_exec_state *exec);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* NIR_EXEC_H */
