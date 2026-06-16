/*
 * Copyright 2026 NXP
 * SPDX-License-Identifier: MIT
 */

#include "pipe/p_state.h"
#include "util/macros.h"
#include "util/u_dynarray.h"
#include "util/u_inlines.h"

#include <xf86drm.h>

#include "drm-uapi/neutron_accel.h"
#include "neutron_ml.h"

static const char *
neutron_tensor_name(enum neutron_tensor_type type)
{
   switch (type) {
   case NEUTRON_WEIGHTS:
      return "NeutronWeights";
   case NEUTRON_MICROCODE:
      return "NeutronMicrocode";
   case NEUTRON_KERNELS:
      return "NeutronKernels";
   case NEUTRON_SCRATCH:
      return "NeutronScratch";
   case NEUTRON_PROFILE:
      return "NeutronProfile";
   case NEUTRON_DEBUG:
      return "NeutronDebug";
   case NEUTRON_DATA_INPUT:
      return "Input";
   case NEUTRON_DATA_OUTPUT:
      return "Output";
   default:
      return "N/A";
   }
}

static void
neutron_dump_buffer(const uint8_t *ptr, const char *name,
                    int id, int offset, unsigned size)
{
   char buffer[255];

   snprintf(buffer, sizeof(buffer), "mesa-%s-%03u.bin", name, id);

   FILE *f = fopen(buffer, "wb");
   assert(f);
   fwrite(ptr + offset, 1, size, f);
   if (ferror(f)) {
      DBG("Error in writing to file: %s\n", strerror(errno));
   }
   fflush(f);
   fclose(f);
}

static void
neutron_dump_tensor(struct pipe_resource *bo,
                    struct neutron_tensor *ntensor, int id)
{
   uint8_t *buf = neutron_resource(bo)->map;
   neutron_dump_buffer(buf, neutron_tensor_name(ntensor->type), id,
                       ntensor->offset, ntensor->size);
}

bool
neutron_ml_operation_supported(struct pipe_ml_device *pdevice,
                               const struct pipe_ml_operation *operation)
{
   if (operation->type != PIPE_ML_OPERATION_TYPE_CUSTOM)
      return false;

   if (!operation->custom.name ||
       strcmp(operation->custom.name, "NeutronGraph") != 0)
      return false;

   if (operation->input_count <= NEUTRON_CUSTOM_INPUT_MAX)
      return false;

   return true;
}

static unsigned
get_tensor_size(const struct pipe_tensor *tensor)
{
   unsigned size = 1;

   for (unsigned i = 0; i < 4; i++)
      size *= tensor->dims[i];

   return size;
}

static enum neutron_tensor_type
get_tensor_type(struct pipe_tensor *tensor, bool is_input)
{
   for (unsigned i = 0; i < NEUTRON_CUSTOM_MAX; i++) {
      if (strcmp(tensor->name, neutron_tensor_name(i)) == 0)
         return i;
   }

   return is_input ? NEUTRON_DATA_INPUT : NEUTRON_DATA_OUTPUT;
}

static bool
is_custom_input(struct neutron_tensor *ntensor)
{
   return ntensor->type < NEUTRON_CUSTOM_INPUT_MAX;
}

static void
create_tensor(struct neutron_subgraph *subgraph,
              struct pipe_tensor *tensor, bool is_input)
{
   struct neutron_tensor ntensor = {0};

   ntensor.type = get_tensor_type(tensor, is_input);
   ntensor.size = get_tensor_size(tensor);
   ntensor.tensor = tensor;

   if (ntensor.type == NEUTRON_DATA_INPUT)
      ntensor.id = subgraph->data_inputs++;
   else if (ntensor.type == NEUTRON_DATA_OUTPUT)
      ntensor.id = subgraph->data_outputs++;

   util_dynarray_append(&subgraph->tensors, ntensor);
}

static unsigned
get_header_array_size(struct neutron_subgraph *subgraph)
{
   unsigned num_tensors =
      util_dynarray_num_elements(&subgraph->tensors, struct neutron_tensor);

   return num_tensors + 4;
}

static unsigned
get_buffer_size(struct neutron_subgraph *subgraph)
{
   unsigned size = 0;

   util_dynarray_foreach (&subgraph->tensors, struct neutron_tensor, ntensor)
      size += NEUTRON_ALIGN(ntensor->size);
   size += subgraph->header.size;

   return size;
}

