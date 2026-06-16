/*
 * Copyright © 2023 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#include "xe/anv_device.h"
#include "anv_private.h"
#include "vk_debug_utils.h"
#include "vk_common_entrypoints.h"
#include "vk_enum_to_str.h"

#include "drm-uapi/gpu_scheduler.h"
#include "drm-uapi/xe_drm.h"

#include "common/xe/intel_device_query.h"
#include "common/xe/intel_queue.h"
#include "common/intel_engine.h"
#include "common/xe/intel_gem.h"
#include "decoder/intel_decoder.h"
#include "util/os_time.h"
#include "util/u_dynarray.h"

bool anv_xe_device_destroy_vm(struct anv_device *device)
{
   struct drm_xe_vm_destroy destroy = {
      .vm_id = device->vm_id,
   };

   intel_bind_timeline_finish(&device->bind_timeline, device->fd);

   return intel_ioctl(device->fd, DRM_IOCTL_XE_VM_DESTROY, &destroy) == 0;
}

VkResult anv_xe_device_setup_vm(struct anv_device *device)
{
   struct drm_xe_vm_create create = {
      .flags = device->physical->has_scratch_page ?
         DRM_XE_VM_CREATE_FLAG_SCRATCH_PAGE : 0
   };
   if (intel_ioctl(device->fd, DRM_IOCTL_XE_VM_CREATE, &create) != 0)
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED,
                       "vm creation failed");

   device->vm_id = create.vm_id;

   if (!intel_bind_timeline_init(&device->bind_timeline, device->fd)) {
      anv_xe_device_destroy_vm(device);
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED,
                       "intel_bind_timeline_init failed");
   }

   device->protected_session_id = DRM_XE_PXP_HWDRM_DEFAULT_SESSION;

   return VK_SUCCESS;
}

static VkQueueGlobalPriority
drm_sched_priority_to_vk_priority(enum drm_sched_priority drm_sched_priority)
{
   switch (drm_sched_priority) {
   case DRM_SCHED_PRIORITY_MIN:
      return VK_QUEUE_GLOBAL_PRIORITY_LOW;
   case DRM_SCHED_PRIORITY_NORMAL:
      return VK_QUEUE_GLOBAL_PRIORITY_MEDIUM;
   case DRM_SCHED_PRIORITY_HIGH:
      return VK_QUEUE_GLOBAL_PRIORITY_HIGH;
   default:
      UNREACHABLE("Invalid drm_sched_priority");
      return VK_QUEUE_GLOBAL_PRIORITY_LOW;
   }
}

VkResult
anv_xe_physical_device_get_parameters(struct anv_physical_device *device)
{
   struct drm_xe_query_config *config;

   config = xe_device_query_alloc_fetch(device->local_fd, DRM_XE_DEVICE_QUERY_CONFIG, NULL);
   if (!config)
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED,
                       "unable to query device config");

   device->has_vm_control = true;
   device->max_context_priority =
         drm_sched_priority_to_vk_priority(config->info[DRM_XE_QUERY_CONFIG_MAX_EXEC_QUEUE_PRIORITY]);

   free(config);
   return VK_SUCCESS;
}

VkResult
anv_xe_physical_device_init_memory_types(struct anv_physical_device *device)
{
   if (anv_physical_device_has_vram(device)) {
      if (device->info.ver >= 20) {
         device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
            .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            .heapIndex = 0,
            .compressed = true,
         };
      }
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
      };
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
      };
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         /* This memory type either comes from heaps[0] if there is only
          * mappable vram region, or from heaps[2] if there is both mappable &
          * non-mappable vram regions.
          */
         .heapIndex = device->vram_non_mappable.size > 0 ? 2 : 0,
      };
   } else if (device->info.has_llc) {
      /* Big core GPUs share LLC with the CPU and thus one memory type can be
       * both cached and coherent at the same time.
       *
       * But some game engines can't handle single type well
       * https://gitlab.freedesktop.org/mesa/mesa/-/issues/7360#note_1719438
       *
       * TODO: But with current UAPI we can't change the mmap mode in Xe, so
       * here only supporting two memory types.
       */
      device->memory.type_count = 2;
      device->memory.types[0] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
      };
      device->memory.types[1] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
      };
   } else {
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .compressed = device->info.ver >= 20,
      };
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
      };
      device->memory.types[device->memory.type_count++] = (struct anv_memory_type) {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
      };
   }
   return VK_SUCCESS;
}

