/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "common/pvr_iface.h"
#include "common/pvr_limits.h"

#include "pdsc/pdsc_internal.h"
#include "pdsc/pdsc_isa_pack.h"

#include "pdsc_vertex_input.h"

enum pvr_vertex_input_patch_id {
   PVR_VERTEX_INPUT_PATCH_ID_DOUTU,
   PVR_VERTEX_INPUT_PATCH_ID_INDIRECT,
   PVR_VERTEX_INPUT_PATCH_ID_BASE_INSTANCE,
   PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX,

   PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_A_DOUTW,
   PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_B_DOUTW,
   PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_A_DOUTW,
   PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_B_DOUTW,
   PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_A_DOUTW,
   PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_B_DOUTW,

   /** The robustness buffer */
   PVR_VERTEX_INPUT_PATCH_ID_ROBUSTNESS,

   /** The base address of the binding */
   PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_ADDR,

   /** The maximum index value. Used for robustness. */
   PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_MAX_INDEX,

   /**
    * Upper 16 bits: index into the robustness buffer
    * Lower 16 bits: stride
    */
   PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_FORMAT_AND_STRIDE,

   /* Input rate divisor:
    * Set to 0 for a 0 divisor.
    * Set to (1 << 31) for a non zero divisor.
    * Set to UINT32_MAX for vertex input rate.
    */
   PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_DIVISOR,
   PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_CTRL,
};

#define PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB 5

#define PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_ADDR(n) \
   (PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_ADDR +    \
    PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB * n)
#define PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_MAX_INDEX(n) \
   (PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_MAX_INDEX +    \
    PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB * n)
#define PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_FORMAT_AND_STRIDE(n) \
   (PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_FORMAT_AND_STRIDE +    \
    PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB * n)
#define PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_DIVISOR(n) \
   (PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_DIVISOR +    \
    PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB * n)
#define PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_CTRL(n) \
   (PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_0_CTRL +    \
    PVR_VERTEX_INPUT_PATCH_ID_PATCHES_PER_ATTRIB * n)

#define PVR_VERTEX_INPUT_PATCH_COUNT PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_ADDR(16U)

