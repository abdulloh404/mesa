/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <xf86drm.h>

#include "util/os_time.h"
#include "util/u_inlines.h"

#include "codegen/thames_codegen.h"
#include "thames_arena.h"
#include "thames_device.h"
#include "thames_fault.h"
#include "thames_l2.h"
#include "thames_lower.h"
#include "thames_ml.h"
#include "thames_transfer.h"

struct thames_tensor *
thames_find_tensor(struct thames_subgraph *subgraph, unsigned index)
{
   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      if (tensor->index == index)
         return tensor;
   }

   return NULL;
}

unsigned
thames_calc_channel_pitch(unsigned footprint)
{
   unsigned lines;

   if (footprint <= THAMES_L2_LINE)
      return footprint;

   lines = (footprint + THAMES_L2_LINE - 1u) / THAMES_L2_LINE;
   if (lines % 2u == 0u)
      lines++;

   return THAMES_L2_LINE * lines;
}

unsigned
thames_tensor_get_row_pitch(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW)
      return tensor->shape.width;

   return tensor->shape.width * tensor->shape.channels;
}

unsigned
thames_tensor_get_plane_stride(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW) {
      const unsigned plane_area = tensor->shape.height * tensor->shape.width;

      return thames_calc_channel_pitch(plane_area);
   }

   return 0;
}

unsigned
thames_tensor_get_image_size(const struct thames_tensor *tensor)
{
   if (tensor->layout == THAMES_LAYOUT_NCHW)
      return tensor->shape.channels * thames_tensor_get_plane_stride(tensor);

   return tensor->shape.height * thames_tensor_get_row_pitch(tensor);
}

static bool
tensor_is_produced(const struct thames_subgraph *subgraph, unsigned index)
{
   util_dynarray_foreach (&subgraph->operations, struct thames_operation,
                          operation)
      if (operation->output_idx == index)
         return true;

   return false;
}

bool
thames_tensor_is_host_edge(const struct thames_subgraph *subgraph,
                           const struct thames_tensor *tensor)
{
   const bool produced = tensor_is_produced(subgraph, tensor->index);

   return tensor->is_external_output || !produced;
}

static unsigned
thames_subgraph_get_status_size(const struct thames_subgraph *subgraph)
{
   const unsigned count = util_dynarray_num_elements(&subgraph->operations,
                                                     struct thames_operation);
   const unsigned operation_size = sizeof(struct thames_status_operation);

   return sizeof(struct thames_status) + count * operation_size;
}

static unsigned
thames_subgraph_get_table_size(void)
{
   return THAMES_TABLE_ENTRY(THAMES_TABLE_SLOTS);
}

bool
thames_tensor_is_per_tensor(const struct pipe_tensor *tensor)
{
   return tensor->scales == NULL && tensor->zero_points == NULL;
}

bool
thames_tensor_is_per_tensor_uint8(const struct pipe_tensor *tensor)
{
   const bool per_tensor = thames_tensor_is_per_tensor(tensor);
   const bool is_uint8 = tensor->type_size == sizeof(uint8_t);

   return per_tensor && !tensor->is_signed && is_uint8;
}

bool
thames_tensor_is_per_tensor_int8(const struct pipe_tensor *tensor)
{
   const bool per_tensor = thames_tensor_is_per_tensor(tensor);
   const bool is_int8 = tensor->type_size == sizeof(int8_t);

   return per_tensor && tensor->is_signed && is_int8;
}

bool
thames_ml_operation_supported(struct pipe_ml_device *pdevice,
                              const struct pipe_ml_operation *operation)
{
   switch (operation->type) {
   case PIPE_ML_OPERATION_TYPE_ADD:
      return thames_add_is_supported(operation);
   case PIPE_ML_OPERATION_TYPE_CONVOLUTION:
      return thames_conv_is_supported(thames_ml_device(pdevice)->core_info, operation);
   default:
      DBG("operation type %d is not supported\n", operation->type);
      return false;
   }
}

