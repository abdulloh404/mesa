/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */

#include "nvkmd_nvopen.h"

#include "vk_drm_syncobj.h"
#include "vk_log.h"

#include <errno.h>

static ALWAYS_INLINE VkResult
nvkmd_nvopen_ctx_add_sync(struct nvkmd_ctx *ctx,
                        struct vk_object_base *log_obj,
                        uint32_t *sync_count,
                        struct nvopen_sync_op *syncs,
                        struct vk_sync *sync,
                        uint64_t sync_value)
{
   if (unlikely(*sync_count >= NVKMD_NVOPEN_MAX_SYNCS)) {
      VkResult result = ctx->ops->flush(ctx, log_obj);
      if (result != VK_SUCCESS)
         return result;
   }

   struct vk_drm_syncobj *syncobj = vk_sync_as_drm_syncobj(sync);
   assert(syncobj != NULL);

   syncs[(*sync_count)++] = (struct nvopen_sync_op) {
      .syncobj = syncobj->syncobj,
      .timeline_value = sync_value,
   };
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_create_exec_ctx(struct nvkmd_dev *_dev,
                           struct vk_object_base *log_obj,
                           enum nvkmd_engines engines,
                           struct nvkmd_ctx **ctx_out)
{
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(_dev);

   struct nvkmd_nvopen_exec_ctx *ctx = CALLOC_STRUCT(nvkmd_nvopen_exec_ctx);
   if (!ctx)
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);

   ctx->base.ops = &nvkmd_nvopen_exec_ctx_ops;
   ctx->base.dev = &dev->base;
   ctx->max_push = 1024u;
   ctx->req_push = UTIL_DYNARRAY_INIT;

   STATIC_ASSERT(NVKMD_ENGINE_COPY    == NVOPEN_CHAN_ENGINE_COPY);
   STATIC_ASSERT(NVKMD_ENGINE_2D      == NVOPEN_CHAN_ENGINE_2D);
   STATIC_ASSERT(NVKMD_ENGINE_3D      == NVOPEN_CHAN_ENGINE_3D);
   STATIC_ASSERT(NVKMD_ENGINE_M2MF    == NVOPEN_CHAN_ENGINE_M2MF);
   STATIC_ASSERT(NVKMD_ENGINE_COMPUTE == NVOPEN_CHAN_ENGINE_COMPUTE);

   int err = nvopen_chan_create(dev->rdev, (uint32_t)engines, &ctx->chan);
   if (err != 0) {
      util_dynarray_fini(&ctx->req_push);
      FREE(ctx);
      return vk_errorf(log_obj, VK_ERROR_OUT_OF_DEVICE_MEMORY,
                       "nvopen_chan_create(0x%x) failed (%d)",
                       (unsigned)engines, err);
   }

   *ctx_out = &ctx->base;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_exec_ctx_destroy(struct nvkmd_ctx *_ctx)
{
   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);
   util_dynarray_fini(&ctx->req_push);
   nvopen_chan_destroy(ctx->chan);
   FREE(ctx);
}

static VkResult
nvkmd_nvopen_exec_ctx_wait(struct nvkmd_ctx *_ctx,
                         struct vk_object_base *log_obj,
                         uint32_t wait_count,
                         const struct vk_sync_wait *waits)
{
   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);

   for (uint32_t i = 0; i < wait_count; i++) {
      VkResult result = nvkmd_nvopen_ctx_add_sync(&ctx->base, log_obj,
                                                &ctx->wait_count,
                                                ctx->req_wait,
                                                waits[i].sync,
                                                waits[i].wait_value);
      if (result != VK_SUCCESS)
         return result;
   }
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_exec_ctx_flush(struct nvkmd_ctx *_ctx,
                          struct vk_object_base *log_obj)
{
   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);
   uint32_t push_count = util_dynarray_num_elements(&ctx->req_push, struct nvopen_push_seg);

   if (push_count == 0 && ctx->wait_count == 0 && ctx->sig_count == 0)
      return VK_SUCCESS;

   int err = nvopen_chan_submit(ctx->chan,
                              util_dynarray_begin(&ctx->req_push), push_count,
                              ctx->req_wait, ctx->wait_count,
                              ctx->req_sig, ctx->sig_count);
   if (err != 0) {
      VkResult res = (err == -ENODEV) ? VK_ERROR_DEVICE_LOST : VK_ERROR_UNKNOWN;
      return vk_errorf(log_obj, res, "nvopen_chan_submit failed (%d)", err);
   }

   util_dynarray_clear(&ctx->req_push);
   ctx->wait_count = 0;
   ctx->sig_count = 0;
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_exec_ctx_exec(struct nvkmd_ctx *_ctx,
                         struct vk_object_base *log_obj,
                         uint32_t exec_count,
                         const struct nvkmd_ctx_exec *execs)
{
   if (exec_count == 0)
      return VK_SUCCESS;

   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);
   for (uint32_t i = 0; i < exec_count; i++) {
      uint32_t incomplete_count = 0;
      for (uint32_t j = i; j < exec_count; j++) {
         if (!execs[j].incomplete)
            break;
         incomplete_count++;
      }

      uint32_t cur = util_dynarray_num_elements(&ctx->req_push, struct nvopen_push_seg);
      if (unlikely(cur + incomplete_count >= ctx->max_push)) {
         VkResult result = nvkmd_nvopen_exec_ctx_flush(&ctx->base, log_obj);
         if (result != VK_SUCCESS)
            return result;
      }

      struct nvopen_push_seg seg = {
         .addr = execs[i].addr,
         .size_B = execs[i].size_B,
         .no_prefetch = execs[i].no_prefetch,
      };
      util_dynarray_append(&ctx->req_push, seg);
   }
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_exec_ctx_signal(struct nvkmd_ctx *_ctx,
                           struct vk_object_base *log_obj,
                           uint32_t signal_count,
                           const struct vk_sync_signal *signals)
{
   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);

   for (uint32_t i = 0; i < signal_count; i++) {
      VkResult result = nvkmd_nvopen_ctx_add_sync(&ctx->base, log_obj,
                                                &ctx->sig_count,
                                                ctx->req_sig,
                                                signals[i].sync,
                                                signals[i].signal_value);
      if (result != VK_SUCCESS)
         return result;
   }
   return nvkmd_nvopen_exec_ctx_flush(&ctx->base, log_obj);
}

