/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pdsc/pdsc.h"
#include "pdsc/pdsc_internal.h"
#include "pdsc/pdsc_isa_pack.h"
#include "common/pvr_iface.h"

#include "pdsc_descriptor.h"

enum pvr_descriptor_patch_id {
   PVR_DESCRIPTOR_PATCH_ID_BUFFER_0_SRC0,
   PVR_DESCRIPTOR_PATCH_ID_BUFFER_0_SRC1,
};

#define PVR_DESCRIPTOR_PATCHES_PER_BUFFER 2

#define PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC0(n) \
   (PVR_DESCRIPTOR_PATCH_ID_BUFFER_0_SRC0 +    \
    PVR_DESCRIPTOR_PATCHES_PER_BUFFER * n)

#define PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC1(n) \
   (PVR_DESCRIPTOR_PATCH_ID_BUFFER_0_SRC1 +    \
    PVR_DESCRIPTOR_PATCHES_PER_BUFFER * n)

#define PVR_DESCRIPTOR_PATCH_COUNT \
   PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC1(PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS)

pdsc_program *pdsc_descriptor_gen(void *mem_ctx, enum pdsc_feature features)
{
   pdsc_program *p = pdsc_program_create(mem_ctx, features, "descriptor");

   ALLOC_TEMP64(p, zero64);
   pdsc_zero64(p, zero64);

   for (unsigned i = 0; i < PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS; i++) {
      ALLOC_CONST64(p, addr, PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC0(i));
      pdsc_cmp(p, zero64, addr, .cop = PDSC_COP_EQ);
      pdsc_instr_t halt = pdsc_branch_push(p, PDSC_PRED_P0, true);
      {
         pdsc_halt(p);
      }
      pdsc_branch_pop(p, halt);

      pdsc_doutd(p,
                 PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC0(i),
                 PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC1(i),
                 false,
                 .mods.end = i == (PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS - 1));
   }

   return p;
}

void pdsc_patch_descriptor(pdsc_program *p,
                           struct pdsc_descriptor_arguments *args,
                           uint32_t *const_buffer)
{
   pdsc_patch patches[2 * PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS] = {};
   unsigned patch = 0;
   for (unsigned i = 0; i < PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS; i++) {
      struct pdsc_doutd_src0 src0 = {
         .sbase = args->buffer[i].addr,
      };
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC0(i),
         .value = pdsc_doutd_src0_pack(p, &src0),
      };

      struct pdsc_doutd_src1 src1 = {
         .ao = args->buffer[i].start,
         .last_issue = i == (PDSC_DESCRIPTOR_PROGRAM_MAX_BUFFERS - 1) ||
                       !args->buffer[i + 1].addr,
         .store_dest = PDSC_STORE_DEST_COMMON,
         .bsize = args->buffer[i].count,
      };

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_DESCRIPTOR_PATCH_ID_BUFFER_SRC1(i),
         .value = pdsc_doutd_src1_pack(p, &src1),
      };
   }
   pdsc_patch_program(p, patch, patches, const_buffer);
}