pdsc_program *pdsc_vertex_input_gen(void *mem_ctx, enum pdsc_feature features)
{
   pdsc_program *p = pdsc_program_create(mem_ctx, features, "vertex_input");

   DECL_TEMP32_ALIAS(p, vertex_id, PDSC_PRE_TEMP_VS_VERTEX_ID);
   DECL_TEMP32_ALIAS(p, instance_id, PDSC_PRE_TEMP_VS_INSTANCE_ID);

   ALLOC_TEMP64(p, zero64);
   pdsc_limm(p, pdsc_ref_lo32(zero64), pdsc_ref_imm(0));
   pdsc_limm(p, pdsc_ref_hi32(zero64), pdsc_ref_imm(0));

   ALLOC_TEMP32(p, one);
   pdsc_limm(p, one, pdsc_ref_imm(1));

   ALLOC_CONST32(p, indirect_const, PVR_VERTEX_INPUT_PATCH_ID_INDIRECT);
   ALLOC_TEMP64(p, indirect);
   pdsc_limm(p, pdsc_ref_hi32(indirect), pdsc_ref_imm(0));
   pdsc_mov32(p, pdsc_ref_lo32(indirect), indirect_const);

   DECL_PTEMP32(p, base_vertex_indirect, PVR_VDM_PTEMP_BASE_VERTEX);
   DECL_PTEMP32(p, base_instance_indirect, PVR_VDM_PTEMP_BASE_INSTANCE);
   DECL_PTEMP32(p, draw_index_indirect, PVR_VDM_PTEMP_DRAW_INDEX);
   DECL_PTEMP32(p, view_index_ptemp, PVR_VDM_PTEMP_VIEW_INDEX_OUT);
   ALLOC_CONST32(p,
                 base_instance_direct,
                 PVR_VERTEX_INPUT_PATCH_ID_BASE_INSTANCE);
   ALLOC_CONST32(p, base_vertex_direct, PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX);

   ALLOC_TEMP64(p, base_vertex_instance);
   pdsc_ref base_vertex = pdsc_ref_lo32(base_vertex_instance);
   pdsc_ref base_instance = pdsc_ref_hi32(base_vertex_instance);

   ALLOC_TEMP64(p, draw_view_index);
   pdsc_ref draw_index = pdsc_ref_lo32(draw_view_index);
   pdsc_ref view_index = pdsc_ref_hi32(draw_view_index);

   pdsc_mov32(p, base_instance, base_instance_direct);
   pdsc_mov32(p, base_vertex, base_vertex_direct);

   /* DrawIndex = 0 for direct variants */
   pdsc_limm(p, draw_index, pdsc_ref_imm(0));
   pdsc_mov32(p, view_index, view_index_ptemp);

   pdsc_cmp(p, zero64, indirect, .cop = PDSC_COP_NE);
   pdsc_instr_t not_p0 = pdsc_branch_push(p, PDSC_PRED_P0, true);
   {
      pdsc_mov32(p, base_vertex, base_vertex_indirect);
      pdsc_mov32(p, base_instance, base_instance_indirect);
      pdsc_mov32(p, draw_index, draw_index_indirect);
   }
   pdsc_branch_pop(p, not_p0);

   pdsc_ref vertex_id_instance_id = pdsc_ref_64_2x32(vertex_id, instance_id);
   ALLOC_TEMP32(p, instance_no_base);
   pdsc_add32(p, instance_id, instance_id, base_instance);
   pdsc_add32(p, instance_no_base, instance_id, base_instance, .sna = true);

   pdsc_doutw(p,
              base_vertex_instance,
              PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_A_DOUTW,
              pdsc_ref_null(),
              false);
   pdsc_doutw(p,
              base_vertex_instance,
              PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_B_DOUTW,
              pdsc_ref_null(),
              false);
   pdsc_doutw(p,
              vertex_id_instance_id,
              PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_A_DOUTW,
              pdsc_ref_null(),
              false);
   pdsc_doutw(p,
              vertex_id_instance_id,
              PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_B_DOUTW,
              pdsc_ref_null(),
              false);
   pdsc_doutw(p,
              draw_view_index,
              PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_A_DOUTW,
              pdsc_ref_null(),
              false);
   pdsc_doutw(p,
              draw_view_index,
              PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_B_DOUTW,
              pdsc_ref_null(),
              false);

   ALLOC_TEMP64(p, index_temp);
   ALLOC_TEMP64(p, temp64);
   pdsc_limm(p, pdsc_ref_hi32(temp64), pdsc_ref_imm(0));

   ALLOC_TEMP32(p, format_and_stride);
   ALLOC_TEMP32(p, stride);
   ALLOC_TEMP64(p, format);
   pdsc_limm(p, pdsc_ref_hi32(format), pdsc_ref_imm(0));

   ALLOC_CONST64(p, robust_values_addr, PVR_VERTEX_INPUT_PATCH_ID_ROBUSTNESS);

   ALLOC_TEMP64(p, addr);

   for (unsigned i = 0; i < PVR_MAX_VERTEX_INPUT_BINDINGS; i++) {
      ALLOC_CONST64(p, ctrl, PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_CTRL(i));
      ALLOC_CONST64(p, attrib_addr, PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_ADDR(i));
      pdsc_cmp(p, zero64, attrib_addr, .cop = PDSC_COP_EQ);
      pdsc_instr_t halt = pdsc_branch_push(p, PDSC_PRED_P0, true);
      {
         pdsc_setc(p, PDSC_PRED_IF0);
         pdsc_doutu(p,
                    PVR_VERTEX_INPUT_PATCH_ID_DOUTU,
                    false,
                    .mods.cc = true,
                    .mods.end = true);
      }
      pdsc_branch_pop(p, halt);

      ALLOC_CONST32(p,
                    format_and_stride_const,
                    PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_FORMAT_AND_STRIDE(i));

      pdsc_mov64(p, addr, attrib_addr);

      /* Upper 16 bits are the format, lower 15 bits are the stride. */
      pdsc_mov32(p, format_and_stride, format_and_stride_const);
      pdsc_shr32(p, pdsc_ref_lo32(format), format_and_stride, 16);
      pdsc_limm(p, stride, pdsc_ref_imm(INT16_MAX));
      pdsc_and32(p, stride, format_and_stride, stride);

      /* The format is encoded as an offset into the robustness buffer */
      ALLOC_CONST32(p, divisor, PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_DIVISOR(i));
      ALLOC_CONST32(p, max, PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_MAX_INDEX(i));

      /* The divisor is preset to (1 << 31) / attrib->divisor. This applies
       * the divisor to the instance id.
       */
      pdsc_mad(p, index_temp, divisor, instance_no_base, zero64);
      pdsc_shr64(p, index_temp, index_temp, 31);

      /* The final instance index will always fit into 32bits so we only need
       * a 32bit addition here.
       */
      pdsc_add32(p,
                 pdsc_ref_lo32(index_temp),
                 pdsc_ref_lo32(index_temp),
                 base_instance);

      pdsc_ref index_temp_lo = pdsc_ref_lo32(index_temp);

      /* The magic value for vertex rate is a divisor of UINT32_MAX. If we add
       * 1 this will roll over to 0 so we can simply compare against 0.
       */
      pdsc_add32(p, pdsc_ref_lo32(temp64), divisor, one);
      pdsc_cmp(p, temp64, pdsc_ref_imm(0), .cop = PDSC_COP_EQ);
      pdsc_setc(p, PDSC_PRED_P0);
      pdsc_mov32(p, index_temp_lo, vertex_id, .cc = true);

      /* If out of bounds, set the address we're loading from to be the
       * robustness value address and index to 0.
       */
      pdsc_mov32(p, pdsc_ref_lo32(temp64), max);
      pdsc_cmp(p, index_temp, temp64, .cop = PDSC_COP_GT);

      pdsc_setc(p, PDSC_PRED_P0);
      pdsc_limm(p, index_temp_lo, pdsc_ref_imm(0), .cc = true);
      pdsc_add64(p, addr, robust_values_addr, format, .cc = true);

      pdsc_ddmad(p, stride, index_temp_lo, addr, ctrl);
   }

   pdsc_setc(p, PDSC_PRED_IF0);
   pdsc_doutu(p,
              PVR_VERTEX_INPUT_PATCH_ID_DOUTU,
              false,
              .mods.cc = true,
              .mods.end = true);

   return p;
}