static int
get_header_index(struct neutron_subgraph *subgraph,
                 struct neutron_tensor *ntensor)
{
   switch (ntensor->type) {
   case NEUTRON_DATA_INPUT:
      return ntensor->id;
   case NEUTRON_WEIGHTS:
      return subgraph->data_inputs;
   case NEUTRON_DATA_OUTPUT:
      return subgraph->data_inputs + 1 + ntensor->id;
   case NEUTRON_KERNELS:
      return subgraph->data_inputs + subgraph->data_outputs + 1;
   case NEUTRON_SCRATCH:
      return subgraph->data_inputs + subgraph->data_outputs + 2;
   case NEUTRON_PROFILE:
      /* 4 entries reserved */
      return subgraph->data_inputs + subgraph->data_outputs + 7;
   case NEUTRON_DEBUG:
      return subgraph->data_inputs + subgraph->data_outputs + 8;
   default:
      return -1;
   }
}

struct pipe_ml_subgraph *
neutron_ml_subgraph_create(struct pipe_ml_device *pdevice,
                           const struct pipe_ml_operation *poperations,
                           unsigned count)
{
   struct neutron_screen *screen = neutron_ml_device_screen(pdevice);
   struct neutron_ml_device *dev = neutron_ml_device(pdevice);
   const struct pipe_ml_operation *operation = &poperations[0];
   struct neutron_subgraph *subgraph;
   uint32_t *offset_array;
   unsigned crt_offset = 0;

   if (count > 1) {
      DBG("Expect a single NeutronGraph per partition!\n");
      return NULL;
   }

   if (!dev->context)
      dev->context = screen->pscreen.context_create(&screen->pscreen, NULL, 0);

   subgraph = calloc(1, sizeof(*subgraph));
   subgraph->base.device = pdevice;

   subgraph->tensors = UTIL_DYNARRAY_INIT;
   subgraph->header = UTIL_DYNARRAY_INIT;

   for (unsigned i = 0; i < operation->input_count; i++)
      create_tensor(subgraph, operation->input_tensors[i], true);
   for (unsigned i = 0; i < operation->output_count; i++)
      create_tensor(subgraph, operation->output_tensors[i], false);

   if (!util_dynarray_resize(&subgraph->header, uint32_t,
                             get_header_array_size(subgraph)))
      return NULL;
   memset(util_dynarray_begin(&subgraph->header), 0, subgraph->header.size);

   subgraph->bo = pipe_buffer_create(dev->context->screen, 0,
                                     PIPE_USAGE_DEFAULT,
                                     get_buffer_size(subgraph));
   if (!subgraph->bo)
      return NULL;

   if (DBG_ENABLED(NEUTRON_DBG_ZERO)) {
      struct pipe_transfer *transfer;
      struct neutron_resource *rsc = neutron_resource(subgraph->bo);

      uint8_t *buf = pipe_buffer_map(dev->context, subgraph->bo,
                                     PIPE_MAP_WRITE, &transfer);
      memset(buf, 0, pipe_buffer_size(subgraph->bo));
      pipe_buffer_unmap(dev->context, transfer);
   }

   DBG("%s: Tensor list:\n", __func__);
   DBG("%16s %3s %6s %8s %8s %8s\n", "TYPE", "ID", "INDEX", "OFFSET", "SIZE", "HDR_IDX");

   offset_array = util_dynarray_begin(&subgraph->header);
   crt_offset = NEUTRON_ALIGN(subgraph->header.size);

   /* Translate all tensors into buffer sections */
   util_dynarray_foreach (&subgraph->tensors, struct neutron_tensor, ntensor) {
      unsigned header_index = get_header_index(subgraph, ntensor);

      /* Microcode offset passed via ioctl, all others stored in header */
      if (ntensor->type == NEUTRON_MICROCODE)
         subgraph->microcode_offset = crt_offset;
      else
         offset_array[header_index] = crt_offset;

      ntensor->offset = crt_offset;
      crt_offset += NEUTRON_ALIGN(ntensor->size);

      /* Custom inputs are written in the buffer during setup */
      if (is_custom_input(ntensor)) {
         pipe_buffer_write(dev->context, subgraph->bo, ntensor->offset,
                           ntensor->size, ntensor->tensor->data);

         if (DBG_ENABLED(NEUTRON_DBG_DUMP_BOS))
            neutron_dump_tensor(subgraph->bo, ntensor, 0);
      }

      DBG("%16s %3d %6d %8d %8d %2d\n", neutron_tensor_name(ntensor->type),
          ntensor->id, ntensor->tensor->index, ntensor->offset, ntensor->size,
          header_index);
   }

   pipe_buffer_write(dev->context, subgraph->bo, 0, subgraph->header.size,
                     util_dynarray_begin(&subgraph->header));

   if (DBG_ENABLED(NEUTRON_DBG_DUMP_BOS)) {
      uint8_t *buf = neutron_resource(subgraph->bo)->map;
      neutron_dump_buffer(buf, "header", 0, 0, subgraph->header.size);
   }

   return &subgraph->base;
}

