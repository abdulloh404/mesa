/*
 * Copyright © 2021 Collabora Ltd.
 *
 * Derived from tu_device.c which is:
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>

#include "genxml/gen_macros.h"

#include "decode.h"

#include "panvk_cmd_buffer.h"
#include "panvk_device.h"
#include "panvk_entrypoints.h"
#include "panvk_event.h"
#include "panvk_image.h"
#include "panvk_image_view.h"
#include "panvk_instance.h"
#include "panvk_physical_device.h"
#include "panvk_priv_bo.h"
#include "panvk_queue.h"

#include "vk_common_entrypoints.h"
#include "vk_drm_syncobj.h"
#include "vk_framebuffer.h"
#include "vk_util.h"

#include "kmod/pan_kmod.h"

#include "drm-uapi/panfrost_drm.h"

static inline bool
panvk_jm_use_submit2(const struct panvk_device *dev)
{
   return pan_kmod_driver_version_at_least(&dev->kmod.dev->driver, 1, 8) &&
          dev->kmod.dev->sync_ops->timeline_wait != NULL;
}

static void
panvk_batch_prepare_submit(struct panvk_device *dev,
                           struct panvk_cmd_buffer *cmdbuf,
                           struct panvk_batch *batch)
{
   /* Reset the batch if it's already been issued */
   if (batch->issued) {
      util_dynarray_foreach(&batch->jobs, void *, job)
         memset((*job), 0, 4 * 4);

      /* Reset the tiler before re-issuing the batch */
      if (batch->tiler.ctx_descs.cpu) {
         memcpy(batch->tiler.heap_desc.cpu, &batch->tiler.heap_templ,
                sizeof(batch->tiler.heap_templ));

         struct mali_tiler_context_packed *ctxs = batch->tiler.ctx_descs.cpu;

         for (uint32_t i = 0; i < batch->fb.layer_count; i++)
            memcpy(&ctxs[i], &batch->tiler.ctx_templ, sizeof(*ctxs));
      }

      /* We don't keep track of BO <-> job relationship, so let's just flush the
       * whole desc pool for now. */
      panvk_pool_flush_maps(&cmdbuf->desc_pool);
   }

   /* Flush pending synchronization requests before submitting the job, to
    * make sure things are GPU-visible. */
   pan_kmod_flush_bo_map_syncs(dev->kmod.dev);
}

static void
panvk_job_debug_post_submit(struct panvk_device *dev,
                            struct panvk_physical_device *phys_dev,
                            struct panvk_gpu_queue *queue,
                            struct panvk_cmd_buffer *cmdbuf, uint64_t jc)
{
   if (PANVK_DEBUG(TRACE) || PANVK_DEBUG(SYNC)) {
      ASSERTED int ret = pan_kmod_sync_wait(dev->kmod.dev, &queue->sync, 1,
                                            INT64_MAX, 0, NULL);
      assert(!ret);

      /* If we want to read the descriptors back, we need to invalidate the
       * whole desc pool, otherwise we might end up with stale data. */
      panvk_pool_invalidate_maps(&cmdbuf->desc_pool);
      pan_kmod_flush_bo_map_syncs(dev->kmod.dev);
   }

   if (PANVK_DEBUG(TRACE))
      pandecode_jc(dev->debug.decode_ctx, jc,
                   phys_dev->kmod.dev->props.gpu_id);

   if (PANVK_DEBUG(DUMP))
      pandecode_dump_mappings(dev->debug.decode_ctx);

   if (PANVK_DEBUG(SYNC))
      pandecode_abort_on_fault(dev->debug.decode_ctx, jc,
                               phys_dev->kmod.dev->props.gpu_id);
}