void pdsc_patch_vertex_input(pdsc_program *p,
                             struct pdsc_vertex_input_arguments *args,
                             uint32_t *const_buffer)
{
   pdsc_patch patches[PVR_VERTEX_INPUT_PATCH_COUNT] = {};
   unsigned patch = 0;

   struct pdsc_doutw_src1 vertex_doutw = {
      .ao = args->vertex_id_start,
      .bsize = args->vertex_id_count ? PDSC_DOUTW_BSIZE_LOWER
                                     : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_A_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &vertex_doutw),
   };

   struct pdsc_doutw_src1 instance_doutw = {
      .ao = args->instance_id_start,
      .bsize = args->instance_id_count ? PDSC_DOUTW_BSIZE_UPPER
                                       : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_VERTEX_INSTANCE_ID_B_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &instance_doutw),
   };

   struct pdsc_doutw_src1 base_vertex_doutw = {
      .ao = args->base_vertex_start,
      .bsize = args->base_vertex_count ? PDSC_DOUTW_BSIZE_LOWER
                                       : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_A_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &base_vertex_doutw),
   };

   struct pdsc_doutw_src1 base_instance_doutw = {
      .ao = args->base_instance_start,
      .bsize = args->base_instance_count ? PDSC_DOUTW_BSIZE_UPPER
                                         : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX_INSTANCE_B_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &base_instance_doutw),
   };

   struct pdsc_doutw_src1 draw_id_doutw = {
      .ao = args->draw_id_start,
      .bsize = args->draw_id_count ? PDSC_DOUTW_BSIZE_LOWER
                                   : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_A_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &draw_id_doutw),
   };

   struct pdsc_doutw_src1 view_index_doutw = {
      .ao = args->view_index_start,
      .bsize = args->view_index_count ? PDSC_DOUTW_BSIZE_UPPER
                                      : PDSC_DOUTW_BSIZE_NONE,
      .store_dest = PDSC_STORE_DEST_UNIFIED,
      .cmode = PDSC_CMODE_LD_CACHED,
      .last_issue = args->attrib_count == 0,
   };
   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_DRAW_VIEW_INDEX_B_DOUTW,
      .value = pdsc_doutw_src1_pack(p, &view_index_doutw),
   };

   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_INDIRECT,
      .value = args->draw_indirect,
   };

   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_BASE_INSTANCE,
      .value = args->base_instance,
   };

   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_BASE_VERTEX,
      .value = args->base_vertex,
   };

   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ROBUSTNESS,
      .value = args->robustness_addr,
   };

   for (unsigned i = 0; i < args->attrib_count; i++) {
      uint32_t divisor = args->attrib[i].divisor;
      uint32_t format_offset = args->attrib[i].format_offset;
      uint32_t stride = args->attrib[i].stride;
      /* Since PDS limm sign extends, we can't mask out more than 15 bits for
       * the binding stride.
       */
      assert(stride < INT16_MAX);

      if (!args->attrib[i].input_rate_vertex) {
         divisor = (divisor && stride) ? (1 << 31) / args->attrib[i].divisor
                                       : 0;
      } else {
         divisor = stride ? UINT32_MAX : 0;
      }

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_DIVISOR(i),
         .value = divisor,
      };

      uint32_t format_stride = format_offset << 16 | stride;

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_FORMAT_AND_STRIDE(i),
         .value = format_stride,
      };

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_ADDR(i),
         .value = args->attrib[i].addr,
      };

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_MAX_INDEX(i),
         .value = args->attrib[i].max_index,
      };

      struct pdsc_ddmad_src3 ddmad = {
         .ao = args->attrib[i].start,
         .bsize = args->attrib[i].count,
         .cmode = PDSC_CMODE_LD_CACHED,
         .store_dest = PDSC_STORE_DEST_UNIFIED,
         .last_issue = i == (args->attrib_count - 1),
      };

      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_CTRL(i),
         .value = pdsc_ddmad_src3_pack(p, &ddmad),
      };
   }

   for (unsigned i = args->attrib_count; i < PVR_MAX_VERTEX_INPUT_BINDINGS;
        i++) {
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_CTRL(i),
         .value = 0,
      };
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_DIVISOR(i),
         .value = 0,
      };
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_FORMAT_AND_STRIDE(i),
         .value = 0,
      };
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_ADDR(i),
         .value = 0,
      };
      patches[patch++] = (pdsc_patch){
         .patch_id = PVR_VERTEX_INPUT_PATCH_ID_ATTRIB_MAX_INDEX(i),
         .value = 0,
      };
   }

   struct pdsc_doutu_src0 doutu = {
      .exe_off = args->addr,
      .temps = args->temps,
      .sample_rate = PDSC_DOUTU_SAMPLE_RATE_INSTANCE,
   };

   patches[patch++] = (pdsc_patch){
      .patch_id = PVR_VERTEX_INPUT_PATCH_ID_DOUTU,
      .value = pdsc_doutu_src0_pack(p, &doutu),
   };

   pdsc_patch_program(p, ARRAY_SIZE(patches), patches, const_buffer);
}