static unsigned
calc_resident_bytes(const struct thames_subgraph *subgraph)
{
   unsigned end = THAMES_L2_ARENA;

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor)
      if (thames_address_range_is_in_l2(&tensor->address_range))
         end = MAX2(end, thames_address_range_get_end(&tensor->address_range));

   util_dynarray_foreach (&subgraph->operations, struct thames_operation, operation) {
      if (operation->type != THAMES_OPERATION_TYPE_CONV)
         continue;

      if (thames_address_range_is_in_l2(&operation->conv.panel.range))
         end = MAX2(end, thames_address_range_get_end(&operation->conv.panel.range));
      if (thames_address_range_is_in_l2(&operation->conv.tile.range))
         end = MAX2(end, thames_address_range_get_end(&operation->conv.tile.range));
   }

   if (thames_address_range_is_in_l2(&subgraph->scratch))
      end = MAX2(end, thames_address_range_get_end(&subgraph->scratch));

   return end - THAMES_L2_ARENA;
}

static unsigned
count_ddr_tensors(const struct thames_subgraph *subgraph)
{
   unsigned tensors = 0;

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor)
      tensors += tensor->address_range.region == THAMES_REGION_IO;

   return tensors;
}

static void
dump_bytes(const char *name, const void *data, unsigned size)
{
   FILE *f = fopen(name, "wb");

   if (!f) {
      mesa_loge("opening %s to dump %u bytes failed", name, size);
      return;
   }

   if (size && fwrite(data, size, 1, f) != 1)
      mesa_loge("writing %u bytes to %s failed", size, name);

   fclose(f);
}

static void
dump_buffer(struct pipe_context *pcontext, const char *name,
            struct pipe_resource *rsrc, unsigned offset, unsigned size)
{
   struct pipe_transfer *transfer;
   const uint8_t *map;

   map = pipe_buffer_map_range(pcontext, rsrc, offset, size, PIPE_MAP_READ,
                               &transfer);
   if (!map) {
      mesa_loge("mapping %s to dump %u bytes failed", name, size);
      return;
   }

   dump_bytes(name, map, size);

   pipe_buffer_unmap(pcontext, transfer);
}

static void
dump_compiled(struct thames_subgraph *subgraph)
{
   char name[64];

   snprintf(name, sizeof(name), "thames-%03u-kernel.bin", subgraph->index);
   dump_bytes(name, subgraph->kernel, subgraph->kernel_bytes);

   snprintf(name, sizeof(name), "thames-%03u-constants.bin", subgraph->index);
   dump_bytes(name, subgraph->constants_data, subgraph->constants_size);
}

static void
dump_op_constants(struct thames_subgraph *subgraph)
{
   const uint8_t *constants;
   const uint8_t *coefs;
   unsigned coefs_size;
   unsigned index = 0;
   char coefs_name[64];
   char name[64];

   util_dynarray_foreach (&subgraph->operations, struct thames_operation,
                          operation) {
      snprintf(coefs_name, sizeof(coefs_name),
               "thames-%03u-op-%03u-coefs.bin", subgraph->index, index);
      snprintf(name, sizeof(name), "thames-%03u-op-%03u-constants.bin",
               subgraph->index, index);
      index++;

      constants = subgraph->constants_data + operation->constants_slot;
      dump_bytes(name, constants, operation->constants_size);

      if (operation->type == THAMES_OPERATION_TYPE_CONV) {
         coefs = subgraph->constants_data + operation->conv.coefs.weights_offset;
         coefs_size = operation->conv.coefs.shift_offset + operation->ofm.channels - operation->conv.coefs.weights_offset;
         dump_bytes(coefs_name, coefs, coefs_size);
      }
   }
}

static void
dump_buffers(struct pipe_context *pcontext, struct thames_subgraph *subgraph)
{
   const unsigned table_size = thames_subgraph_get_table_size();
   const unsigned status_size = thames_subgraph_get_status_size(subgraph);
   char name[64];

   snprintf(name, sizeof(name), "thames-%03u-params.bin", subgraph->index);
   dump_buffer(pcontext, name, subgraph->params_rsrc, 0, table_size);

   snprintf(name, sizeof(name), "thames-%03u-status.bin", subgraph->index);
   dump_buffer(pcontext, name, subgraph->status_rsrc, 0, status_size);

   dump_op_constants(subgraph);

   util_dynarray_foreach (&subgraph->tensors, struct thames_tensor, tensor) {
      if (!thames_tensor_is_host_edge(subgraph, tensor))
         continue;

      snprintf(name, sizeof(name), "thames-tensor-%03u.bin", tensor->index);
      dump_buffer(pcontext, name, subgraph->io_rsrc, tensor->address_range.offset,
                  tensor->address_range.size);
   }
}