/* Snapshot capture called at submit time.
 * Takes one atomic refcount bump per BO and stores the GPU address
 */
void
anv_xe_snapshot_submit(struct anv_queue *queue,
                        uint32_t cmd_buffer_count,
                        struct anv_cmd_buffer **cmd_buffers)
{
   struct anv_device *device = queue->device;

   if (!device->vk.enabled_features.deviceFaultVendorBinaryEXT)
      return;

   struct anv_xe_submit_snapshot *snap = &queue->last_submit_snapshot;

   /* Release previous snapshot. */
   anv_xe_submit_snapshot_reset(device, snap);
   snap->cmd_buffer = NULL;

   /* Count total BBOs across all cmd buffers. */
   uint32_t total = 0;
   for (uint32_t c = 0; c < cmd_buffer_count; c++)
      total += u_vector_length(&cmd_buffers[c]->seen_bbos);
   if (total == 0)
      return;

   snap->entries = malloc(total * sizeof(*snap->entries));
   if (!snap->entries)
      return;

   for (uint32_t c = 0; c < cmd_buffer_count; c++) {
      struct anv_batch_bo **bbo;
      u_vector_foreach(bbo, &cmd_buffers[c]->seen_bbos) {
         anv_bo_ref((*bbo)->bo);
         snap->entries[snap->count].bo   = (*bbo)->bo;
         snap->entries[snap->count].addr = (*bbo)->bo->offset & (~0ull >> 16);
         snap->count++;
      }
   }

   /* Use the same address xe_queue_exec_locked passes as exec.address:
    * list_first_entry on batch_bos gives the first BBO the command buffer
    * allocated (i.e. the real batch entry point), which is what the GPU
    * actually starts executing.
    */
   struct anv_batch_bo *root_bbo =
      list_first_entry(&cmd_buffers[0]->batch_bos, struct anv_batch_bo, link);
   snap->batch_addr = root_bbo->bo->offset & (~0ull >> 16);

   /* Save a weak ref to the first cmd_buffer for pipeline state extraction in
    * the hang decoder.
    */
   snap->cmd_buffer = cmd_buffers[0];
}

/* get_bo callback for the hang decoder: checks snapshot BOs first, then
 * falls back to device state pools (shader heap, dynamic state, etc.).
 */
static struct intel_batch_decode_bo
hang_snapshot_get_bo(void *userdata, bool ppgtt, uint64_t address)
{
   struct anv_queue *queue   = userdata;
   struct anv_device *device = queue->device;
   struct anv_xe_submit_snapshot *snap = &queue->last_submit_snapshot;

   assert(ppgtt);

   for (uint32_t i = 0; i < snap->count; i++) {
      struct anv_bo *bo    = snap->entries[i].bo;
      uint64_t      base   = snap->entries[i].addr;

      if (address >= base && address < base + bo->size) {
         return (struct intel_batch_decode_bo) {
            .addr = base,
            .size = bo->size,
            .map  = bo->map,
         };
      }
   }

   return anv_decode_get_bo_from_pools(device, address);
}

/* Dump queue and engine metadata for the hung queue. */
static void
anv_xe_dump_queue_info(struct anv_queue *queue, FILE *f)
{
   const struct anv_queue_family *family = queue->family;

   fprintf(f, "Xe engine class: %s\n",
           intel_engines_class_to_string(family->engine_class));
   fprintf(f, "Queue index in family: %u\n", queue->vk.index_in_family);
   fprintf(f, "exec_queue_id: %u\n", queue->exec_queue_id);
   if (queue->companion_rcs_id != 0)
      fprintf(f, "companion_rcs_id: %u\n", queue->companion_rcs_id);
}