static void
panvk_queue_submit_batch(struct panvk_gpu_queue *queue,
                         struct panvk_cmd_buffer *cmdbuf,
                         struct panvk_batch *batch, uint32_t *bos,
                         unsigned nr_bos, uint32_t *in_fences,
                         unsigned nr_in_fences)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   struct panvk_physical_device *phys_dev =
      to_panvk_physical_device(dev->vk.physical);
   ASSERTED int ret;

   panvk_batch_prepare_submit(dev, cmdbuf, batch);

   if (batch->vtc_jc.first_job) {
      struct drm_panfrost_submit submit = {
         .bo_handles = (uintptr_t)bos,
         .bo_handle_count = nr_bos,
         .in_syncs = (uintptr_t)in_fences,
         .in_sync_count = nr_in_fences,
         .out_sync = queue->sync,
         .jc = batch->vtc_jc.first_job,
      };

      ret = pan_kmod_ioctl(dev->drm_fd, DRM_IOCTL_PANFROST_SUBMIT, &submit);
      assert(!ret);

      panvk_job_debug_post_submit(dev, phys_dev, queue, cmdbuf, submit.jc);
   }

   if (batch->frag_jc.first_job) {
      struct drm_panfrost_submit submit = {
         .bo_handles = (uintptr_t)bos,
         .bo_handle_count = nr_bos,
         .out_sync = queue->sync,
         .jc = batch->frag_jc.first_job,
         .requirements = PANFROST_JD_REQ_FS,
      };

      if (batch->vtc_jc.first_job) {
         submit.in_syncs = (uintptr_t)(&queue->sync);
         submit.in_sync_count = 1;
      } else {
         submit.in_syncs = (uintptr_t)in_fences;
         submit.in_sync_count = nr_in_fences;
      }

      ret = pan_kmod_ioctl(dev->drm_fd, DRM_IOCTL_PANFROST_SUBMIT, &submit);
      assert(!ret);

      panvk_job_debug_post_submit(dev, phys_dev, queue, cmdbuf, submit.jc);
   }

   if (PANVK_DEBUG(TRACE))
      pandecode_next_frame(dev->debug.decode_ctx);

   batch->issued = true;
}

static void
panvk_queue_transfer_sync(struct panvk_gpu_queue *queue, uint32_t syncobj)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   ASSERTED int ret;

   if (panvk_jm_use_submit2(dev)) {
      ret = pan_kmod_sync_transfer(dev->kmod.dev, syncobj, 0, queue->sync, 0,
                                   0);
      assert(!ret);
      return;
   }

   struct drm_syncobj_handle handle = {
      .handle = queue->sync,
      .flags = DRM_SYNCOBJ_HANDLE_TO_FD_FLAGS_EXPORT_SYNC_FILE,
      .fd = -1,
   };

   ret = pan_kmod_ioctl(dev->drm_fd, DRM_IOCTL_SYNCOBJ_HANDLE_TO_FD, &handle);
   assert(!ret);
   assert(handle.fd >= 0);

   handle.handle = syncobj;
   ret = pan_kmod_ioctl(dev->drm_fd, DRM_IOCTL_SYNCOBJ_FD_TO_HANDLE, &handle);
   assert(!ret);

   close(handle.fd);
}

static bool
panvk_sync_op_from_wait(const struct vk_sync_wait *wait,
                        struct drm_panfrost_sync_op *out_op)
{
   assert(vk_sync_type_is_drm_syncobj(wait->sync->type));
   struct vk_drm_syncobj *syncobj = vk_sync_as_drm_syncobj(wait->sync);
   bool is_timeline = (wait->sync->flags & VK_SYNC_IS_TIMELINE) != 0;

   /* Timeline point 0 is trivially satisfied and rejected by SUBMIT2. */
   if (is_timeline && wait->wait_value == 0)
      return false;

   *out_op = (struct drm_panfrost_sync_op){
      .flags = (is_timeline ? DRM_PANFROST_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ
                            : DRM_PANFROST_SYNC_OP_HANDLE_TYPE_SYNCOBJ) |
               DRM_PANFROST_SYNC_OP_WAIT,
      .handle = syncobj->syncobj,
      .timeline_value = is_timeline ? wait->wait_value : 0,
   };
   return true;
}