struct pipe_ml_subgraph *
thames_ml_subgraph_create(struct pipe_ml_device *pdevice,
                          const struct pipe_ml_operation *poperations,
                          unsigned count)
{
   struct thames_ml_device *device = thames_ml_device(pdevice);
   struct thames_subgraph *subgraph;
   unsigned tensor_count;
   unsigned resident_bytes;
   unsigned ddr_tensors;
   unsigned table_size;

   subgraph = rzalloc(NULL, struct thames_subgraph);

   subgraph->base.device = pdevice;
   subgraph->index = device->subgraph_count;

   util_dynarray_init(&subgraph->operations, subgraph);
   util_dynarray_init(&subgraph->tensors, subgraph);
   util_dynarray_init(&subgraph->in_handles, subgraph);
   util_dynarray_init(&subgraph->out_handles, subgraph);
   util_dynarray_init(&subgraph->transfers, subgraph);

   thames_lower_graph(subgraph, poperations, count);
   thames_arena_place_tensors(subgraph);
   thames_compile_graph(subgraph);

   tensor_count =
      util_dynarray_num_elements(&subgraph->tensors, struct thames_tensor);
   resident_bytes = calc_resident_bytes(subgraph);
   ddr_tensors = count_ddr_tensors(subgraph);
   table_size = thames_subgraph_get_table_size();

   DBG("compiled %u operations over %u tensors into a %u-byte kernel, "
       "%u bytes of L2 with %u tensors left in DDR, into "
       "params %u, constants %u and io %u bytes\n",
       count, tensor_count, subgraph->kernel_bytes, resident_bytes,
       ddr_tensors, table_size, subgraph->constants_size,
       subgraph->io_size);

   if (DBG_ENABLED(THAMES_DBG_DUMP_BOS))
      dump_compiled(subgraph);

   device->subgraph_count++;

   return &subgraph->base;
}

void
thames_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                           struct pipe_ml_subgraph *psubgraph)
{
   struct thames_subgraph *subgraph = thames_subgraph(psubgraph);

   if (subgraph->job_handle) {
      struct drm_thames_job_destroy job_destroy = {
         .handle = subgraph->job_handle,
      };
      int result = drmIoctl(subgraph->fd, DRM_IOCTL_THAMES_JOB_DESTROY,
                            &job_destroy);

      if (result < 0)
         mesa_loge("destroying a subgraph's job failed: %s", strerror(errno));
   }

   if (subgraph->sync_handle)
      drmSyncobjDestroy(subgraph->fd, subgraph->sync_handle);

   pipe_resource_reference(&subgraph->kernel_rsrc, NULL);
   pipe_resource_reference(&subgraph->params_rsrc, NULL);
   pipe_resource_reference(&subgraph->constants_rsrc, NULL);
   pipe_resource_reference(&subgraph->io_rsrc, NULL);
   pipe_resource_reference(&subgraph->status_rsrc, NULL);

   ralloc_free(subgraph);
}

static void
thames_write_table(struct thames_subgraph *subgraph, uint8_t *table)
{
   const uint64_t io_address = thames_resource(subgraph->io_rsrc)->iova;
   uint64_t address;

   address = thames_resource(subgraph->constants_rsrc)->iova;
   memcpy(table + THAMES_TABLE_CONSTANTS_SLOT, &address, sizeof(address));

   memcpy(table + THAMES_TABLE_IO_SLOT, &io_address, sizeof(io_address));

   address = thames_resource(subgraph->status_rsrc)->iova;
   memcpy(table + THAMES_TABLE_STATUS_SLOT, &address, sizeof(address));
}

static struct pipe_resource *
thames_create_buffer(struct pipe_screen *pscreen, unsigned size,
                     unsigned flags)
{
   struct pipe_resource templat = {
      .target = PIPE_BUFFER,
      .format = PIPE_FORMAT_R8_UNORM,
      .usage = PIPE_USAGE_DEFAULT,
      .flags = flags,
      .width0 = size,
      .height0 = 1,
      .depth0 = 1,
      .array_size = 1,
   };

   return pscreen->resource_create(pscreen, &templat);
}