/* Dump bound pipeline / shader state from the hung command buffer.
 * For each shader stage bound at the time of the hang, prints the kernel
 * start VA, allocation size, GRF count, scratch/shared memory, valid SIMD
 * widths (compute), and source hash.
 */
static void
anv_xe_dump_pipeline(struct anv_device *device,
                     struct anv_cmd_buffer *cmd_buffer, FILE *f)
{
   if (!cmd_buffer) {
      fprintf(f, "(no command buffer — pipeline state unavailable)\n");
      return;
   }

   const uint64_t heap_base = device->physical->va.shader_heap.addr;

   /* Compute shader */
   const struct anv_shader *cs = cmd_buffer->state.compute.shader;
   if (cs && cs->prog_data) {
      const struct brw_cs_prog_data *cs_pd =
         (const struct brw_cs_prog_data *)cs->prog_data;

      fprintf(f, "\n--- Compute shader ---\n");
      fprintf(f, "  Kernel VA:    0x%016" PRIx64 "\n",
              heap_base + cs->kernel.offset);
      fprintf(f, "  Kernel size:  0x%" PRIx64 " bytes\n",
              cs->kernel.alloc_size);
      fprintf(f, "  Local size:   %ux%ux%u threads\n",
              cs_pd->local_size[0],
              cs_pd->local_size[1],
              cs_pd->local_size[2]);

      fprintf(f, "  SIMD widths: ");
      static const unsigned simd_widths[] = { 8, 16, 32 };
      bool first = true;
      for (int i = 0; i < 3; i++) {
         if (cs_pd->prog_mask & (1u << i)) {
            fprintf(f, "%s%u", first ? "" : "/", simd_widths[i]);
            first = false;
         }
      }
      fprintf(f, "\n");

      fprintf(f, "  GRFs used:    %u\n", cs->prog_data->grf_used);
      if (cs->prog_data->total_scratch)
         fprintf(f, "  Scratch:      %u bytes/thread\n",
                 cs->prog_data->total_scratch);
      if (cs->prog_data->total_shared)
         fprintf(f, "  Shared mem:   %u bytes\n",
                 cs->prog_data->total_shared);
      fprintf(f, "  Source hash:  0x%08" PRIx64 "\n", cs->prog_data->source_hash);
   }

   /* Graphics shaders */
   const struct anv_cmd_graphics_state *gfx = &cmd_buffer->state.gfx;
   if (gfx->active_stages) {
      fprintf(f, "\n--- Graphics shaders ---\n");
      for (uint32_t s = 0; s < ANV_GRAPHICS_SHADER_STAGE_COUNT; s++) {
         if (!(gfx->active_stages & mesa_to_vk_shader_stage(s)))
            continue;
         const struct anv_shader *sh = gfx->shaders[s];
         if (!sh || !sh->prog_data)
            continue;
         fprintf(f, "  [%-8s] kernel=0x%016" PRIx64
                 "  size=0x%06" PRIx64
                 "  GRFs=%u  scratch=%u bytes/thread"
                 "  src_hash=0x%08" PRIx64 "\n",
                 _mesa_shader_stage_to_string(s),
                 heap_base + sh->kernel.offset,
                 sh->kernel.alloc_size,
                 sh->prog_data->grf_used,
                 sh->prog_data->total_scratch,
                 sh->prog_data->source_hash);
      }
   }

   if (!cs && !gfx->active_stages)
      fprintf(f, "(no pipeline was bound at the time of the hang)\n");
}

