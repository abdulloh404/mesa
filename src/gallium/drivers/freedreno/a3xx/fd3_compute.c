/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "pipe/p_state.h"
#include "util/u_math.h"

#include "freedreno_resource.h"

#include "fd3_compute.h"
#include "fd3_context.h"
#include "fd3_emit.h"
#include "fd3_texture.h"

#include "ir3/ir3_shader.h"

static void
a3xx_emit_preamble(struct fd_ringbuffer *ring, struct fd3_context *fd3_ctx)
{
   OUT_WFI(ring);
   OUT_PKT3(ring, CP_INVALIDATE_STATE, 1);
   OUT_RING(ring, 0x00007fff);

   /* MEMSIZEPERITEM is in 128-byte units. 128 bytes, stack offset
    * 0x80, four dwords of stack.
    */
   OUT_PKT0(ring, REG_A3XX_SP_VS_PVT_MEM_PARAM_REG, 3);
   OUT_RING(ring, A3XX_SP_VS_PVT_MEM_PARAM_REG_MEMSIZEPERITEM(128) |
                     A3XX_SP_VS_PVT_MEM_PARAM_REG_HWSTACKOFFSET(0x80) |
                     A3XX_SP_VS_PVT_MEM_PARAM_REG_HWSTACKSIZEPERTHREAD(4));
   OUT_RELOC(ring, fd3_ctx->vs_pvt_mem, 0, 0, 0);
   OUT_RING(ring, 0);

   OUT_PKT0(ring, REG_A3XX_SP_FS_PVT_MEM_PARAM_REG, 3);
   OUT_RING(ring, A3XX_SP_FS_PVT_MEM_PARAM_REG_MEMSIZEPERITEM(128) |
                     A3XX_SP_FS_PVT_MEM_PARAM_REG_HWSTACKOFFSET(0x80) |
                     A3XX_SP_FS_PVT_MEM_PARAM_REG_HWSTACKSIZEPERTHREAD(4));
   OUT_RELOC(ring, fd3_ctx->fs_pvt_mem, 0, 0, 0);
   OUT_RING(ring, 0);

   OUT_PKT0(ring, REG_A3XX_GRAS_SC_CONTROL, 1);
   OUT_RING(ring, A3XX_GRAS_SC_CONTROL_RENDER_MODE(RB_RENDERING_PASS) |
                     A3XX_GRAS_SC_CONTROL_MSAA_SAMPLES(MSAA_ONE));

   OUT_PKT0(ring, REG_A3XX_RB_MODE_CONTROL, 1);
   OUT_RING(ring, A3XX_RB_MODE_CONTROL_MARB_CACHE_SPLIT_MODE);

   OUT_PKT0(ring, REG_A3XX_HLSQ_CONST_VSPRESV_RANGE_REG, 2);
   OUT_RING(ring, 0);
   OUT_RING(ring, 0);

   OUT_PKT0(ring, REG_A3XX_SP_FS_OUTPUT_REG, 1);
   OUT_RING(ring, 0);
   OUT_PKT0(ring, REG_A3XX_SP_FS_MRT_REG(0), 4);
   OUT_RING(ring, 0);
   OUT_RING(ring, 0);
   OUT_RING(ring, 0);
   OUT_RING(ring, 0);
}