static struct drm_thames_obj_array
thames_handle_array(struct util_dynarray *handles)
{
   struct drm_thames_obj_array array = {0};

   array.stride = sizeof(uint32_t);
   array.count = util_dynarray_num_elements(handles, uint32_t);
   array.array = (uintptr_t)util_dynarray_begin(handles);

   return array;
}

static bool
transfers_name_space(const struct thames_subgraph *subgraph,
                     enum thames_region region)
{
   util_dynarray_foreach (&subgraph->transfers, struct thames_transfer,
                          transfer) {
      const bool from_region = transfer->source.region == region;
      const bool to_region = transfer->destination.region == region;

      if (from_region || to_region)
         return true;
   }

   return false;
}

static void
build_transfer_records(const struct thames_subgraph *subgraph,
                       struct util_dynarray *records)
{
   const struct thames_core_info *core_info = thames_subgraph_get_core_info(subgraph);
   uint64_t region_addresses[THAMES_REGIONS];

   region_addresses[THAMES_REGION_CONSTANTS] = thames_resource(subgraph->constants_rsrc)->iova;
   region_addresses[THAMES_REGION_IO] = thames_resource(subgraph->io_rsrc)->iova;
   region_addresses[THAMES_REGION_L2] = core_info->l2_main_dsp_va;
   region_addresses[THAMES_REGION_AUX] = core_info->l2_aux_dsp_va;

   util_dynarray_foreach (&subgraph->transfers, struct thames_transfer,
                          transfer) {
      struct drm_thames_transfer record;

      thames_transfer_build_record(transfer, region_addresses, &record);
      thames_transfer_dump(&record);
      util_dynarray_append(records, record);
   }
}

#define THAMES_KERNEL_TAIL_ROOM 1024u

static bool
thames_subgraph_prepare(struct pipe_context *pcontext,
                        struct thames_subgraph *subgraph)
{
   struct pipe_screen *pscreen = pcontext->screen;
   struct thames_screen *screen = thames_screen(pscreen);
   struct drm_thames_job_create job_create = {0};
   struct util_dynarray records;
   unsigned table_size;
   unsigned status_size;
   unsigned constants_flags;
   unsigned io_flags = 0;
   uint32_t handle;
   uint8_t *table;
   int result;

   subgraph->fd = screen->fd;

   if (drmSyncobjCreate(screen->fd, 0, &subgraph->sync_handle)) {
      const char *error = strerror(errno);

      mesa_loge("creating a sync object for a subgraph failed: %s", error);
      return false;
   }

   subgraph->kernel_rsrc =
      thames_create_buffer(pscreen,
                           subgraph->kernel_bytes + THAMES_KERNEL_TAIL_ROOM,
                           THAMES_RESOURCE_FLAG_EXECUTABLE);
   if (!subgraph->kernel_rsrc) {
      mesa_loge("no device memory for a subgraph's %u-byte kernel buffer",
                subgraph->kernel_bytes);
      goto fail;
   }

   pipe_buffer_write(pcontext, subgraph->kernel_rsrc, 0, subgraph->kernel_bytes,
                     subgraph->kernel);

   status_size = thames_subgraph_get_status_size(subgraph);
   subgraph->status_rsrc = pipe_buffer_create(pscreen, 0, PIPE_USAGE_DEFAULT,
                                              status_size);
   if (!subgraph->status_rsrc) {
      mesa_loge("no device memory for a subgraph's %u-byte status buffer",
                status_size);
      goto fail;
   }

   handle = thames_resource(subgraph->status_rsrc)->handle;
   util_dynarray_append(&subgraph->out_handles, handle);

   constants_flags = THAMES_RESOURCE_FLAG_READ_ONLY;
   if (transfers_name_space(subgraph, THAMES_REGION_CONSTANTS))
      constants_flags |= THAMES_RESOURCE_FLAG_CONTIGUOUS;

   subgraph->constants_rsrc =
      thames_create_buffer(pscreen, subgraph->constants_size,
                           constants_flags);
   if (!subgraph->constants_rsrc) {
      mesa_loge("no device memory for a subgraph's %u-byte constants buffer",
                subgraph->constants_size);
      goto fail;
   }