static bool
panvk_sync_op_from_signal(const struct vk_sync_signal *signal,
                          struct drm_panfrost_sync_op *out_op)
{
   assert(vk_sync_type_is_drm_syncobj(signal->sync->type));
   struct vk_drm_syncobj *syncobj = vk_sync_as_drm_syncobj(signal->sync);
   bool is_timeline = (signal->sync->flags & VK_SYNC_IS_TIMELINE) != 0;

   if (is_timeline) {
      assert(signal->signal_value > 0);
      if (signal->signal_value == 0)
         return false;
   }

   *out_op = (struct drm_panfrost_sync_op){
      .flags = (is_timeline ? DRM_PANFROST_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ
                            : DRM_PANFROST_SYNC_OP_HANDLE_TYPE_SYNCOBJ) |
               DRM_PANFROST_SYNC_OP_SIGNAL,
      .handle = syncobj->syncobj,
      .timeline_value = is_timeline ? signal->signal_value : 0,
   };
   return true;
}

static VkResult
panvk_queue_submit_job_v2(struct panvk_gpu_queue *queue,
                          struct panvk_cmd_buffer *cmdbuf, uint64_t jc,
                          uint32_t requirements, const uint32_t *bos,
                          unsigned nr_bos,
                          const struct drm_panfrost_sync_op *sync_ops,
                          unsigned nr_sync_ops)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   struct panvk_physical_device *phys_dev =
      to_panvk_physical_device(dev->vk.physical);
   struct drm_panfrost_submit2 submit = {
      .jc = jc,
      .bo_handles = (uintptr_t)bos,
      .bo_handle_count = nr_bos,
      .sync_ops = (uintptr_t)sync_ops,
      .sync_op_count = nr_sync_ops,
      .sync_op_stride = sizeof(*sync_ops),
      .requirements = requirements,
   };

   int ret = pan_kmod_ioctl(dev->drm_fd, DRM_IOCTL_PANFROST_SUBMIT2, &submit);
   if (ret) {
      return panvk_error(dev, errno == ENOMEM ? VK_ERROR_OUT_OF_HOST_MEMORY
                                              : VK_ERROR_DEVICE_LOST);
   }

   panvk_job_debug_post_submit(dev, phys_dev, queue, cmdbuf, jc);
   return VK_SUCCESS;
}

static VkResult
panvk_queue_merge_waits_into_sync(struct panvk_gpu_queue *queue,
                                  const struct vk_sync_wait *waits,
                                  unsigned wait_count,
                                  struct panvk_batch *batch)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   bool has_waits = false;

   for (unsigned i = 0; i < wait_count; i++) {
      bool is_timeline = (waits[i].sync->flags & VK_SYNC_IS_TIMELINE) != 0;
      if (!is_timeline || waits[i].wait_value > 0) {
         has_waits = true;
         break;
      }
   }

   if (!has_waits && batch) {
      util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op, op) {
         if (op->type == PANVK_EVENT_OP_WAIT) {
            has_waits = true;
            break;
         }
      }
   }

   if (!has_waits)
      return VK_SUCCESS;

   /* Chain queue->sync and every wait onto a temporary timeline syncobj, then
    * replace queue->sync with the whole chain so subsequent work waits on all
    * of them.
    */
   uint32_t tmp_syncobj;
   int ret = pan_kmod_sync_create(dev->kmod.dev, 0, &tmp_syncobj);
   if (ret)
      return panvk_error(dev, VK_ERROR_OUT_OF_HOST_MEMORY);

   uint64_t point = 1;
   ret = pan_kmod_sync_transfer(dev->kmod.dev, tmp_syncobj, point++,
                                queue->sync, 0, 0);
   if (ret)
      goto out_destroy;

   for (unsigned i = 0; i < wait_count; i++) {
      assert(vk_sync_type_is_drm_syncobj(waits[i].sync->type));
      struct vk_drm_syncobj *syncobj = vk_sync_as_drm_syncobj(waits[i].sync);
      bool is_timeline = (waits[i].sync->flags & VK_SYNC_IS_TIMELINE) != 0;

      if (is_timeline && waits[i].wait_value == 0)
         continue;

      ret = pan_kmod_sync_transfer(dev->kmod.dev, tmp_syncobj, point++,
                                   syncobj->syncobj,
                                   is_timeline ? waits[i].wait_value : 0, 0);
      if (ret)
         goto out_destroy;
   }

   if (batch) {
      util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op, op) {
         if (op->type != PANVK_EVENT_OP_WAIT)
            continue;

         ret = pan_kmod_sync_transfer(dev->kmod.dev, tmp_syncobj, point++,
                                      op->event->syncobj, 0, 0);
         if (ret)
            goto out_destroy;
      }
   }

   ret = pan_kmod_sync_transfer(dev->kmod.dev, queue->sync, 0, tmp_syncobj, 0,
                                0);

