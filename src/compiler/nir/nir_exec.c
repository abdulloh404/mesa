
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

struct storage_mapping_state {
   nir_exec *exec;
   uint32_t next;
};

/* Entry */
nir_exec_status
nir_exec_run(nir_exec *exec,
             nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask)
{
   return NIR_EXEC_STATUS_HALT;
}

/* Storage mapping */
static bool
storage_count_cb(nir_def *def, void *data)
{
   assert(def->bit_size == 32);

   struct storage_mapping_state *state = data;
   nir_exec *exec = state->exec;
   exec->ssa[def->index] = state->next;
   state->next += NIR_EXEC_WAVESIZE * def->num_components;
   return true;
}

/* SSA defs and register declarations share a single buffer
 * indexed by def->index.
 * Layout per entry:
 *   ssa def:  [comp0_lane0..3][comp1_lane0..3]...[compN_lane0..3]
 *   reg decl: same, repeated for each array element
 * The offset of every def is computed in source order
 * (exec->ssa[def->index] = base).
 * Runtime accesses look up that
 * base and add chan*NIR_EXEC_WAVESIZE, keeping load_reg / store_reg
 * uniform with normal SSA fetch paths.
 */
static void
exec_create_storage(nir_exec *exec)
{
   nir_index_ssa_defs(exec->impl);

   exec->ssa = ralloc_array(exec, uint32_t, exec->impl->ssa_alloc);
   struct storage_mapping_state state = {
      .exec = exec,
      .next = 0,
   };

   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_intrinsic &&
             nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_decl_reg)
            continue;

         nir_foreach_def(instr, storage_count_cb, &state);
      }
   }

   nir_foreach_reg_decl(decl, exec->impl) {
      assert(nir_intrinsic_bit_size(decl) == 32 && "nir_exec only supports 32bit reg");
      unsigned ncomp = nir_intrinsic_num_components(decl);
      unsigned nelem = MAX2(nir_intrinsic_num_array_elems(decl), 1);
      exec->ssa[decl->def.index] = state.next;
      state.next += NIR_EXEC_WAVESIZE * ncomp * nelem;
   }

   exec->storage_size = state.next;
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

   exec_create_storage(exec);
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
   state->exec = exec;
   state->storage = rzalloc_array(state, uint32_t, exec->storage_size);
   return state;
}

void
nir_exec_destroy_state(nir_exec_state *state)
{
   ralloc_free(state);
}