   pipe_buffer_write(pcontext, subgraph->constants_rsrc, 0,
                     subgraph->constants_size, subgraph->constants_data);

   handle = thames_resource(subgraph->constants_rsrc)->handle;
   util_dynarray_append(&subgraph->in_handles, handle);

   if (transfers_name_space(subgraph, THAMES_REGION_IO))
      io_flags = THAMES_RESOURCE_FLAG_CONTIGUOUS;

   subgraph->io_rsrc = thames_create_buffer(pscreen, subgraph->io_size,
                                            io_flags);
   if (!subgraph->io_rsrc) {
      mesa_loge("no device memory for a subgraph's %u-byte io buffer",
                subgraph->io_size);
      goto fail;
   }

   handle = thames_resource(subgraph->io_rsrc)->handle;
   util_dynarray_append(&subgraph->out_handles, handle);

   table_size = thames_subgraph_get_table_size();
   table = rzalloc_size(subgraph, table_size);
   thames_write_table(subgraph, table);

   subgraph->params_rsrc =
      thames_create_buffer(pscreen, table_size,
                           THAMES_RESOURCE_FLAG_READ_ONLY);
   if (!subgraph->params_rsrc) {
      mesa_loge("no device memory for a subgraph's %u-byte params buffer",
                table_size);
      goto fail;
   }

   pipe_buffer_write(pcontext, subgraph->params_rsrc, 0, table_size, table);
   ralloc_free(table);

   job_create.type = DRM_THAMES_JOB_DISPATCH;
   job_create.program = thames_resource(subgraph->kernel_rsrc)->handle;
   job_create.params = thames_resource(subgraph->params_rsrc)->handle;

   util_dynarray_init(&records, NULL);
   build_transfer_records(subgraph, &records);
   job_create.transfers.stride = sizeof(struct drm_thames_transfer);
   job_create.transfers.count =
      util_dynarray_num_elements(&records, struct drm_thames_transfer);
   job_create.transfers.array = (uintptr_t)util_dynarray_begin(&records);

   result = drmIoctl(screen->fd, DRM_IOCTL_THAMES_JOB_CREATE, &job_create);
   util_dynarray_fini(&records);

   if (result < 0) {
      mesa_loge("creating a job for a subgraph failed: %s", strerror(errno));
      goto fail;
   }

   subgraph->job_handle = job_create.handle;

   return true;

fail:
   pipe_resource_reference(&subgraph->kernel_rsrc, NULL);
   pipe_resource_reference(&subgraph->params_rsrc, NULL);
   pipe_resource_reference(&subgraph->constants_rsrc, NULL);
   pipe_resource_reference(&subgraph->io_rsrc, NULL);
   pipe_resource_reference(&subgraph->status_rsrc, NULL);

   util_dynarray_clear(&subgraph->in_handles);
   util_dynarray_clear(&subgraph->out_handles);

   drmSyncobjDestroy(screen->fd, subgraph->sync_handle);
   subgraph->sync_handle = 0;

   return false;
}

static bool
thames_reset_job(struct pipe_context *pcontext,
                 struct thames_subgraph *subgraph)
{
   const unsigned status_size = thames_subgraph_get_status_size(subgraph);
   struct pipe_transfer *transfer;
   struct thames_status *status;

   status = pipe_buffer_map(pcontext, subgraph->status_rsrc, PIPE_MAP_WRITE,
                            &transfer);
   if (!status) {
      mesa_loge("preparing a subgraph's status for a new job failed");
      return false;
   }

   memset(status, 0, status_size);
   status->result = THAMES_RESULT_NOT_RUN;

   pipe_buffer_unmap(pcontext, transfer);

   return true;
}

static bool
copy_inputs(struct thames_subgraph *subgraph, uint8_t *io,
            unsigned inputs_count, unsigned input_idxs[], void *inputs[])
{
   for (unsigned i = 0; i < inputs_count; i++) {
      struct thames_tensor *tensor = thames_find_tensor(subgraph,
                                                        input_idxs[i]);

      if (!tensor) {
         mesa_loge("no tensor %u in this subgraph", input_idxs[i]);
         return false;
      }

      if (!inputs[i]) {
         mesa_loge("input tensor %u has no data", input_idxs[i]);
         return false;
      }

      assert(thames_tensor_is_host_edge(subgraph, tensor));

      memcpy(io + tensor->address_range.offset, inputs[i], tensor->address_range.size);
   }

   return true;
}