/* Dump application and engine identification from VkApplicationInfo. */
static void
anv_xe_dump_app_info(struct anv_device *device, FILE *f)
{
   const struct vk_app_info *app =
      &device->physical->instance->vk.app_info;

   fprintf(f, "Application name:    %s\n",
           app->app_name ? app->app_name : "(none)");
   fprintf(f, "Application version: %u\n", app->app_version);
   fprintf(f, "Engine name:         %s\n",
           app->engine_name ? app->engine_name : "(none)");
   fprintf(f, "Engine version:      %u\n", app->engine_version);
   fprintf(f, "API version:         %u.%u.%u\n",
           VK_VERSION_MAJOR(app->api_version),
           VK_VERSION_MINOR(app->api_version),
           VK_VERSION_PATCH(app->api_version));
}

/* Query and dump any VM page faults that were recorded by the KMD for this
 * VM at the time of the hang.  The buffer is allocated by the ioctl and freed
 * here after printing.
 */
static void
anv_xe_dump_vm_faults(struct anv_device *device, FILE *f)
{
   struct intel_pagefault_buffer *faults =
      anv_xe_device_alloc_get_vm_faults(device);

   if (!faults) {
      fprintf(f, "(no VM faults recorded or query unsupported)\n");
      return;
   }

   if (faults->size == 0) {
      fprintf(f, "(no VM faults)\n");
      free(faults);
      return;
   }

   for (unsigned i = 0; i < faults->size; i++) {
      fprintf(f,
              "[%u] addr=0x%016" PRIx64
              " page_size=0x%04x"
              " access=%s type=%s level=%s\n",
              i,
              faults->items[i].address,
              faults->items[i].precision,
              intel_pagefault_access_to_string(faults->items[i].access),
              intel_pagefault_type_to_string(faults->items[i].type),
              intel_pagefault_level_to_string(faults->items[i].level));
   }

   free(faults);
}

/* Dump the full VA bind/unbind history from the address binding tracker. */
static void
anv_xe_dump_bo_history(struct anv_device *device, FILE *f)
{
   struct anv_address_binding_tracker *tracker = device->addr_binding_tracker;

   if (!tracker) {
      fprintf(f, "(address binding tracker not enabled)\n");
      return;
   }

   simple_mtx_lock(&tracker->mtx);
   util_dynarray_foreach(&tracker->reports,
                         struct anv_address_binding_report, report) {
      fprintf(f,
              "timestamp=%" PRIu64
              " VA=0x%016" PRIx64 "-0x%016" PRIx64
              " %s object_type=%s handle=0x%" PRIx64 "\n",
              report->timestamp,
              report->va, report->va + report->size,
              (report->binding_type ==
               VK_DEVICE_ADDRESS_BINDING_TYPE_BIND_EXT) ? "bind" : "unbind",
              vk_ObjectType_to_str(report->object_type),
              report->object_handle);
   }
   simple_mtx_unlock(&tracker->mtx);
}

/* Decode the last submitted batch on a queue ban and store the output in
 * device->gpu_hang_report for retrieval via vkGetDeviceFaultInfoEXT.
 */
