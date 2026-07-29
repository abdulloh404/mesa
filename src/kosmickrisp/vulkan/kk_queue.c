/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "kk_queue.h"
#include "kk_buffer.h"
#include "kk_cmd_buffer.h"
#include "kk_device.h"
#include "kk_physical_device.h"
#include "kk_sync.h"

#include "kosmickrisp/bridge/mtl_bridge.h"
#include "kosmickrisp/bridge/vk_to_mtl_map.h"

#include "vk_cmd_queue.h"

struct kk_commit_feedback {
   struct kk_queue *queue;
   struct util_dynarray command_retired_buffers;
   struct util_dynarray deferred_retired_buffers;
};

static void
commit_callback(struct mtl_feedback_data *data)
{
   struct kk_commit_feedback *feedback = data->user_data;
   struct kk_queue *queue = feedback->queue;
   struct kk_device *dev = kk_queue_device(queue);

   if (data->error != MTL_COMMAND_QUEUE_ERROR_NONE) {
      vk_device_set_lost(
         &dev->vk, "Command queue error: %s, with message \"%s\"",
         mtl_command_queue_error_to_string(data->error), data->error_message);
   }

   kk_device_release_retired_buffers(dev, &feedback->command_retired_buffers);
   kk_device_release_retired_buffers(dev, &feedback->deferred_retired_buffers);
   util_dynarray_fini(&feedback->command_retired_buffers);
   util_dynarray_fini(&feedback->deferred_retired_buffers);

   mtx_lock(&queue->feedback_lock);
   assert(queue->pending_feedback_count > 0);
   queue->pending_feedback_count--;
   cnd_broadcast(&queue->feedback_cond);
   mtx_unlock(&queue->feedback_lock);

   free(feedback);
}

static void
rerecord_cmd_buffer(struct kk_cmd_buffer *cmd)
{
   struct kk_device *dev = kk_cmd_buffer_device(cmd);
   kk_reset_cmd_buffer_internal(cmd);

   vk_cmd_queue_execute(&cmd->vk.cmd_queue, kk_cmd_buffer_to_handle(cmd),
                        &dev->vk.dispatch_table);

   cs_end(cmd);
   cs_end(cmd);

   /* Need to ensure the new buffers allocated at record are resident. */
   kk_device_make_resources_resident(dev);
}