void
thames_ml_subgraph_invoke(struct pipe_context *pcontext,
                          struct pipe_ml_subgraph *psubgraph,
                          unsigned inputs_count, unsigned input_idxs[],
                          void *inputs[], bool is_signed[])
{
   struct thames_screen *screen = thames_screen(pcontext->screen);
   struct thames_subgraph *subgraph = thames_subgraph(psubgraph);
   struct drm_thames_job_submit submit = {0};
   struct drm_thames_sync_op sync_op = {0};
   struct pipe_transfer *transfer;
   uint8_t *io;
   bool copied;

   subgraph->submit_error = 0;

   if (!subgraph->params_rsrc && !thames_subgraph_prepare(pcontext, subgraph))
      return;

   subgraph->invoke_ns = os_time_get_nano();

   io = pipe_buffer_map(pcontext, subgraph->io_rsrc, PIPE_MAP_WRITE,
                        &transfer);
   if (!io) {
      mesa_loge("mapping a subgraph's io buffer for its inputs failed");
      return;
   }

   copied = copy_inputs(subgraph, io, inputs_count, input_idxs, inputs);
   pipe_buffer_unmap(pcontext, transfer);
   if (!copied)
      return;

   if (!thames_reset_job(pcontext, subgraph))
      return;

   sync_op.flags = DRM_THAMES_SYNC_OP_HANDLE_TYPE_TIMELINE_SYNCOBJ;
   sync_op.flags |= DRM_THAMES_SYNC_OP_SIGNAL;
   sync_op.handle = subgraph->sync_handle;
   sync_op.timeline_value = subgraph->sync_point + 1;

   submit.jobs.stride = sizeof(uint32_t);
   submit.jobs.count = 1;
   submit.jobs.array = (uintptr_t)&subgraph->job_handle;
   submit.read_handles = thames_handle_array(&subgraph->in_handles);
   submit.write_handles = thames_handle_array(&subgraph->out_handles);
   submit.syncs.stride = sizeof(sync_op);
   submit.syncs.count = 1;
   submit.syncs.array = (uintptr_t)&sync_op;

   DBG("submitting job %u\n", subgraph->job_handle);

   subgraph->submit_ns = os_time_get_nano();

   if (drmIoctl(screen->fd, DRM_IOCTL_THAMES_JOB_SUBMIT, &submit) < 0) {
      subgraph->submit_error = errno;
      mesa_loge("submitting a job to the NPU failed: %s", strerror(errno));
      return;
   }

   subgraph->sync_point = sync_op.timeline_value;
}

static const char *
get_operation_type_name(const struct thames_operation *operation)
{
   switch (operation->type) {
   case THAMES_OPERATION_TYPE_ADD:
      return "add";
   case THAMES_OPERATION_TYPE_CONV:
      return operation->conv.depthwise ? "dw" : "conv";
   case THAMES_OPERATION_TYPE_TO_NCHW:
      return "to_nchw";
   case THAMES_OPERATION_TYPE_FROM_NCHW:
      return "from_nchw";
   }

   UNREACHABLE("unknown operation type");
}

static void
thames_report_operations(struct thames_subgraph *subgraph,
                         const struct thames_status *status)
{
   const unsigned count = util_dynarray_num_elements(&subgraph->operations,
                                                     struct thames_operation);

   for (unsigned i = 0; i < count; i++) {
      const struct thames_operation *operation =
         util_dynarray_element(&subgraph->operations, struct thames_operation,
                               i);
      const struct thames_tensor *output =
         thames_find_tensor(subgraph, operation->output_idx);
      const char *type_name = get_operation_type_name(operation);
      const uint64_t finished = status->operations[i].end_tsc;
      const uint64_t copy = status->operations[i].copy_cycles;
      uint64_t started;
      uint64_t total;
      uint64_t compute;

      if (!finished)
         break;

      if (!output)
         continue;

      if (i == 0)
         started = status->entry_tsc;
      else
         started = status->operations[i - 1].end_tsc;

      total = finished - started;
      compute = total - copy;

      DBG("op %u %s %ux%ux%u cycles %" PRIu64 " (copy %" PRIu64 ", compute %" PRIu64 ")\n", i, type_name, output->shape.height,
          output->shape.width, output->shape.channels, total, copy, compute);
   }
}