static void
anv_xe_decode_hang_snapshot(struct anv_device *device, struct anv_queue *queue)
{
   if (!device->vk.enabled_features.deviceFaultVendorBinaryEXT)
      return;

   struct anv_xe_submit_snapshot *snap = &queue->last_submit_snapshot;

   if (snap->count == 0 || snap->batch_addr == 0)
      return;

   /* Find the BO that contains batch_addr to get the CPU-mapped pointer. */
   void    *batch_map  = NULL;
   uint32_t batch_size = 0;
   for (uint32_t i = 0; i < snap->count; i++) {
      uint64_t base  = snap->entries[i].addr;
      struct anv_bo *bo = snap->entries[i].bo;

      if (snap->batch_addr >= base && snap->batch_addr < base + bo->size) {
         batch_map  = (uint8_t *)bo->map + (snap->batch_addr - base);
         batch_size = (uint32_t)(bo->size  - (snap->batch_addr - base));
         break;
      }
   }
   if (!batch_map)
      return;

   /* Capture the batch decode output into memory so it can be returned as the
    * vendor binary in vkGetDeviceFaultInfoEXT (via device->gpu_hang_report).
    */
   char   *report_ptr  = NULL;
   size_t  report_size = 0;
   FILE   *f = open_memstream(&report_ptr, &report_size);
   if (!f)
      return;

   struct intel_batch_decode_ctx decoder;
   intel_batch_decode_ctx_init_gen(&decoder,
                                    device->info,
                                    f,
                                    INTEL_BATCH_DECODE_DEFAULT_FLAGS,
                                    NULL,
                                    hang_snapshot_get_bo,
                                    NULL,
                                    queue);

   decoder.dynamic_base     = device->physical->va.dynamic_state_pool.addr;
   decoder.surface_base     = device->physical->va.internal_surface_state_pool.addr;
   decoder.instruction_base = device->physical->va.shader_heap.addr;

   device->cmd_buffer_being_decoded = NULL;
   intel_print_batch(&decoder, batch_map, batch_size, snap->batch_addr,
                     false);

   intel_batch_decode_ctx_finish(&decoder);

   fprintf(f, "\n========== Queue and pipeline state ==========\n");
   anv_xe_dump_queue_info(queue, f);
   anv_xe_dump_pipeline(device, snap->cmd_buffer, f);

   fprintf(f, "\n========== Application info ==========\n");
   anv_xe_dump_app_info(device, f);

   fprintf(f, "\n========== VM page faults ==========\n");
   anv_xe_dump_vm_faults(device, f);

   fprintf(f, "\n========== BO history ==========\n");
   anv_xe_dump_bo_history(device, f);

   fclose(f);

   /* Assemble into device->gpu_hang_report (replaces any previous report). */
   ralloc_free(device->gpu_hang_report);
   device->gpu_hang_report =
      ralloc_strdup(NULL, "========== ANV/Xe GPU hang report ==========\n\n");
   if (report_size > 0 && report_ptr)
      ralloc_asprintf_append(&device->gpu_hang_report,
                             "Batch buffer decode for hung command buffer:\n\n%.*s",
                             (int)report_size, report_ptr);
   free(report_ptr);

   fprintf(stderr, "anv: GPU hang snapshot decoded (%zu bytes in vendor binary).\n",
           report_size);
}

static VkResult
anv_xe_get_device_status(struct anv_device *device,
                         struct anv_queue *queue,
                         uint32_t exec_queue_id)
{
   struct drm_xe_exec_queue_get_property exec_queue_get_property = {
      .exec_queue_id = exec_queue_id,
      .property = DRM_XE_EXEC_QUEUE_GET_PROPERTY_BAN,
   };
   int ret = intel_ioctl(device->fd, DRM_IOCTL_XE_EXEC_QUEUE_GET_PROPERTY,
                         &exec_queue_get_property);
   if (ret == -1)
      return anv_queue_set_lost(queue, errno, "exec_queue_get_property failed: %m");

   if (exec_queue_get_property.value) {
      /* Queue was banned, decode the last submitted batch before marking the device lost */
      anv_xe_decode_hang_snapshot(device, queue);
      return anv_queue_set_lost(queue, ECANCELED, "One or more queues banned");
   }

   return VK_SUCCESS;
}

VkResult
anv_xe_device_check_status(struct vk_device *vk_device)
{
   struct anv_device *device = container_of(vk_device, struct anv_device, vk);
   VkResult result = VK_SUCCESS;

   for (uint32_t i = 0; i < device->queue_count; i++) {
      result = anv_xe_get_device_status(device,
                                        &device->queues[i],
                                        device->queues[i].exec_queue_id);
      if (result != VK_SUCCESS)
         goto done;

      if (device->queues[i].companion_rcs_id != 0) {
         result = anv_xe_get_device_status(device,
                                           &device->queues[i],
                                           device->queues[i].companion_rcs_id);
         if (result != VK_SUCCESS)
            goto done;
      }
   }

 done:
   if (anv_needs_printf_buffer()) {
      VkResult print_result =
         vk_check_printf_status(vk_device, &device->printf);
      /* Report the device error if there is one, only report the printf error
       * if no device error.
       */
      result = result != VK_SUCCESS ? result : print_result;
   }

   return result;
}