out_destroy:
   pan_kmod_sync_destroy(dev->kmod.dev, tmp_syncobj);
   if (ret) {
      return panvk_error(dev, errno == ENOMEM ? VK_ERROR_OUT_OF_HOST_MEMORY
                                              : VK_ERROR_DEVICE_LOST);
   }

   return VK_SUCCESS;
}

static VkResult
panvk_queue_transfer_signals(struct panvk_gpu_queue *queue,
                             const struct vk_sync_signal *signals,
                             unsigned signal_count)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);

   for (unsigned i = 0; i < signal_count; i++) {
      assert(vk_sync_type_is_drm_syncobj(signals[i].sync->type));
      struct vk_drm_syncobj *syncobj = vk_sync_as_drm_syncobj(signals[i].sync);
      bool is_timeline = (signals[i].sync->flags & VK_SYNC_IS_TIMELINE) != 0;

      if (is_timeline) {
         assert(signals[i].signal_value > 0);
         if (signals[i].signal_value == 0)
            continue;
      }

      int ret = pan_kmod_sync_transfer(
         dev->kmod.dev, syncobj->syncobj,
         is_timeline ? signals[i].signal_value : 0, queue->sync, 0, 0);
      if (ret) {
         return panvk_error(dev, errno == ENOMEM ? VK_ERROR_OUT_OF_HOST_MEMORY
                                                 : VK_ERROR_DEVICE_LOST);
      }
   }

   return VK_SUCCESS;
}

static unsigned
panvk_batch_max_bos(struct panvk_cmd_buffer *cmdbuf, struct panvk_batch *batch)
{
   return panvk_pool_num_bos(&cmdbuf->desc_pool) +
          panvk_pool_num_bos(&cmdbuf->varying_pool) +
          panvk_pool_num_bos(&cmdbuf->tls_pool) + batch->fb.bo_count +
          (batch->blit.src ? 1 : 0) + (batch->blit.dst ? 1 : 0) +
          (batch->vtc_jc.first_tiler ? 1 : 0) + 1;
}

static unsigned
panvk_batch_collect_bos(struct panvk_device *dev,
                        struct panvk_cmd_buffer *cmdbuf,
                        struct panvk_batch *batch, uint32_t *bos,
                        ASSERTED unsigned max_bos)
{
   unsigned bo_idx = 0;

   panvk_pool_get_bo_handles(&cmdbuf->desc_pool, &bos[bo_idx]);
   bo_idx += panvk_pool_num_bos(&cmdbuf->desc_pool);

   panvk_pool_get_bo_handles(&cmdbuf->varying_pool, &bos[bo_idx]);
   bo_idx += panvk_pool_num_bos(&cmdbuf->varying_pool);

   panvk_pool_get_bo_handles(&cmdbuf->tls_pool, &bos[bo_idx]);
   bo_idx += panvk_pool_num_bos(&cmdbuf->tls_pool);

   for (unsigned i = 0; i < batch->fb.bo_count; i++)
      bos[bo_idx++] = pan_kmod_bo_handle(batch->fb.bos[i]);

   if (batch->blit.src)
      bos[bo_idx++] = pan_kmod_bo_handle(batch->blit.src);

   if (batch->blit.dst)
      bos[bo_idx++] = pan_kmod_bo_handle(batch->blit.dst);

   if (batch->vtc_jc.first_tiler)
      bos[bo_idx++] = pan_kmod_bo_handle(dev->tiler_heap->bo);

   bos[bo_idx++] = pan_kmod_bo_handle(dev->sample_positions->bo);
   assert(bo_idx == max_bos);

   /* Merge identical BO entries. */
   unsigned nr_bos = bo_idx;
   for (unsigned x = 0; x < nr_bos; x++) {
      for (unsigned y = x + 1; y < nr_bos;) {
         if (bos[x] == bos[y])
            bos[y] = bos[--nr_bos];
         else
            y++;
      }
   }

   return nr_bos;
}