static const struct thames_status *
wait_for_job_and_map_status(struct pipe_context *pcontext,
                            struct thames_subgraph *subgraph,
                            struct pipe_transfer **transfer)
{
   const struct thames_status *status;
   int ret;

   if (subgraph->sync_point) {
      ret = drmSyncobjTimelineWait(subgraph->fd, &subgraph->sync_handle,
                                   &subgraph->sync_point, 1, INT64_MAX,
                                   DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL);
      if (ret < 0) {
         const char *error = strerror(errno);

         mesa_loge("waiting for job %u failed: %s", subgraph->job_handle,
                   error);
      }
   }

   status = pipe_buffer_map(pcontext, subgraph->status_rsrc, PIPE_MAP_READ,
                            transfer);
   if (!status)
      mesa_loge("reading a subgraph's status back failed");

   return status;
}

static void
thames_report_status(struct pipe_context *pcontext,
                     struct thames_subgraph *subgraph)
{
   const struct thames_status *status;
   struct pipe_transfer *transfer;

   status = wait_for_job_and_map_status(pcontext, subgraph, &transfer);
   if (!status)
      return;

   if (subgraph->submit_ns) {
      const int64_t completed_ns = os_time_get_nano();
      const int64_t input_ns = subgraph->submit_ns - subgraph->invoke_ns;
      const int64_t compute_ns = completed_ns - subgraph->submit_ns;
      const int64_t input_us = input_ns / 1000;
      const int64_t compute_us = compute_ns / 1000;

      DBG("invoke: %" PRId64 " us copying inputs, %" PRId64 " us from submit "
          "to completion\n",
          input_us, compute_us);
   }

   if (!thames_fault_report(subgraph, status->result)) {
      const unsigned clock_mhz = thames_subgraph_get_core_info(subgraph)->clock_mhz;
      const uint64_t cycles = status->exit_tsc - status->entry_tsc;
      const uint64_t microseconds = cycles / clock_mhz;

      DBG("kernel: %" PRIu64 " cycles (%" PRIu64 " us at %u MHz)\n", cycles,
          microseconds, clock_mhz);

      thames_report_operations(subgraph, status);
   }

   pipe_buffer_unmap(pcontext, transfer);
}

static void
copy_outputs(struct thames_subgraph *subgraph, const uint8_t *io,
             unsigned outputs_count, unsigned output_idxs[], void *outputs[])
{
   for (unsigned i = 0; i < outputs_count; i++) {
      struct thames_tensor *tensor = thames_find_tensor(subgraph,
                                                        output_idxs[i]);

      if (!tensor) {
         mesa_loge("no tensor %u in this subgraph", output_idxs[i]);
         return;
      }

      assert(thames_tensor_is_host_edge(subgraph, tensor));

      memcpy(outputs[i], io + tensor->address_range.offset, tensor->address_range.size);
   }
}

void
thames_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                struct pipe_ml_subgraph *psubgraph,
                                unsigned outputs_count, unsigned output_idxs[],
                                void *outputs[], bool is_signed[])
{
   struct thames_subgraph *subgraph = thames_subgraph(psubgraph);
   struct pipe_transfer *transfer;
   const uint8_t *io;

   if (!subgraph->params_rsrc)
      return;

   thames_report_status(pcontext, subgraph);

   if (DBG_ENABLED(THAMES_DBG_DUMP_BOS))
      dump_buffers(pcontext, subgraph);

   io = pipe_buffer_map(pcontext, subgraph->io_rsrc, PIPE_MAP_READ,
                        &transfer);
   if (!io) {
      mesa_loge("mapping a subgraph's io buffer for its outputs failed");
      return;
   }

   copy_outputs(subgraph, io, outputs_count, output_idxs, outputs);
   pipe_buffer_unmap(pcontext, transfer);
}