struct intel_pagefault_buffer *
anv_xe_device_alloc_get_vm_faults(struct anv_device *device)
{
   return xe_gem_alloc_get_vm_faults(device->fd, device->vm_id);
}

/* Address binding tracker
 * Registers an internal VkDebugUtilsMessengerEXT that records every
 * VK_EXT_device_address_binding_report event into a dynarray.  The stored
 * history is then included in the GPU hang report.
 */
static VkBool32 VKAPI_PTR
anv_xe_address_binding_callback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                VkDebugUtilsMessageTypeFlagsEXT types,
                                const VkDebugUtilsMessengerCallbackDataEXT *cb_data,
                                void *userdata)
{
   struct anv_address_binding_tracker *tracker = userdata;
   const VkDeviceAddressBindingCallbackDataEXT *data;

   if (!cb_data)
      return VK_FALSE;

   data = vk_find_struct_const(cb_data->pNext,
                               DEVICE_ADDRESS_BINDING_CALLBACK_DATA_EXT);
   if (!data)
      return VK_FALSE;

   simple_mtx_lock(&tracker->mtx);

   for (uint32_t i = 0; i < cb_data->objectCount; i++) {
      struct anv_address_binding_report report = {
         .timestamp     = os_time_get_nano(),
         .va            = data->baseAddress & ((1ull << 48) - 1),
         .size          = data->size,
         .flags         = data->flags,
         .binding_type  = data->bindingType,
         .object_handle = cb_data->pObjects[i].objectHandle,
         .object_type   = cb_data->pObjects[i].objectType,
      };
      util_dynarray_append_typed(&tracker->reports,
                                 struct anv_address_binding_report, report);
   }

   simple_mtx_unlock(&tracker->mtx);
   return VK_FALSE;
}

bool
anv_xe_init_address_binding_tracker(struct anv_device *device)
{
   struct anv_instance *instance = device->physical->instance;

   device->addr_binding_tracker =
      calloc(1, sizeof(*device->addr_binding_tracker));
   if (!device->addr_binding_tracker)
      return false;

   simple_mtx_init(&device->addr_binding_tracker->mtx, mtx_plain);
   util_dynarray_init(&device->addr_binding_tracker->reports, NULL);

   VkDebugUtilsMessengerCreateInfoEXT create_info = {
      .sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
      .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT,
      .messageType     = VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT,
      .pfnUserCallback = anv_xe_address_binding_callback,
      .pUserData       = device->addr_binding_tracker,
   };

   VkResult result =
      vk_common_CreateDebugUtilsMessengerEXT(anv_instance_to_handle(instance),
                                             &create_info, NULL,
                                             &device->addr_binding_tracker->messenger);
   if (result != VK_SUCCESS) {
      util_dynarray_fini(&device->addr_binding_tracker->reports);
      simple_mtx_destroy(&device->addr_binding_tracker->mtx);
      free(device->addr_binding_tracker);
      device->addr_binding_tracker = NULL;
      return false;
   }

   return true;
}

void
anv_xe_finish_address_binding_tracker(struct anv_device *device)
{
   struct anv_instance *instance = device->physical->instance;
   struct anv_address_binding_tracker *tracker = device->addr_binding_tracker;

   vk_common_DestroyDebugUtilsMessengerEXT(anv_instance_to_handle(instance),
                                           tracker->messenger, NULL);
   util_dynarray_fini(&tracker->reports);
   simple_mtx_destroy(&tracker->mtx);
   free(tracker);
   device->addr_binding_tracker = NULL;
}