static VkResult
panvk_queue_submit_batch_v2(struct panvk_gpu_queue *queue,
                            struct panvk_cmd_buffer *cmdbuf,
                            struct panvk_batch *batch, const uint32_t *bos,
                            unsigned nr_bos, const struct vk_sync_wait *waits,
                            unsigned wait_count,
                            const struct vk_sync_signal *signals,
                            unsigned signal_count, uint32_t *job_idx,
                            uint32_t last_job_idx)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   unsigned nr_event_ops = util_dynarray_num_elements(
      &batch->event_ops, struct panvk_cmd_event_op);
   unsigned max_ops = 2 + wait_count + nr_event_ops + signal_count;
   STACK_ARRAY(struct drm_panfrost_sync_op, sync_ops, max_ops);
   VkResult result = VK_SUCCESS;
   bool first_job_in_batch = true;

   panvk_batch_prepare_submit(dev, cmdbuf, batch);

   uint64_t jcs[2] = {batch->vtc_jc.first_job, batch->frag_jc.first_job};
   uint32_t reqs[2] = {0, PANFROST_JD_REQ_FS};

   for (unsigned s = 0; s < ARRAY_SIZE(jcs); s++) {
      if (!jcs[s])
         continue;

      unsigned nr_ops = 0;

      /* Always serialize after prior queue work via queue->sync. */
      sync_ops[nr_ops++] = (struct drm_panfrost_sync_op){
         .flags = DRM_PANFROST_SYNC_OP_HANDLE_TYPE_SYNCOBJ |
                  DRM_PANFROST_SYNC_OP_WAIT,
         .handle = queue->sync,
         .timeline_value = 0,
      };

      if (first_job_in_batch) {
         for (unsigned i = 0; i < wait_count; i++) {
            if (panvk_sync_op_from_wait(&waits[i], &sync_ops[nr_ops]))
               nr_ops++;
         }

         util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op,
                               op) {
            if (op->type != PANVK_EVENT_OP_WAIT)
               continue;

            sync_ops[nr_ops++] = (struct drm_panfrost_sync_op){
               .flags = DRM_PANFROST_SYNC_OP_HANDLE_TYPE_SYNCOBJ |
                        DRM_PANFROST_SYNC_OP_WAIT,
               .handle = op->event->syncobj,
               .timeline_value = 0,
            };
         }

         first_job_in_batch = false;
      }

      /* Always update queue->sync with the completion fence of this job. */
      sync_ops[nr_ops++] = (struct drm_panfrost_sync_op){
         .flags = DRM_PANFROST_SYNC_OP_HANDLE_TYPE_SYNCOBJ |
                  DRM_PANFROST_SYNC_OP_SIGNAL,
         .handle = queue->sync,
         .timeline_value = 0,
      };

      if (*job_idx == last_job_idx) {
         for (unsigned i = 0; i < signal_count; i++) {
            if (panvk_sync_op_from_signal(&signals[i], &sync_ops[nr_ops]))
               nr_ops++;
         }
      }

      assert(nr_ops <= max_ops);

      result = panvk_queue_submit_job_v2(queue, cmdbuf, jcs[s], reqs[s], bos,
                                         nr_bos, sync_ops, nr_ops);
      (*job_idx)++;
      if (result != VK_SUCCESS)
         goto out;
   }

   if (PANVK_DEBUG(TRACE))
      pandecode_next_frame(dev->debug.decode_ctx);

   batch->issued = true;

