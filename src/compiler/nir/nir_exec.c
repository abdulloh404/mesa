
/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 * Authors:
 *    2016: Emma Anholt <emma@anholt.net>
 *    2026: yserrr <yserrr@naver.com>
 */

/** @file nir_exec.c
 *
 * NIR interpreter for softpipe and reference.
 * Walks NIR control flow using a per-lane mask
 * cursor and dispatches ALU/intrinsic/tex via callbacks.
 */
#include "nir_exec.h"
#include "util/macros.h"
#include "nir.h"
#include "nir_constant_expressions.h"
#include "nir_intrinsics.h"

/* Entry */
nir_exec_status
nir_exec_run(nir_exec *exec,
             nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask)
{
   return NIR_EXEC_STATUS_HALT;
}

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                nir_exec_option *option,
                void *private_data)
{
   nir_exec *exec = ralloc(NULL, nir_exec);

   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;
   exec->option = option;

   return exec;
}

void
nir_exec_destroy(nir_exec *exec)
{
   ralloc_free(exec);
}

nir_exec_state *
nir_exec_create_state(nir_exec *exec)
{
   nir_exec_state *state = rzalloc(exec, nir_exec_state);
   return state;
}

void
nir_exec_destroy_state(nir_exec_state *state)
{
   ralloc_free(state);
}