static VkResult
kk_queue_commit_cmd_buffer(struct kk_queue *queue, struct kk_device *dev,
                           struct kk_cmd_buffer *cmd_buffer,
                           mtl_command_buffer **cmds, uint32_t count)
{
   mtl_commit_options *options = mtl_new_commit_options();
   struct kk_commit_feedback *feedback = calloc(1, sizeof(*feedback));
   if (!options || !feedback) {
      mtl_release(options);
      free(feedback);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   feedback->queue = queue;
   feedback->command_retired_buffers = cmd_buffer->retired_buffers;
   cmd_buffer->retired_buffers = UTIL_DYNARRAY_INIT;
   kk_device_take_deferred_retired_buffers(dev,
                                           &feedback->deferred_retired_buffers);

   mtx_lock(&queue->feedback_lock);
   queue->pending_feedback_count++;
   mtx_unlock(&queue->feedback_lock);

   mtl_commit_options_add_feedback_handler(options, commit_callback, feedback);
   mtl_command_queue_commit(queue->mtl_handle, cmds, count, options);
   mtl_release(options);

   return VK_SUCCESS;
}

static VkResult
kk_queue_submit(struct vk_queue *vk_queue, struct vk_queue_submit *submit)
{
   struct kk_queue *queue = container_of(vk_queue, struct kk_queue, vk);
   struct kk_device *dev = kk_queue_device(queue);

   if (vk_queue_is_lost(&queue->vk))
      return VK_ERROR_DEVICE_LOST;

   for (struct vk_sync_wait *wait = submit->waits,
                            *end = submit->waits + submit->wait_count;
        wait != end; ++wait) {
      struct kk_sync_timeline *sync =
         container_of(wait->sync, struct kk_sync_timeline, base);
      mtl_wait_for_event(queue->mtl_handle, sync->mtl_handle, wait->wait_value);
   }

   /* Ensure any changes to residency are propagated before we submit any
    * work. All resources should have been allocated before submission.
    * Otherwise, users are playing with fire. */
   kk_device_make_resources_resident(dev);

   VkResult result = VK_SUCCESS;

   for (uint32_t i = 0; i < submit->command_buffer_count; ++i) {
      struct kk_cmd_buffer *cmd_buffer =
         container_of(submit->command_buffers[i], struct kk_cmd_buffer, vk);

      /* Submitted command buffers require re-recording since Metal does not
       * support multiple submissions. */
      if (cmd_buffer->submitted)
         rerecord_cmd_buffer(cmd_buffer);

      mtl_command_buffer **cmds =
         util_dynarray_begin(&cmd_buffer->submit_cmd_bufs);
      uint32_t count = util_dynarray_num_elements(&cmd_buffer->submit_cmd_bufs,
                                                  mtl_command_buffer *);

      if (cmd_buffer->drawable) {
         mtl_command_queue_wait_for_drawable(queue->mtl_handle,
                                             cmd_buffer->drawable);
      }

      /* Metal complains with empty submissions. Once a commit has failed we
       * stop committing, but the loop still has to run to completion so every
       * drawable gets signalled and every semaphore below is signalled. */
      if (count > 0u && result == VK_SUCCESS) {
         result =
            kk_queue_commit_cmd_buffer(queue, dev, cmd_buffer, cmds, count);
      }

      if (count == 0u || result != VK_SUCCESS) {
         /* There is no Metal completion callback for a submission we did not
          * commit. Preserve any retired generation until a later real
          * submission. */
         kk_device_defer_retired_buffers(dev, &cmd_buffer->retired_buffers);
      }

      cmd_buffer->submitted = true;

      if (cmd_buffer->drawable) {
         mtl_command_queue_signal_drawable(queue->mtl_handle,
                                           cmd_buffer->drawable);
         cmd_buffer->drawable = NULL;
      }
   }

   /* Signal unconditionally: dropping the signals on a failed submission would
    * leave fences and timeline semaphores waiting forever instead of letting
    * the application observe the error. */
   for (uint32_t i = 0u; i < submit->signal_count; ++i) {
      struct vk_sync_signal *signal = &submit->signals[i];
      struct kk_sync_timeline *sync =
         container_of(signal->sync, struct kk_sync_timeline, base);
      mtl_signal_event(queue->mtl_handle, sync->mtl_handle,
                       signal->signal_value);
   }

   if (result != VK_SUCCESS)
      return vk_device_set_lost(&dev->vk,
                                "Failed to allocate Metal commit state");

   return VK_SUCCESS;
}

VkResult
kk_queue_init(struct kk_device *dev, struct kk_queue *queue,
              const VkDeviceQueueCreateInfo *pCreateInfo,
              uint32_t index_in_family)
{
   const VkDeviceQueueGlobalPriorityCreateInfo *priority_info =
      vk_find_struct_const(pCreateInfo->pNext,
                           DEVICE_QUEUE_GLOBAL_PRIORITY_CREATE_INFO);
   const VkQueueGlobalPriority global_priority =
      priority_info ? priority_info->globalPriority
                    : VK_QUEUE_GLOBAL_PRIORITY_MEDIUM;

   /* From the Vulkan 1.3.295 spec:
    *
    *    "If the globalPriorityQuery feature is enabled and the requested
    *    global priority is not reported via
    *    VkQueueFamilyGlobalPriorityPropertiesKHR, the driver implementation
    *    must fail the queue creation. In this scenario,
    *    VK_ERROR_INITIALIZATION_FAILED is returned."
    */
   if (dev->vk.enabled_features.globalPriorityQuery &&
       global_priority != VK_QUEUE_GLOBAL_PRIORITY_MEDIUM)
      return VK_ERROR_INITIALIZATION_FAILED;

   if (global_priority > VK_QUEUE_GLOBAL_PRIORITY_MEDIUM)
      return VK_ERROR_NOT_PERMITTED;

   VkResult result;

   result = vk_queue_init(&queue->vk, &dev->vk, pCreateInfo, index_in_family);
   if (result != VK_SUCCESS)
      return result;

   queue->mtl_handle = mtl_new_command_queue(dev->mtl_handle);
   if (!queue->mtl_handle) {
      vk_queue_finish(&queue->vk);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   mtl_command_queue_add_residency_set(queue->mtl_handle,
                                       dev->residency_set.handle);

   if (mtx_init(&queue->feedback_lock, mtx_plain) != thrd_success) {
      mtl_command_queue_remove_residency_set(queue->mtl_handle,
                                             dev->residency_set.handle);
      mtl_release(queue->mtl_handle);
      vk_queue_finish(&queue->vk);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }
   if (cnd_init(&queue->feedback_cond) != thrd_success) {
      mtx_destroy(&queue->feedback_lock);
      mtl_command_queue_remove_residency_set(queue->mtl_handle,
                                             dev->residency_set.handle);
      mtl_release(queue->mtl_handle);
      vk_queue_finish(&queue->vk);
      return VK_ERROR_OUT_OF_HOST_MEMORY;
   }
   queue->pending_feedback_count = 0;

   queue->vk.driver_submit = kk_queue_submit;

   return VK_SUCCESS;
}

void
kk_queue_finish(struct kk_device *dev, struct kk_queue *queue)
{
   mtx_lock(&queue->feedback_lock);
   while (queue->pending_feedback_count > 0)
      cnd_wait(&queue->feedback_cond, &queue->feedback_lock);
   mtx_unlock(&queue->feedback_lock);

   cnd_destroy(&queue->feedback_cond);
   mtx_destroy(&queue->feedback_lock);

   mtl_command_queue_remove_residency_set(queue->mtl_handle,
                                          dev->residency_set.handle);
   mtl_release(queue->mtl_handle);
   vk_queue_finish(&queue->vk);
}