out:
   STACK_ARRAY_FINISH(sync_ops);
   return result;
}

static void
panvk_add_wait_event_syncobjs(struct panvk_batch *batch, uint32_t *in_fences,
                              unsigned *nr_in_fences)
{
   util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op, op) {
      switch (op->type) {
      case PANVK_EVENT_OP_SET:
         /* Nothing to do yet */
         break;
      case PANVK_EVENT_OP_RESET:
         /* Nothing to do yet */
         break;
      case PANVK_EVENT_OP_WAIT:
         in_fences[(*nr_in_fences)++] = op->event->syncobj;
         break;
      default:
         UNREACHABLE("bad panvk_cmd_event_op type\n");
      }
   }
}

static void
panvk_signal_event_syncobjs(struct panvk_gpu_queue *queue,
                            struct panvk_batch *batch)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);

   util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op, op) {
      switch (op->type) {
      case PANVK_EVENT_OP_SET: {
         panvk_queue_transfer_sync(queue, op->event->syncobj);
         break;
      }
      case PANVK_EVENT_OP_RESET: {
         struct panvk_event *event = op->event;

         struct drm_syncobj_array objs = {
            .handles = (uint64_t)(uintptr_t)&event->syncobj,
            .count_handles = 1};

         ASSERTED int ret = pan_kmod_ioctl(dev->drm_fd,
                                  DRM_IOCTL_SYNCOBJ_RESET, &objs);
         assert(!ret);
         break;
      }
      case PANVK_EVENT_OP_WAIT:
         /* Nothing left to do */
         break;
      default:
         UNREACHABLE("bad panvk_cmd_event_op type\n");
      }
   }
}