static void
cs_program_emit(struct fd_ringbuffer *ring, struct ir3_shader_variant *v)
{
   const struct ir3_info *i = &v->info;
   bool double_threadsize = i->double_threadsize;
   enum a3xx_threadsize thrsz = double_threadsize ? FOUR_QUADS : TWO_QUADS;
   const uint32_t invalid = regid(63, 0);
   unsigned full_footprint = i->max_reg + 1;
   if (!full_footprint)
      full_footprint = 1;
   uint32_t constlen = MAX2(v->constlen, 1);
   /* Graphics switches to CACHE at 128 units and keeps a 192-unit window. */
   bool cache = v->instrlen >= 128;
   unsigned instrsz = cache ? 192 : v->instrlen;
   unsigned shoff = cache ? 256 - instrsz : 0;

   OUT_WFI(ring);
   OUT_PKT0(ring, REG_A3XX_UCHE_CACHE_INVALIDATE0_REG, 2);
   OUT_RING(ring, A3XX_UCHE_CACHE_INVALIDATE0_REG_ADDR(0));
   OUT_RING(ring, A3XX_UCHE_CACHE_INVALIDATE1_REG_ADDR(0) |
                     A3XX_UCHE_CACHE_INVALIDATE1_REG_OPCODE(INVALIDATE) |
                     A3XX_UCHE_CACHE_INVALIDATE1_REG_ENTIRE_CACHE);

   OUT_PKT0(ring, REG_A3XX_HLSQ_CONTROL_0_REG, 6);
   OUT_RING(ring, A3XX_HLSQ_CONTROL_0_REG_FSTHREADSIZE(thrsz) |
                     COND(double_threadsize,
                          A3XX_HLSQ_CONTROL_0_REG_FSSUPERTHREADENABLE) |
                     A3XX_HLSQ_CONTROL_0_REG_COMPUTEMODE |
                     COND(cache, A3XX_HLSQ_CONTROL_0_REG_SPSHADERRESTART) |
                     A3XX_HLSQ_CONTROL_0_REG_SPCONSTFULLUPDATE |
                     A3XX_HLSQ_CONTROL_0_REG_FSONLYTEX |
                     A3XX_HLSQ_CONTROL_0_REG_CHUNKDISABLE |
                     A3XX_HLSQ_CONTROL_0_REG_CONSTMODE(1) |
                     A3XX_HLSQ_CONTROL_0_REG_LAZYUPDATEDISABLE);
   OUT_RING(ring, A3XX_HLSQ_CONTROL_1_REG_VSTHREADSIZE(TWO_QUADS) |
                     A3XX_HLSQ_CONTROL_1_REG_FRAGCOORDXYREGID(invalid) |
                     A3XX_HLSQ_CONTROL_1_REG_FRAGCOORDZWREGID(invalid));
   OUT_RING(ring, A3XX_HLSQ_CONTROL_2_REG_FACENESSREGID(invalid) |
                     A3XX_HLSQ_CONTROL_2_REG_COVVALUEREGID(invalid) |
                     A3XX_HLSQ_CONTROL_2_REG_PRIMALLOCTHRESHOLD(31));
   OUT_RING(ring, A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTERREGID(invalid) |
                     A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTERREGID(invalid) |
                     A3XX_HLSQ_CONTROL_3_REG_IJPERSPCENTROIDREGID(invalid) |
                     A3XX_HLSQ_CONTROL_3_REG_IJNONPERSPCENTROIDREGID(invalid));
   OUT_RING(ring, A3XX_HLSQ_VS_CONTROL_REG_CONSTLENGTH(0) |
                     A3XX_HLSQ_VS_CONTROL_REG_CONSTSTARTOFFSET(0) |
                     A3XX_HLSQ_VS_CONTROL_REG_INSTRLENGTH(0));
   OUT_RING(ring, A3XX_HLSQ_FS_CONTROL_REG_CONSTLENGTH(constlen) |
                     A3XX_HLSQ_FS_CONTROL_REG_CONSTSTARTOFFSET(0) |
                     A3XX_HLSQ_FS_CONTROL_REG_INSTRLENGTH(instrsz));

   OUT_PKT0(ring, REG_A3XX_SP_SP_CTRL_REG, 1);
   OUT_RING(ring, A3XX_SP_SP_CTRL_REG_CONSTMODE(1) |
                     A3XX_SP_SP_CTRL_REG_L0MODE(0));

   OUT_PKT0(ring, REG_A3XX_SP_VS_LENGTH_REG, 5);
   OUT_RING(ring, A3XX_SP_VS_LENGTH_REG_SHADERLENGTH(0));
   OUT_RING(ring, A3XX_SP_FS_CTRL_REG0_THREADMODE(MULTI) |
                     A3XX_SP_FS_CTRL_REG0_INSTRBUFFERMODE(cache ? CACHE : BUFFER) |
                     COND(cache, A3XX_SP_FS_CTRL_REG0_CACHEINVALID) |
                     A3XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(i->max_half_reg + 1) |
                     A3XX_SP_FS_CTRL_REG0_FULLREGFOOTPRINT(full_footprint) |
                     A3XX_SP_FS_CTRL_REG0_THREADSIZE(thrsz) |
                     COND(double_threadsize, A3XX_SP_FS_CTRL_REG0_SUPERTHREADMODE) |
                     A3XX_SP_FS_CTRL_REG0_COMPUTEMODE |
                     A3XX_SP_FS_CTRL_REG0_LENGTH(instrsz));
   OUT_RING(ring, A3XX_SP_FS_CTRL_REG1_CONSTLENGTH(constlen) |
                     A3XX_SP_FS_CTRL_REG1_CONSTMAXID(constlen - 1) |
                     A3XX_SP_FS_CTRL_REG1_HALFPRECVAROFFSET(63));
   OUT_RING(ring, A3XX_SP_FS_OBJ_OFFSET_REG_CONSTOBJECTOFFSET(0) |
                     A3XX_SP_FS_OBJ_OFFSET_REG_SHADEROBJOFFSET(shoff));
   OUT_RELOC(ring, v->bo, 0, 0, 0); /* SP_FS_OBJ_START */

   OUT_PKT0(ring, REG_A3XX_SP_FS_LENGTH_REG, 1);
   OUT_RING(ring, A3XX_SP_FS_LENGTH_REG_SHADERLENGTH(v->instrlen));

   if (!cache) {
      OUT_PKT3(ring, CP_LOAD_STATE, 2);
      OUT_RING(ring, CP_LOAD_STATE_0_DST_OFF(0) |
                        CP_LOAD_STATE_0_STATE_SRC(SS_INDIRECT) |
                        CP_LOAD_STATE_0_STATE_BLOCK(SB_FRAG_SHADER) |
                        CP_LOAD_STATE_0_NUM_UNIT(v->instrlen));
      OUT_RELOC(ring, v->bo, 0, CP_LOAD_STATE_1_STATE_TYPE(ST_SHADER), 0);
   }

   /* LMSIZE 0 disables ldl/stl. */
   OUT_PKT0(ring, REG_A3XX_VPC_ATTR, 2);
   OUT_RING(ring, A3XX_VPC_ATTR_THRDASSIGN(1) | A3XX_VPC_ATTR_LMSIZE(0));
   OUT_RING(ring, 0);
}

