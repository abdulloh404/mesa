/*
 * Copyright © 2025 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "compiler/nir/nir_builder.h"
#include "pan_ir.h"

/**
 * Move the ViewportIndex store before the position store within the same
 * block.
 */
static bool
move_viewport_store(nir_builder *b, nir_intrinsic_instr *intr,
                    void *data)
{
   struct nir_instr **pos_store = data;

   if (intr->intrinsic != nir_intrinsic_store_output)
      return false;

   nir_io_semantics io_sem = nir_intrinsic_io_semantics(intr);

   if (io_sem.location == VARYING_SLOT_VIEWPORT) {
      if (*pos_store) {
         nir_cursor cursor = nir_before_instr(*pos_store);

         nir_instr_move(cursor, &intr->instr);
      }

      return *pos_store != NULL;
   }

   if (io_sem.location == VARYING_SLOT_POS)
       *pos_store = &intr->instr;

   return false;
}

bool
pan_nir_move_viewport_store(nir_shader *shader)
{
   assert(shader->info.stage == MESA_SHADER_VERTEX);
   struct nir_instr *pos_store = NULL;

   return nir_shader_intrinsics_pass(shader, move_viewport_store,
                                     nir_metadata_control_flow,
                                     &pos_store);
}