static VkResult
panvk_queue_submit_v2(struct panvk_gpu_queue *queue,
                      struct vk_queue_submit *submit)
{
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);
   uint32_t total_jobs = 0;
   bool has_trailing_event_wait = false;

   for (uint32_t j = 0; j < submit->command_buffer_count; ++j) {
      struct panvk_cmd_buffer *cmdbuf =
         container_of(submit->command_buffers[j], struct panvk_cmd_buffer, vk);

      list_for_each_entry(struct panvk_batch, batch, &cmdbuf->batches, node) {
         uint32_t batch_jobs = (batch->vtc_jc.first_job ? 1 : 0) +
                               (batch->frag_jc.first_job ? 1 : 0);
         if (batch_jobs > 0) {
            total_jobs += batch_jobs;
            has_trailing_event_wait = false;
         } else {
            util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op,
                                  op) {
               if (op->type == PANVK_EVENT_OP_WAIT) {
                  has_trailing_event_wait = true;
                  break;
               }
            }
         }
      }
   }

   bool attach_signals_to_last_job =
      total_jobs > 0 && !has_trailing_event_wait;
   uint32_t last_job_idx = total_jobs > 0 ? total_jobs - 1 : 0;
   uint32_t job_idx = 0;
   bool waits_consumed = false;
   bool signals_emitted = false;
   VkResult result;

   for (uint32_t j = 0; j < submit->command_buffer_count; ++j) {
      struct panvk_cmd_buffer *cmdbuf =
         container_of(submit->command_buffers[j], struct panvk_cmd_buffer, vk);

      list_for_each_entry(struct panvk_batch, batch, &cmdbuf->batches, node) {
         if (!batch->vtc_jc.first_job && !batch->frag_jc.first_job) {
            bool has_event_wait = false;
            bool has_event_set = false;

            util_dynarray_foreach(&batch->event_ops, struct panvk_cmd_event_op,
                                  op) {
               if (op->type == PANVK_EVENT_OP_WAIT)
                  has_event_wait = true;
               else if (op->type == PANVK_EVENT_OP_SET)
                  has_event_set = true;
            }

            if (has_event_wait ||
                (has_event_set && !waits_consumed && submit->wait_count > 0)) {
               result = panvk_queue_merge_waits_into_sync(
                  queue, waits_consumed ? NULL : submit->waits,
                  waits_consumed ? 0 : submit->wait_count, batch);
               if (result != VK_SUCCESS)
                  return result;
               waits_consumed = true;
            }

            panvk_signal_event_syncobjs(queue, batch);
            continue;
         }

         unsigned max_bos = panvk_batch_max_bos(cmdbuf, batch);
         STACK_ARRAY(uint32_t, bos, max_bos);
         unsigned nr_bos =
            panvk_batch_collect_bos(dev, cmdbuf, batch, bos, max_bos);

         result = panvk_queue_submit_batch_v2(
            queue, cmdbuf, batch, bos, nr_bos,
            waits_consumed ? NULL : submit->waits,
            waits_consumed ? 0 : submit->wait_count,
            attach_signals_to_last_job ? submit->signals : NULL,
            attach_signals_to_last_job ? submit->signal_count : 0, &job_idx,
            last_job_idx);
         STACK_ARRAY_FINISH(bos);
         if (result != VK_SUCCESS)
            return result;

         waits_consumed = true;
         if (attach_signals_to_last_job && job_idx == total_jobs)
            signals_emitted = true;

         panvk_signal_event_syncobjs(queue, batch);
      }
   }

   if (!waits_consumed && submit->wait_count > 0) {
      result = panvk_queue_merge_waits_into_sync(queue, submit->waits,
                                                 submit->wait_count, NULL);
      if (result != VK_SUCCESS)
         return result;
   }

   if (!signals_emitted && submit->signal_count > 0) {
      result = panvk_queue_transfer_signals(queue, submit->signals,
                                            submit->signal_count);
      if (result != VK_SUCCESS)
         return result;
   }

   return VK_SUCCESS;
}

VkResult
panvk_per_arch(gpu_queue_submit)(struct vk_queue *vk_queue, struct vk_queue_submit *submit)
{
   struct panvk_gpu_queue *queue = container_of(vk_queue, struct panvk_gpu_queue, vk);
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);

   if (panvk_jm_use_submit2(dev))
      return panvk_queue_submit_v2(queue, submit);

   unsigned nr_semaphores = submit->wait_count + 1;
   uint32_t semaphores[nr_semaphores];

   semaphores[0] = queue->sync;
   for (unsigned i = 0; i < submit->wait_count; i++) {
      assert(vk_sync_type_is_drm_syncobj(submit->waits[i].sync->type));
      struct vk_drm_syncobj *syncobj =
         vk_sync_as_drm_syncobj(submit->waits[i].sync);

      semaphores[i + 1] = syncobj->syncobj;
   }

   for (uint32_t j = 0; j < submit->command_buffer_count; ++j) {
      struct panvk_cmd_buffer *cmdbuf =
         container_of(submit->command_buffers[j], struct panvk_cmd_buffer, vk);

      list_for_each_entry(struct panvk_batch, batch, &cmdbuf->batches, node) {
         /* FIXME: should be done at the batch level */
         unsigned max_bos = panvk_batch_max_bos(cmdbuf, batch);
         uint32_t bos[max_bos];
         unsigned nr_bos =
            panvk_batch_collect_bos(dev, cmdbuf, batch, bos, max_bos);

         unsigned nr_in_fences = 0;
         unsigned max_wait_event_syncobjs = util_dynarray_num_elements(
            &batch->event_ops, struct panvk_cmd_event_op);
         uint32_t in_fences[nr_semaphores + max_wait_event_syncobjs];
         memcpy(in_fences, semaphores, nr_semaphores * sizeof(*in_fences));
         nr_in_fences += nr_semaphores;

         panvk_add_wait_event_syncobjs(batch, in_fences, &nr_in_fences);

         panvk_queue_submit_batch(queue, cmdbuf, batch, bos, nr_bos, in_fences,
                                  nr_in_fences);

         panvk_signal_event_syncobjs(queue, batch);
      }
   }

   /* Transfer the out fence to signal semaphores */
   for (unsigned i = 0; i < submit->signal_count; i++) {
      assert(vk_sync_type_is_drm_syncobj(submit->signals[i].sync->type));
      struct vk_drm_syncobj *syncobj =
         vk_sync_as_drm_syncobj(submit->signals[i].sync);

      panvk_queue_transfer_sync(queue, syncobj->syncobj);
   }

   return VK_SUCCESS;
}