static struct neutron_tensor *
get_tensor_by_id(struct neutron_subgraph *subgraph,
                 enum neutron_tensor_type type, unsigned index)
{
   util_dynarray_foreach (&subgraph->tensors, struct neutron_tensor, ntensor) {
      if (ntensor->type == type && ntensor->tensor->index == index)
         return ntensor;
   }
   return NULL;
}

void
neutron_ml_subgraph_invoke(struct pipe_context *pcontext,
                           struct pipe_ml_subgraph *psubgraph,
                           unsigned inputs_count, unsigned input_idxs[],
                           void *inputs[], bool is_signed[])
{
   struct neutron_screen *screen = neutron_screen(pcontext->screen);
   struct neutron_context *context = neutron_context(pcontext);
   struct neutron_subgraph *subgraph = (struct neutron_subgraph *)(psubgraph);
   struct drm_neutron_submit_job submit = {0};
   int ret;

   for (unsigned i = 0; i < inputs_count; i++) {
      struct neutron_tensor *ntensor =
         get_tensor_by_id(subgraph, NEUTRON_DATA_INPUT, input_idxs[i]);

      DBG("Prepare input tensor: idx=%d, offset=%d, size=%d\n",
          input_idxs[i], ntensor->offset, ntensor->size);
      pipe_buffer_write(pcontext, subgraph->bo, ntensor->offset,
                        ntensor->size, inputs[i]);

      if (DBG_ENABLED(NEUTRON_DBG_DUMP_BOS))
         neutron_dump_tensor(subgraph->bo, ntensor, i);
   }

   /* Transfer ownership of output sections to device */
   util_dynarray_foreach (&subgraph->tensors, struct neutron_tensor, ntensor) {
      if (ntensor->type == NEUTRON_DATA_OUTPUT) {
         struct pipe_transfer *transfer;
         pipe_buffer_map_range(pcontext, subgraph->bo, ntensor->offset,
                               ntensor->size, PIPE_MAP_WRITE, &transfer);
         pipe_buffer_unmap(pcontext, transfer);
      }
   }

   submit.type = DRM_NEUTRON_JOB_INFERENCE;
   submit.bo_handle = neutron_resource(subgraph->bo)->handle;
   submit.syncobj_handle = context->syncobj_handle;
   submit.inference.microcode_offset = subgraph->microcode_offset;
   submit.inference.tensor_offset = 0;
   submit.inference.tensor_count =
      util_dynarray_num_elements(&subgraph->header, uint32_t);

   DBG("Submitting job\n");
   ret = drmIoctl(screen->fd, DRM_IOCTL_NEUTRON_SUBMIT_JOB, &submit);
   assert(ret == 0);
}

void
neutron_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                 struct pipe_ml_subgraph *psubgraph,
                                 unsigned outputs_count,
                                 unsigned output_idxs[], void *outputsv[],
                                 bool is_signed[])
{
   struct neutron_subgraph *subgraph = (struct neutron_subgraph *)(psubgraph);
   struct neutron_context *context = neutron_context(pcontext);
   struct neutron_screen *screen = neutron_screen(pcontext->screen);
   int ret;

   ret = drmSyncobjWait(screen->fd, &context->syncobj_handle, 1, INT64_MAX,
                        DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL, NULL);
   assert(ret == 0);
   DBG("Job finished\n");

   for (unsigned i = 0; i < outputs_count; i++) {
      struct neutron_tensor *ntensor =
         get_tensor_by_id(subgraph, NEUTRON_DATA_OUTPUT, output_idxs[i]);

      DBG("Read output tensor: idx=%d, offset=%d, size=%d\n",
          output_idxs[i], ntensor->offset, ntensor->size);
      pipe_buffer_read(pcontext, subgraph->bo, ntensor->offset,
                       ntensor->size, outputsv[i]);

      if (DBG_ENABLED(NEUTRON_DBG_DUMP_BOS))
         neutron_dump_tensor(subgraph->bo, ntensor, i);
   }
}

void
neutron_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                            struct pipe_ml_subgraph *psubgraph)
{
   struct pipe_context *pcontext = neutron_ml_device(pdevice)->context;
   struct neutron_screen *screen = neutron_screen(pcontext->screen);
   struct neutron_subgraph *subgraph = (struct neutron_subgraph *)(psubgraph);
   struct drm_gem_close arg = {0};
   int ret;

   arg.handle = neutron_resource(subgraph->bo)->handle;
   ret = drmIoctl(screen->fd, DRM_IOCTL_GEM_CLOSE, &arg);
   assert(ret >= 0);

   pipe_resource_reference(&subgraph->bo, NULL);
   util_dynarray_fini(&subgraph->tensors);
   util_dynarray_fini(&subgraph->header);

   free(subgraph);
}
