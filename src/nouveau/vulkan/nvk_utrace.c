/*
 * Copyright 2026 Valve Corp.
 * SPDX-License-Identifier: MIT
 */

#include "util/timespec.h"
#include "util/log.h"

#include "nvk_utrace.h"
#include "nvk_physical_device.h"
#include "nvk_cmd_buffer.h"
#include "nvkmd/nvkmd.h"
#include "cl/nvk_query.h"
#include "nvk_tracepoints.h"
#include "nvk_entrypoints.h"

#include "nv_push_cl9097.h"
#include "nv_push_cl90c0.h"
#include "nv_push_cl90b5.h"

#include "vk_common_entrypoints.h"

void *
nvk_utrace_create_buffer(struct u_trace_context *utrace_ctx, uint64_t size_B)
{
   struct nvk_device *dev =
      container_of(utrace_ctx, struct nvk_device, utrace.utrace_ctx);
   struct nvk_utrace_buf *buf;
   VkResult result;

   buf = vk_zalloc(&dev->vk.alloc, sizeof(*buf), 16,
                   VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (buf == NULL)
      return NULL;

   result = nvk_heap_alloc(dev, &dev->utrace.utrace_heap,
                           size_B, 16,
                           &buf->addr, &buf->map);
   if (result != VK_SUCCESS) {
      vk_free(&dev->vk.alloc, buf);
      return NULL;
   }

   buf->size = size_B;

   return buf;
}

void
nvk_utrace_delete_buffer(struct u_trace_context *utrace_ctx, void *buffer)
{
   struct nvk_device *dev =
      container_of(utrace_ctx, struct nvk_device, utrace.utrace_ctx);
   struct nvk_utrace_buf *buf = buffer;
   nvk_heap_free(dev, &dev->utrace.utrace_heap, buf->addr, buf->size);
   vk_free(&dev->vk.alloc, buffer);
}

static void
nvk_utrace_record_ts(struct u_trace *ut, void *cs, void *timestamps,
                     uint64_t offset_B, uint32_t flags)
{
   struct nvk_cmd_buffer *cmd =
      container_of(ut, struct nvk_cmd_buffer, utrace.ut);
   struct nvk_utrace_buf *buf = timestamps;
   uint64_t ts_ptr = buf->addr + offset_B;

   const bool end = flags & (NVK_UTRACE_TP_FLAG_3D_WFI |
                             NVK_UTRACE_TP_FLAG_COMPUTE_WFI |
                             NVK_UTRACE_TP_FLAG_COPY_WFI);
   if (flags & NVK_UTRACE_TP_FLAG_3D_WFI) {
      struct nv_push *p = nvk_cmd_buffer_push(cmd, 2);
      P_IMMD(p, NV9097, WAIT_FOR_IDLE, 0);
   } else if (flags & NVK_UTRACE_TP_FLAG_COMPUTE_WFI) {
      struct nv_push *p = nvk_cmd_buffer_push(cmd, 2);
      P_IMMD(p, NV90C0, WAIT_FOR_IDLE, 0);
   }

   uint8_t subc = nvk_cmd_buffer_last_subchannel(cmd);
   if (subc == SUBC_NV9097) {
      struct nv_push *p = nvk_cmd_buffer_push(cmd, 7);
      P_IMMD(p, NV9097, FLUSH_PENDING_WRITES, 0);
      P_MTHD(p, NV9097, SET_REPORT_SEMAPHORE_A);
      P_NV9097_SET_REPORT_SEMAPHORE_A(p, ts_ptr >> 32);
      P_NV9097_SET_REPORT_SEMAPHORE_B(p, ts_ptr);
      P_NV9097_SET_REPORT_SEMAPHORE_C(p, 1);
      P_NV9097_SET_REPORT_SEMAPHORE_D(p, {
         .operation = OPERATION_RELEASE,
         .release = RELEASE_AFTER_ALL_PRECEEDING_WRITES_COMPLETE,
         .pipeline_location = end ? PIPELINE_LOCATION_ALL :
                              PIPELINE_LOCATION_NONE,
         .structure_size = STRUCTURE_SIZE_FOUR_WORDS,
         .flush_disable = false,
      });
   } else if (subc == SUBC_NV90C0) {
      struct nv_push *p = nvk_cmd_buffer_push(cmd, 5);
      P_MTHD(p, NV90C0, SET_REPORT_SEMAPHORE_A);
      P_NV90C0_SET_REPORT_SEMAPHORE_A(p, ts_ptr >> 32);
      P_NV90C0_SET_REPORT_SEMAPHORE_B(p, ts_ptr);
      P_NV90C0_SET_REPORT_SEMAPHORE_C(p, 1);
      P_NV90C0_SET_REPORT_SEMAPHORE_D(p, {
         .operation = OPERATION_RELEASE,
         .structure_size = STRUCTURE_SIZE_FOUR_WORDS,
         .flush_disable = false,
      });
   } else {
      assert(subc == SUBC_NV90B5);
      struct nv_push *p = nvk_cmd_buffer_push(cmd, 6);

      P_MTHD(p, NV90B5, SET_SEMAPHORE_A);
      P_NV90B5_SET_SEMAPHORE_A(p, ts_ptr >> 32);
      P_NV90B5_SET_SEMAPHORE_B(p, ts_ptr);
      P_NV90B5_SET_SEMAPHORE_PAYLOAD(p, 1);

      P_IMMD(p, NV90B5, LAUNCH_DMA, {
         .data_transfer_type = DATA_TRANSFER_TYPE_NONE,
         .semaphore_type = SEMAPHORE_TYPE_RELEASE_FOUR_WORD_SEMAPHORE,
         .flush_enable = FLUSH_ENABLE_TRUE,
      });
   }
}

static uint64_t
nvk_utrace_read_ts(struct u_trace_context *utrace_ctx, void *timestamps,
                   uint64_t offset_B, uint32_t flags, void *flush_data)
{
   struct nvk_device *dev =
      container_of(utrace_ctx, struct nvk_device, utrace.utrace_ctx);
   struct nvk_utrace_buf *buf = timestamps;
   struct nvk_utrace_flush_data *data = flush_data;

   if (data->sync) {
      VkResult result =
         vk_sync_wait(&dev->vk, data->sync, data->wait_value,
                      VK_SYNC_WAIT_COMPLETE, UINT64_MAX);
      if (result != VK_SUCCESS) {
         mesa_logw("nvk: utrace sync wait failed (%d), dropping timestamps for " 
                   "trace point %" PRIu64, result, data->wait_value);
         return U_TRACE_NO_TIMESTAMP;
      }
      data->sync = NULL;
      data->wait_value = 0;
   }

   /* SET_REPORT_SEMAPHORE() returns the data in the form of 2 DWORDs, the
    * first is the payload, the second is the timestamp. We only care about the
    * timestamp here so the actual timestamp address = buf->map + offset_B + 8.
    * This is documented in nvk_query.h, so we cast to nvk_query_report to make
    * it clear.
    */
   const struct nvk_query_report *report =
      (struct nvk_query_report *)((uint8_t *)buf->map + offset_B);
   /* We set the payload to 1 for debugging to be able to ensure here that
    * it is truly available.
    */
   assert(report->value == 1);
   uint64_t ts = report->timestamp;
   /* SET_REPORT_SEMAPHORE() timestamp is in nanoseconds. */
   return ts;
}

static void
nvk_utrace_emit_copy(struct nv_push *p, uint64_t src_addr, uint64_t dst_addr,
                     uint64_t size_B)
{
   /* The DMA engine can copy up to 128KiB in one go only, however this isn't
    * a problem because the maximum buffer size we can get is 8 KiB on the
    * normal path, and 6 KiB for indirect data. Regardless, we assert here just
    * in case the size increases in the future.
    * 
    * For documentation on where the numbers above come from for the future, in
    * util/perf/u_trace.c: the size is timestamp_size_bytes * to_copy, where
    * to_copy can be up to TRACES_PER_CHUNK, and TRACES_PER_CHUNK =
    * TIMESTAMP_BUF_SIZE / sizeof(uint64_t) = 0x1000 / 8 = 512. With NVK's 16B
    * timestamps, the max copy size is thus 16 * 512 = 8 KiB.
    */
   assert(size_B <= (1 << 17));

   P_MTHD(p, NV90B5, OFFSET_IN_UPPER);
   P_NV90B5_OFFSET_IN_UPPER(p, src_addr >> 32);
   P_NV90B5_OFFSET_IN_LOWER(p, src_addr & 0xffffffff);
   P_NV90B5_OFFSET_OUT_UPPER(p, dst_addr >> 32);
   P_NV90B5_OFFSET_OUT_LOWER(p, dst_addr & 0xffffffff);

   P_MTHD(p, NV90B5, LINE_LENGTH_IN);
   P_NV90B5_LINE_LENGTH_IN(p, size_B);
   P_NV90B5_LINE_COUNT(p, 1);

   P_IMMD(p, NV90B5, LAUNCH_DMA, {
          .data_transfer_type = DATA_TRANSFER_TYPE_PIPELINED,
          .multi_line_enable = MULTI_LINE_ENABLE_FALSE,
          .flush_enable = FLUSH_ENABLE_TRUE,
          .src_memory_layout = SRC_MEMORY_LAYOUT_PITCH,
          .dst_memory_layout = DST_MEMORY_LAYOUT_PITCH,
   });
}

void
nvk_utrace_copy_buffer(struct u_trace_context *utrace_ctx, void *cmdstream,
                       void *ts_from, uint64_t from_offset_B,
                       void *ts_to, uint64_t to_offset_B,
                       uint64_t size_B)
{
   struct nv_push *p = cmdstream;

   struct nvk_utrace_buf *src_buf = ts_from;
   struct nvk_utrace_buf *dst_buf = ts_to;
   uint64_t src_addr = src_buf->addr + from_offset_B;
   uint64_t dst_addr = dst_buf->addr + to_offset_B;

   nvk_utrace_emit_copy(p, src_addr, dst_addr, size_B);
}

static void
nvk_utrace_capture_data(struct u_trace *ut, void *cs, void *dst_buffer,
                        uint64_t dst_offset_B, void *src_buffer,
                        uint64_t src_offset_B, uint32_t size_B)
{
   struct nvk_cmd_buffer *cmd =
      container_of(ut, struct nvk_cmd_buffer, utrace.ut);
   struct nvk_utrace_buf *dst_buf = dst_buffer;

   /* Our convention is that indirect data is passed as bo = NULL, offset = VA.
    * src_buffer is always the bo, so we can assert it's NULL.
    */
   assert(src_buffer == NULL);
   uint64_t src_addr = src_offset_B;
   uint64_t dst_addr = dst_buf->addr + dst_offset_B;

   struct nv_push *p = nvk_cmd_buffer_push(cmd, 10);
   nvk_utrace_emit_copy(p, src_addr, dst_addr, size_B);
}

static const void *
nvk_utrace_get_data(struct u_trace_context *utrace_ctx, void *buffer,
                    uint64_t offset_B, uint32_t size_B)
{
   const struct nvk_utrace_buf *buf = buffer;
   return (const uint8_t *)buf->map + offset_B;
}

static void
nvk_utrace_delete_flush_data(struct u_trace_context *utrace_ctx,
                             void *flush_data)
{
   struct nvk_device *dev =
      container_of(utrace_ctx, struct nvk_device, utrace.utrace_ctx);
   struct nvk_utrace_flush_data *data = flush_data;
   if (!data)
      return;

   vk_free(&dev->vk.alloc, data);
}

void
nvk_utrace_context_init(struct nvk_device *dev)
{
   nvk_gpu_tracepoint_config_variable();
   u_trace_context_init(&dev->utrace.utrace_ctx, dev,
                        sizeof(struct nvk_query_report),
                        sizeof(VkDispatchIndirectCommand),
                        nvk_utrace_create_buffer, nvk_utrace_delete_buffer,
                        nvk_utrace_record_ts, nvk_utrace_read_ts,
                        nvk_utrace_capture_data, nvk_utrace_get_data,
                        nvk_utrace_delete_flush_data);
}

void
nvk_utrace_context_fini(struct nvk_device *dev)
{
   u_trace_context_fini(&dev->utrace.utrace_ctx);
}

#ifdef HAVE_PERFETTO
struct nvk_utrace_perfetto *
nvk_utrace_perfetto_state(struct nvk_device *dev)
{
   return &dev->utrace.utp;
}

uint64_t nvk_utrace_gpu_timestamp_ns(struct nvk_device *dev)
{
   return nvkmd_dev_get_gpu_timestamp(dev->nvkmd);
}
#endif

VKAPI_ATTR VkResult VKAPI_CALL
nvk_SetDebugUtilsObjectNameEXT(VkDevice device,
                               const VkDebugUtilsObjectNameInfoEXT *pNameInfo)
{
   VK_FROM_HANDLE(nvk_device, dev, device);
   
   VkResult result = vk_common_SetDebugUtilsObjectNameEXT(device, pNameInfo);
   if (result == VK_SUCCESS)
      nvk_utrace_perfetto_set_debug_utils_object_name(dev, pNameInfo);

   return result;
}