static VkResult
nvkmd_nvopen_exec_ctx_sync(struct nvkmd_ctx *_ctx,
                         struct vk_object_base *log_obj)
{
   struct nvkmd_nvopen_exec_ctx *ctx = nvkmd_nvopen_exec_ctx(_ctx);

   VkResult result = nvkmd_nvopen_exec_ctx_flush(&ctx->base, log_obj);
   if (result != VK_SUCCESS)
      return result;

   int err = nvopen_chan_sync(ctx->chan);
   if (err != 0) {
      VkResult res = (err == -ENODEV) ? VK_ERROR_DEVICE_LOST : VK_ERROR_UNKNOWN;
      return vk_errorf(log_obj, res, "nvopen_chan_sync failed (%d)", err);
   }
   return VK_SUCCESS;
}

const struct nvkmd_ctx_ops nvkmd_nvopen_exec_ctx_ops = {
   .destroy = nvkmd_nvopen_exec_ctx_destroy,
   .wait = nvkmd_nvopen_exec_ctx_wait,
   .exec = nvkmd_nvopen_exec_ctx_exec,
   .signal = nvkmd_nvopen_exec_ctx_signal,
   .flush = nvkmd_nvopen_exec_ctx_flush,
   .sync = nvkmd_nvopen_exec_ctx_sync,
};

static VkResult
nvkmd_nvopen_create_bind_ctx(struct nvkmd_dev *_dev,
                           struct vk_object_base *log_obj,
                           struct nvkmd_ctx **ctx_out)
{
   struct nvkmd_nvopen_bind_ctx *ctx = CALLOC_STRUCT(nvkmd_nvopen_bind_ctx);
   if (!ctx)
      return vk_error(log_obj, VK_ERROR_OUT_OF_HOST_MEMORY);

   ctx->base.ops = &nvkmd_nvopen_bind_ctx_ops;
   ctx->base.dev = _dev;
   *ctx_out = &ctx->base;
   return VK_SUCCESS;
}

static void
nvkmd_nvopen_bind_ctx_destroy(struct nvkmd_ctx *_ctx)
{
   struct nvkmd_nvopen_bind_ctx *ctx = nvkmd_nvopen_bind_ctx(_ctx);
   FREE(ctx);
}