static struct fd_bo *
a3xx_shared_scratch(struct fd_screen *screen, const struct ir3_shader_variant *v,
                    const struct pipe_grid_info *info)
{
   uint32_t stride = align(v->shared_size, 16);
   uint64_t nx = info->grid[0] ? info->grid[0] : 1;
   uint64_t ny = info->grid[1] ? info->grid[1] : 1;
   uint64_t nz = info->grid[2] ? info->grid[2] : 1;
   uint64_t bytes = nx * ny * nz * stride;
   struct fd_bo *bo;
   void *map;

   if (!v->shared_size || bytes > UINT32_MAX)
      return NULL;

   bo = fd_bo_new(screen->dev, bytes, 0, "a3xx-shared");
   if (!bo)
      return NULL;

   map = fd_bo_map(bo);
   if (map)
      memset(map, 0, bytes);
   return bo;
}

static void
fd3_launch_grid(struct fd_context *ctx, const struct pipe_grid_info *info)
   assert_dt
{
   struct fd3_context *fd3_ctx = fd3_context(ctx);
   struct ir3_shader_key key = {};
   struct ir3_shader *shader = ir3_get_shader(ctx->compute);
   struct fd_ringbuffer *ring = ctx->batch->draw;

   if (!shader)
      return;

   if (ir3_get_shader_info(ctx->compute)->uses_texture_gather) {
      key.has_per_samp = true;
      memcpy(key.fsampler_swizzles, fd3_ctx->csampler_swizzles,
             sizeof(key.fsampler_swizzles));
      key.fgather_border =
         fd3_gather_border_mask(&ctx->tex[MESA_SHADER_COMPUTE]);
   }

   struct ir3_shader_variant *v =
      ir3_shader_variant(shader, key, false, &ctx->debug);
   if (!v)
      return;

   struct fd_bo *shared = a3xx_shared_scratch(ctx->screen, v, info);

   if (v->shared_size && !shared) {
      fd_batch_flush(ctx->batch);
      return;
   }

   a3xx_emit_preamble(ring, fd3_ctx);
   cs_program_emit(ring, v);
   fd3_emit_cs_textures(ctx, ring, v);
   fd3_emit_cs_consts(v, ring, ctx, info, shared);
   if (shared)
      fd_bo_del(shared);

   const unsigned *local_size = info->block;
   const unsigned *num_groups = info->grid;
   /* mesa/st leaves work_dim at 0. a4xx Gallium uses 3 in that case. */
   const unsigned work_dim = info->work_dim ? info->work_dim : 3;

   /* A 7-dword write stops before HLSQ_CL_CONTROL at 0x2211. */
   OUT_PKT0(ring, REG_A3XX_HLSQ_CL_NDRANGE_0_REG, 7);
   OUT_RING(ring, A3XX_HLSQ_CL_NDRANGE_0_REG_WORKDIM(work_dim) |
                     A3XX_HLSQ_CL_NDRANGE_0_REG_LOCALSIZE0(local_size[0]) |
                     A3XX_HLSQ_CL_NDRANGE_0_REG_LOCALSIZE1(local_size[1]) |
                     A3XX_HLSQ_CL_NDRANGE_0_REG_LOCALSIZE2(local_size[2]));
   OUT_RING(ring, local_size[0] * num_groups[0]);
   OUT_RING(ring, 0);
   OUT_RING(ring, local_size[1] * num_groups[1]);
   OUT_RING(ring, 0);
   OUT_RING(ring, local_size[2] * num_groups[2]);
   OUT_RING(ring, 0);

   uint32_t local_id =
      ir3_find_sysval_regid(v, SYSTEM_VALUE_LOCAL_INVOCATION_ID);
   /* Gen 3 compute always allocates driver params, so this is unused. */
   uint32_t unused = MAX2(v->constlen, 1) * 4;
   uint32_t wgid = unused;
   uint32_t numwg = unused;
   uint32_t kern_dim = unused;
   uint32_t wg_size = unused;
   uint32_t base_id = unused;

   if (v->const_state->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].size_vec4) {
      uint32_t driver_param_base =
         v->const_state->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS]
            .offset_vec4 *
         4;
      wgid = driver_param_base + IR3_DP_CS(workgroup_id_x);
      numwg = driver_param_base + IR3_DP_CS(num_work_groups_x);
      kern_dim = driver_param_base + IR3_DP_CS(work_dim);
      wg_size = driver_param_base + IR3_DP_CS(local_group_size_x);
      base_id = driver_param_base + IR3_DP_CS(base_group_x);
   }

   /* 63 does not retire, so an absent local id is r0.x. */
   if (local_id == INVALID_REG)
      local_id = 0;

   OUT_PKT0(ring, REG_A3XX_HLSQ_CL_CONTROL_0_REG, 2);
   OUT_RING(ring, A3XX_HLSQ_CL_CONTROL_0_REG_WGIDCONSTID(wgid) |
                     A3XX_HLSQ_CL_CONTROL_0_REG_KERNELDIMCONSTID(kern_dim) |
                     A3XX_HLSQ_CL_CONTROL_0_REG_LOCALIDREGID(local_id));
   OUT_RING(ring, A3XX_HLSQ_CL_CONTROL_1_REG_BASEIDCONSTID(base_id) |
                     A3XX_HLSQ_CL_CONTROL_1_REG_WORKGROUPSIZECONSTID(wg_size));

   OUT_PKT0(ring, REG_A3XX_HLSQ_CL_KERNEL_CONST_REG, 4);
   OUT_RING(ring, A3XX_HLSQ_CL_KERNEL_CONST_REG_BASEIDCONSTID(base_id) |
                     A3XX_HLSQ_CL_KERNEL_CONST_REG_NUMWGCONSTID(numwg));
   OUT_RING(ring, info->grid[0]);
   OUT_RING(ring, info->grid[1]);
   OUT_RING(ring, info->grid[2]);

   OUT_PKT0(ring, REG_A3XX_HLSQ_CL_WG_OFFSET_REG, 1);
   OUT_RING(ring, A3XX_HLSQ_CL_WG_OFFSET_REG_BASEIDCONSTID(base_id));

   OUT_PKT3(ring, CP_RUN_OPENCL, 1);
   OUT_RING(ring, 0);
   OUT_WFI(ring);
   fd_event_write(ctx->batch, ring, CACHE_FLUSH);
   OUT_WFI(ring);

   OUT_PKT0(ring, REG_A3XX_HLSQ_CL_CONTROL_0_REG, 1);
   OUT_RING(ring, 0);
   OUT_WFI(ring);
   OUT_PKT0(ring, REG_A3XX_HLSQ_CONTROL_0_REG, 1);
   OUT_RING(ring, A3XX_HLSQ_CONTROL_0_REG_FSONLYTEX |
                     A3XX_HLSQ_CONTROL_0_REG_CHUNKDISABLE |
                     A3XX_HLSQ_CONTROL_0_REG_SPCONSTFULLUPDATE |
                     A3XX_HLSQ_CONTROL_0_REG_TPFULLUPDATE);

   fd_batch_flush(ctx->batch);
}

void
fd3_compute_init(struct pipe_context *pctx) disable_thread_safety_analysis
{
   struct fd_context *ctx = fd_context(pctx);

   ctx->launch_grid = fd3_launch_grid;
   pctx->create_compute_state = ir3_shader_compute_state_create;
   pctx->delete_compute_state = ir3_shader_state_delete;
}