VkResult
panvk_per_arch(create_gpu_queue)(struct panvk_device *device,
                                 const VkDeviceQueueCreateInfo *create_info,
                                 uint32_t queue_idx,
                                 struct vk_queue **out_queue)
{
   ASSERTED const VkDeviceQueueGlobalPriorityCreateInfoKHR *priority_info =
      vk_find_struct_const(create_info->pNext,
                           DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO_KHR);
   ASSERTED const VkQueueGlobalPriorityKHR priority =
      priority_info ? priority_info->globalPriority
                    : VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR;

   /* XXX: Panfrost kernel module doesn't support priorities so far */
   assert(priority == VK_QUEUE_GLOBAL_PRIORITY_MEDIUM_KHR);

   struct panvk_gpu_queue *queue = vk_zalloc(&device->vk.alloc, sizeof(*queue), 8,
                                         VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!queue)
      return panvk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   VkResult result =
      vk_queue_init(&queue->vk, &device->vk, create_info, queue_idx);
   if (result != VK_SUCCESS)
      goto err_free_queue;

   int ret = pan_kmod_sync_create(device->kmod.dev, DRM_SYNCOBJ_CREATE_SIGNALED,
                                  &queue->sync);
   if (ret) {
      result = panvk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
      goto err_finish_queue;
   }

   queue->vk.driver_submit = panvk_per_arch(gpu_queue_submit);
   *out_queue = &queue->vk;
   return VK_SUCCESS;

err_finish_queue:
   vk_queue_finish(&queue->vk);

err_free_queue:
   vk_free(&device->vk.alloc, queue);
   return result;
}

void panvk_per_arch(destroy_gpu_queue)(struct vk_queue *vk_queue)
{
   struct panvk_gpu_queue *queue = container_of(vk_queue, struct panvk_gpu_queue, vk);
   struct panvk_device *dev = to_panvk_device(vk_queue->base.device);

   vk_queue_finish(&queue->vk);
   pan_kmod_sync_destroy(dev->kmod.dev, queue->sync);
   vk_free(&dev->vk.alloc, queue);
}

VkResult
panvk_per_arch(gpu_queue_check_status)(struct vk_queue *vk_queue)
{
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_per_arch(QueueWaitIdle)(VkQueue _queue)
{
   VK_FROM_HANDLE(panvk_gpu_queue, queue, _queue);
   struct panvk_device *dev = to_panvk_device(queue->vk.base.device);

   if (vk_device_is_lost(&dev->vk)) {
      /* Check printf buffer one more time before exiting */
      u_printf_with_ctx(stdout, &dev->printf.ctx);
      return VK_ERROR_DEVICE_LOST;
   }

   if (queue->vk.submit.mode == VK_QUEUE_SUBMIT_MODE_THREADED) {
      VkResult result = vk_common_QueueWaitIdle(_queue);
      if (result == VK_ERROR_DEVICE_LOST)
         u_printf_with_ctx(stdout, &dev->printf.ctx);
      return result;
   }

   ASSERTED int ret = pan_kmod_sync_wait(dev->kmod.dev, &queue->sync, 1,
                                         INT64_MAX,
                                         DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL);
   assert(!ret);

   return VK_SUCCESS;
}