static VkResult
nvkmd_nvopen_bind_ctx_wait(struct nvkmd_ctx *_ctx,
                         struct vk_object_base *log_obj,
                         uint32_t wait_count,
                         const struct vk_sync_wait *waits)
{
   struct nvkmd_nvopen_bind_ctx *ctx = nvkmd_nvopen_bind_ctx(_ctx);

   for (uint32_t i = 0; i < wait_count; i++) {
      VkResult result = nvkmd_nvopen_ctx_add_sync(&ctx->base, log_obj,
                                                &ctx->wait_count,
                                                ctx->req_wait,
                                                waits[i].sync,
                                                waits[i].wait_value);
      if (result != VK_SUCCESS)
         return result;
   }
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_bind_ctx_flush(struct nvkmd_ctx *_ctx,
                          struct vk_object_base *log_obj)
{
   struct nvkmd_nvopen_bind_ctx *ctx = nvkmd_nvopen_bind_ctx(_ctx);
   struct nvkmd_nvopen_dev *dev = nvkmd_nvopen_dev(ctx->base.dev);

   if (ctx->op_count == 0 && ctx->wait_count == 0 && ctx->sig_count == 0)
      return VK_SUCCESS;

   int err = nvopen_dev_wait_syncs(dev->rdev, ctx->req_wait, ctx->wait_count);
   if (err != 0)
      return vk_errorf(log_obj, VK_ERROR_UNKNOWN, "bind_ctx wait failed (%d)", err);

   for (uint32_t i = 0; i < ctx->op_count; i++) {
      const struct nvkmd_nvopen_bind_item *it = &ctx->req_ops[i];
      if (it->op == NVKMD_BIND_OP_BIND) {
         err = nvopen_va_bind(dev->rdev, it->va->va_handle, it->addr,
                            it->bo, it->bo_offset_B, it->range_B, it->pte_kind);
      } else {
         err = nvopen_va_unbind(dev->rdev, it->va->va_handle, it->addr, it->range_B);
      }
      if (err != 0)
         return vk_errorf(log_obj, VK_ERROR_UNKNOWN, "bind_ctx op failed (%d)", err);
   }

   err = nvopen_dev_signal_syncs(dev->rdev, ctx->req_sig, ctx->sig_count);
   if (err != 0)
      return vk_errorf(log_obj, VK_ERROR_UNKNOWN, "bind_ctx signal failed (%d)", err);

   ctx->op_count = 0;
   ctx->wait_count = 0;
   ctx->sig_count = 0;
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_bind_ctx_bind(struct nvkmd_ctx *_ctx,
                         struct vk_object_base *log_obj,
                         uint32_t bind_count,
                         const struct nvkmd_ctx_bind *binds)
{
   struct nvkmd_nvopen_bind_ctx *ctx = nvkmd_nvopen_bind_ctx(_ctx);

   for (uint32_t i = 0; i < bind_count; i++) {
      struct nvkmd_nvopen_va *va = nvkmd_nvopen_va(binds[i].va);
      struct nvopen_bo *bo = (binds[i].op == NVKMD_BIND_OP_BIND)
                           ? nvkmd_nvopen_mem(binds[i].mem)->bo : NULL;
      uint64_t addr = va->base.addr + binds[i].va_offset_B;
      uint64_t bo_off = (binds[i].op == NVKMD_BIND_OP_BIND) ? binds[i].mem_offset_B : 0;

      if (ctx->op_count > 0) {
         struct nvkmd_nvopen_bind_item *prev = &ctx->req_ops[ctx->op_count - 1];
         if (prev->va == va && prev->op == binds[i].op &&
             prev->bo == bo && prev->pte_kind == va->base.pte_kind &&
             addr == prev->addr + prev->range_B &&
             (!bo || bo_off == prev->bo_offset_B + prev->range_B)) {
            prev->range_B += binds[i].range_B;
            continue;
         }
      }

      if (unlikely(ctx->op_count >= NVKMD_NVOPEN_MAX_BINDS)) {
         VkResult result = nvkmd_nvopen_bind_ctx_flush(&ctx->base, log_obj);
         if (result != VK_SUCCESS)
            return result;
      }

      ctx->req_ops[ctx->op_count++] = (struct nvkmd_nvopen_bind_item) {
         .op = binds[i].op,
         .va = va,
         .addr = addr,
         .range_B = binds[i].range_B,
         .bo = bo,
         .bo_offset_B = bo_off,
         .pte_kind = va->base.pte_kind,
      };
   }
   return VK_SUCCESS;
}

static VkResult
nvkmd_nvopen_bind_ctx_signal(struct nvkmd_ctx *_ctx,
                           struct vk_object_base *log_obj,
                           uint32_t signal_count,
                           const struct vk_sync_signal *signals)
{
   struct nvkmd_nvopen_bind_ctx *ctx = nvkmd_nvopen_bind_ctx(_ctx);

   for (uint32_t i = 0; i < signal_count; i++) {
      VkResult result = nvkmd_nvopen_ctx_add_sync(&ctx->base, log_obj,
                                                &ctx->sig_count,
                                                ctx->req_sig,
                                                signals[i].sync,
                                                signals[i].signal_value);
      if (result != VK_SUCCESS)
         return result;
   }
   return nvkmd_nvopen_bind_ctx_flush(&ctx->base, log_obj);
}

const struct nvkmd_ctx_ops nvkmd_nvopen_bind_ctx_ops = {
   .destroy = nvkmd_nvopen_bind_ctx_destroy,
   .wait = nvkmd_nvopen_bind_ctx_wait,
   .bind = nvkmd_nvopen_bind_ctx_bind,
   .signal = nvkmd_nvopen_bind_ctx_signal,
   .flush = nvkmd_nvopen_bind_ctx_flush,
   .sync = nvkmd_nvopen_bind_ctx_flush,
};

VkResult
nvkmd_nvopen_create_ctx(struct nvkmd_dev *dev,
                      struct vk_object_base *log_obj,
                      enum nvkmd_engines engines,
                      struct nvkmd_ctx **ctx_out)
{
   if (engines == NVKMD_ENGINE_BIND) {
      return nvkmd_nvopen_create_bind_ctx(dev, log_obj, ctx_out);
   } else {
      assert(!(engines & NVKMD_ENGINE_BIND));
      return nvkmd_nvopen_create_exec_ctx(dev, log_obj, engines, ctx_out);
   }
}
