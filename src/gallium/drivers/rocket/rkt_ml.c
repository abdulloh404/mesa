/*
 * Copyright (c) 2024 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#include "pipe/p_state.h"
#include "util/macros.h"
#include "util/u_dynarray.h"
#include "util/u_endian.h"
#include "util/u_inlines.h"

#include <xf86drm.h>

#include "drm-uapi/rocket_accel.h"

#include "rkt_lower.h"
#include "rkt_ml.h"
#include "rkt_regcmd.h"
#include "rkt_task.h"

void
rkt_dump_buffer(const uint8_t *ptr, char *name, int operation_nr,
                int suboperation_nr, int offset, unsigned size)
{
   char buffer[255];

   snprintf(buffer, sizeof(buffer), "mesa-%s-%03u-%03u.bin", name, operation_nr,
            suboperation_nr);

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
create_tensor(struct rkt_ml_subgraph *subgraph, unsigned idx,
              unsigned size)
{
   struct pipe_context *context = subgraph->context;
   struct pipe_resource **tensors = util_dynarray_begin(&subgraph->tensors);

   assert(idx < util_dynarray_num_elements(&subgraph->tensors,
                                           struct pipe_resource *));

   struct pipe_resource *res = tensors[idx];

   if (res != NULL) {
      assert(size == pipe_buffer_size(res));
      return;
   }

   res = pipe_buffer_create(context->screen, 0, PIPE_USAGE_DEFAULT, size);
   tensors[idx] = res;
}

struct rkt_resource *
rkt_get_tensor(struct rkt_ml_subgraph *subgraph,
               unsigned idx)
{
   return rkt_resource(
      *util_dynarray_element(&subgraph->tensors, struct pipe_resource *, idx));
}

bool
rkt_is_depthwise(const struct pipe_ml_operation *poperation)
{
   unsigned input_channels = poperation->input_tensors[0]->dims[3];
   unsigned output_channels = poperation->output_tensors[0]->dims[3];

   return poperation->conv.depthwise && input_channels > 1 &&
          output_channels > 1;
}

static unsigned
calc_raw_size(const struct rkt_feature_map *map)
{
   unsigned channels_1 = DIV_ROUND_UP(map->channels, FEATURE_ATOMIC_SIZE) * 2;
   unsigned channels_2 = FEATURE_ATOMIC_SIZE;

   return map->width * map->height * channels_1 * channels_2;
}

static void
compile_operation(struct rkt_ml_subgraph *subgraph,
                  struct rkt_operation *operation)
{
   struct pipe_context *pcontext = subgraph->context;
   unsigned regcfg_total_size = 0;
   struct util_dynarray *regcfgs;
   struct pipe_transfer *transfer = NULL;
   unsigned num_tasks =
      util_dynarray_num_elements(&operation->tasks, struct split_task);

   regcfgs = calloc(num_tasks, sizeof(struct util_dynarray));

   for (int i = 0; i < num_tasks; i++) {
      regcfgs[i] = UTIL_DYNARRAY_INIT;
      rkt_fill_regcmd(subgraph, operation, &regcfgs[i], i);

      unsigned size =
         util_dynarray_num_elements(&regcfgs[i], uint64_t) * sizeof(uint64_t);
      regcfg_total_size += align(size, 64);
   }

   operation->regcmd = pipe_buffer_create(pcontext->screen, 0,
                                          PIPE_USAGE_DEFAULT, regcfg_total_size);
   uint8_t *regcmd =
      pipe_buffer_map(pcontext, operation->regcmd, PIPE_MAP_WRITE, &transfer);

   unsigned regcmd_offset = 0;
   for (int i = 0; i < num_tasks; i++) {
      unsigned size = util_dynarray_num_elements(&regcfgs[i], uint64_t);
      struct split_task *task =
         util_dynarray_element(&operation->tasks, struct split_task, i);

      if (i < num_tasks - 1) {
         /* Patch next address and amount of regs to fetch, positions are relative
          * to end */
         unsigned reg_count = util_dynarray_num_elements(&regcfgs[i], uint64_t);
         uint64_t *next_address_reg =
            util_dynarray_element(&regcfgs[i], uint64_t, reg_count - 4);
         uint64_t *reg_count_reg =
            util_dynarray_element(&regcfgs[i], uint64_t, reg_count - 3);

         uint64_t addr = rkt_resource(operation->regcmd)->phys_addr +
                         regcmd_offset + align(size * sizeof(uint64_t), 64);
         *next_address_reg |= addr << 16;

         unsigned regs_to_fetch =
            util_dynarray_num_elements(&regcfgs[i + 1], uint64_t);
         regs_to_fetch -= 4;
         regs_to_fetch = align(regs_to_fetch / 2, 2);
         *reg_count_reg |= regs_to_fetch << 16;
      }

      memcpy(regcmd + regcmd_offset, util_dynarray_begin(&regcfgs[i]),
             size * sizeof(uint64_t));
      util_dynarray_fini(&regcfgs[i]);

      task->regcfg_amount = size;
      task->regcfg_addr =
         rkt_resource(operation->regcmd)->phys_addr + regcmd_offset;

      if (DBG_ENABLED(ROCKET_DBG_DUMP_BOS))
         rkt_dump_buffer(regcmd, "regcmd", 0, i, regcmd_offset,
                         (size + 4) * sizeof(uint64_t));

      regcmd_offset += align(size * sizeof(uint64_t), 64);
   }

   pipe_buffer_unmap(pcontext, transfer);

   for (int i = 0; i < num_tasks; i++) {
      util_dynarray_fini(&regcfgs[i]);
   }

   free(regcfgs);
}

static struct rkt_operation *
find_first_reader(struct rkt_ml_subgraph *subgraph, unsigned tensor_index,
                  const struct rkt_feature_map **map)
{
   util_dynarray_foreach (&subgraph->operations, struct rkt_operation,
                          operation) {
      if (operation->input.index == tensor_index) {
         *map = &operation->input;
         return operation;
      }
      if (operation->input2.index == tensor_index) {
         *map = &operation->input2;
         return operation;
      }
   }

   return NULL;
}

static bool
is_raw_input(const struct rkt_operation *operation,
             const struct rkt_feature_map *map)
{
   return operation->type == RKT_OPERATION_TYPE_CONVOLUTION &&
          map == &operation->input && map->channels == 1 &&
          operation->output.channels == 1 &&
          !operation->conv.addition_input && operation->input2.index == -1;
}

struct rkt_operation *
rkt_find_producer(struct rkt_ml_subgraph *subgraph, unsigned tensor_index)
{
   util_dynarray_foreach (&subgraph->operations, struct rkt_operation,
                          operation) {
      if (operation->output.index == tensor_index)
         return operation;
   }

   return NULL;
}

static unsigned
count_tensors(const struct pipe_ml_operation *poperations,
              unsigned count)
{
   unsigned tensor_count = 0;

   for (unsigned i = 0; i < count; i++) {
      const struct pipe_ml_operation *poperation = &poperations[i];
      tensor_count = MAX2(tensor_count, poperation->input_tensors[0]->index);
      tensor_count = MAX2(tensor_count, poperation->output_tensors[0]->index);
      switch (poperation->type) {
      case PIPE_ML_OPERATION_TYPE_CONVOLUTION:
         tensor_count = MAX2(tensor_count, poperation->conv.weight_tensor->index);
         tensor_count = MAX2(tensor_count, poperation->conv.bias_tensor->index);
         break;
      case PIPE_ML_OPERATION_TYPE_ADD:
         tensor_count = MAX2(tensor_count, poperation->input_tensors[1]->index);
         break;
      case PIPE_ML_OPERATION_TYPE_POOLING:
         break;
      default:
         DBG("poperation->type %d\n", poperation->type);
         UNREACHABLE("Unsupported ML operation type");
      }
   }

   return tensor_count + 1;
}

static bool
tensor_quantization_supported(struct pipe_tensor *tensor)
{
   /*
    * Per-axis quantization not supported, for details see:
    * https://ai.google.dev/edge/litert/models/quantization_spec#per-axis_vs_per-tensor
    */
   return tensor->scales == NULL && tensor->zero_points == NULL;
}

bool
rkt_ml_operation_supported(struct pipe_ml_device *pdevice,
                           const struct pipe_ml_operation *operation)
{
   bool supported = false;

   switch (operation->type) {
   case PIPE_ML_OPERATION_TYPE_CONVOLUTION: {
      struct pipe_tensor *input_tensor = operation->input_tensors[0];
      struct pipe_tensor *weight_tensor = operation->conv.weight_tensor;
      struct pipe_tensor *bias_tensor = operation->conv.bias_tensor;
      struct pipe_tensor *output_tensor = operation->output_tensors[0];

      // Dilation, per-axis quantization and missing biases not yet implemented
      if (bias_tensor &&
          tensor_quantization_supported(input_tensor) &&
          tensor_quantization_supported(weight_tensor) &&
          tensor_quantization_supported(bias_tensor) &&
          tensor_quantization_supported(output_tensor) &&
          operation->conv.dilation_width_factor == 1 &&
          operation->conv.dilation_height_factor == 1)
         supported = true;

      break;
   }
   case PIPE_ML_OPERATION_TYPE_ADD: {
      struct pipe_tensor *input_tensor = operation->input_tensors[0];
      struct pipe_tensor *input2_tensor = operation->input_tensors[1];
      struct pipe_tensor *output_tensor = operation->output_tensors[0];

      supported = input_tensor->data == NULL &&
                  input2_tensor->data == NULL &&
                  input_tensor->type_size == 1 &&
                  input2_tensor->type_size == 1 &&
                  output_tensor->type_size == 1 &&
                  !input_tensor->is_signed &&
                  !input2_tensor->is_signed &&
                  !memcmp(input_tensor->dims, input2_tensor->dims,
                          sizeof(input_tensor->dims)) &&
                  !operation->add.relu;
      break;
   }
   case PIPE_ML_OPERATION_TYPE_POOLING: {
      struct pipe_tensor *input_tensor = operation->input_tensors[0];
      struct pipe_tensor *output_tensor = operation->output_tensors[0];
      unsigned filter_width = operation->pooling.filter_width;
      unsigned filter_height = operation->pooling.filter_height;

      /* Padding is excluded from the average, which a convolution can't do */
      supported = operation->pooling.type == PIPE_ML_POOLING_TYPE_AVG &&
                  input_tensor->dims[3] == output_tensor->dims[3] &&
                  tensor_quantization_supported(input_tensor) &&
                  tensor_quantization_supported(output_tensor) &&
                  filter_width == filter_height &&
                  filter_width <= 31 &&
                  filter_width % 2 == 1 &&
                  operation->pooling.stride_x == operation->pooling.stride_y &&
                  operation->pooling.padding_top == 0 &&
                  operation->pooling.padding_bottom == 0 &&
                  operation->pooling.padding_left == 0 &&
                  operation->pooling.padding_right == 0;
      break;
   }
   default:
      supported = false;
   }

   return supported;
}

/* Keep single-job runtime under the kernel's 500 ms timeout. */
#define RKT_MAX_TASKS_PER_JOB 256
#define RKT_MAX_MACS_PER_JOB  (4ULL * 1000 * 1000 * 1000)

static uint64_t
estimate_op_macs(const struct rkt_operation *op)
{
   uint64_t elems = (uint64_t)op->output.width * op->output.height *
                    op->output.channels;
   if (op->type != RKT_OPERATION_TYPE_CONVOLUTION)
      return elems;

   uint64_t macs = elems * op->conv.weights_width * op->conv.weights_height;
   if (!op->conv.depthwise)
      macs *= op->input.channels;
   return macs;
}

static bool
handle_array_contains(const struct util_dynarray *arr, uint32_t handle)
{
   util_dynarray_foreach (arr, uint32_t, h) {
      if (*h == handle)
         return true;
   }
   return false;
}

static void
handle_array_add_unique(struct util_dynarray *arr, uint32_t handle)
{
   if (!handle_array_contains(arr, handle))
      util_dynarray_append(arr, handle);
}

static bool
append_coalesced_job(struct rkt_ml_subgraph *subgraph,
                     unsigned start_op, unsigned end_op)
{
   struct util_dynarray in_handles = UTIL_DYNARRAY_INIT;
   struct util_dynarray out_handles = UTIL_DYNARRAY_INIT;
   struct util_dynarray ktasks = UTIL_DYNARRAY_INIT;
   uint32_t *in_bo_handles = NULL;
   uint32_t *out_bo_handles = NULL;
   struct drm_rocket_task *tasks = NULL;
   bool ok = false;

   for (unsigned i = start_op; i < end_op; i++) {
      struct rkt_operation *op =
         util_dynarray_element(&subgraph->operations, struct rkt_operation, i);
      uint32_t output_handle = rkt_get_tensor(subgraph, op->output.index)->handle;
      handle_array_add_unique(&out_handles, output_handle);
   }

   for (unsigned i = start_op; i < end_op; i++) {
      struct rkt_operation *op =
         util_dynarray_element(&subgraph->operations, struct rkt_operation, i);
      uint32_t input_handle = rkt_get_tensor(subgraph, op->input.index)->handle;
      if (!handle_array_contains(&out_handles, input_handle))
         handle_array_add_unique(&in_handles, input_handle);

      if (op->input2.index != -1) {
         uint32_t add_handle = rkt_get_tensor(subgraph, op->input2.index)->handle;
         if (!handle_array_contains(&out_handles, add_handle))
            handle_array_add_unique(&in_handles, add_handle);
      }

      util_dynarray_foreach (&op->tasks, struct split_task, task) {
         struct drm_rocket_task ktask = {
            .regcmd = task->regcfg_addr,
            .regcmd_count = task->regcfg_amount,
         };
         util_dynarray_append(&ktasks, ktask);
      }
   }

   unsigned in_count = util_dynarray_num_elements(&in_handles, uint32_t);
   unsigned out_count = util_dynarray_num_elements(&out_handles, uint32_t);
   unsigned task_count =
      util_dynarray_num_elements(&ktasks, struct drm_rocket_task);

   if (task_count == 0) {
      ok = true;
      goto out;
   }

   if (in_count > 0) {
      in_bo_handles = malloc(in_count * sizeof(uint32_t));
      if (!in_bo_handles)
         goto out;
      memcpy(in_bo_handles, util_dynarray_begin(&in_handles),
             in_count * sizeof(uint32_t));
   }

   if (out_count > 0) {
      out_bo_handles = malloc(out_count * sizeof(uint32_t));
      if (!out_bo_handles)
         goto out;
      memcpy(out_bo_handles, util_dynarray_begin(&out_handles),
             out_count * sizeof(uint32_t));
   }

   tasks = malloc(task_count * sizeof(*tasks));
   if (!tasks)
      goto out;
   memcpy(tasks, util_dynarray_begin(&ktasks), task_count * sizeof(*tasks));

   struct drm_rocket_job job = {
      .task_struct_size = sizeof(struct drm_rocket_task),
      .in_bo_handles = (uint64_t)(uintptr_t)in_bo_handles,
      .in_bo_handle_count = in_count,
      .out_bo_handles = (uint64_t)(uintptr_t)out_bo_handles,
      .out_bo_handle_count = out_count,
      .tasks = (uint64_t)(uintptr_t)tasks,
      .task_count = task_count,
   };
   util_dynarray_append(&subgraph->jobs, job);
   in_bo_handles = NULL;
   out_bo_handles = NULL;
   tasks = NULL;
   ok = true;

out:
   free(in_bo_handles);
   free(out_bo_handles);
   free(tasks);
   util_dynarray_fini(&in_handles);
   util_dynarray_fini(&out_handles);
   util_dynarray_fini(&ktasks);
   return ok;
}

static bool
build_jobs(struct rkt_ml_subgraph *subgraph)
{
   unsigned num_ops =
      util_dynarray_num_elements(&subgraph->operations, struct rkt_operation);
   if (num_ops == 0)
      return true;

   unsigned batch_start = 0;
   unsigned batch_tasks = 0;
   uint64_t batch_macs = 0;

   for (unsigned i = 0; i < num_ops; i++) {
      struct rkt_operation *op =
         util_dynarray_element(&subgraph->operations, struct rkt_operation, i);
      unsigned op_tasks =
         util_dynarray_num_elements(&op->tasks, struct split_task);
      uint64_t op_macs = estimate_op_macs(op);

      if (batch_tasks > 0 &&
          (batch_tasks + op_tasks > RKT_MAX_TASKS_PER_JOB ||
           batch_macs + op_macs > RKT_MAX_MACS_PER_JOB)) {
         if (!append_coalesced_job(subgraph, batch_start, i))
            return false;
         batch_start = i;
         batch_tasks = 0;
         batch_macs = 0;
      }

      batch_tasks += op_tasks;
      batch_macs += op_macs;

      /* Flush on external outputs so read_outputs() can overlap with the NPU. */
      if (op->output.is_external_output) {
         if (!append_coalesced_job(subgraph, batch_start, i + 1))
            return false;
         batch_start = i + 1;
         batch_tasks = 0;
         batch_macs = 0;
      }
   }

   if (batch_tasks > 0)
      return append_coalesced_job(subgraph, batch_start, num_ops);

   return true;
}

struct pipe_ml_subgraph *
rkt_ml_subgraph_create(struct pipe_ml_device *pdevice,
                       const struct pipe_ml_operation *poperations,
                       unsigned count)
{
   struct rkt_screen *screen = rkt_ml_device_screen(pdevice);
   struct rkt_ml_device *dev = rkt_ml_device(pdevice);
   struct rkt_ml_subgraph *subgraph;
   unsigned tensor_count;

   if (!dev->context)
      dev->context = screen->pscreen.context_create(&screen->pscreen, NULL, 0);

   subgraph = calloc(1, sizeof(*subgraph));
   subgraph->base.device = pdevice;
   subgraph->context = dev->context;

   tensor_count = count_tensors(poperations, count);
   subgraph->tensors = UTIL_DYNARRAY_INIT;
   subgraph->operations = UTIL_DYNARRAY_INIT;
   subgraph->jobs = UTIL_DYNARRAY_INIT;
   if (!util_dynarray_resize(&subgraph->tensors, struct pipe_resource *,
                             tensor_count))
      return NULL;
   memset(util_dynarray_begin(&subgraph->tensors), 0, subgraph->tensors.size);

   /* Lower */
   rkt_lower_graph(subgraph, poperations, count);

   /* Create input and output tensors */
   util_dynarray_foreach (&subgraph->operations, struct rkt_operation,
                          operation) {
      create_tensor(subgraph, operation->input.index,
                    calc_raw_size(&operation->input));

      if (operation->input2.index != -1)
         create_tensor(subgraph, operation->input2.index,
                       calc_raw_size(&operation->input2));

      if (rkt_get_tensor(subgraph, operation->output.index) == NULL) {
         create_tensor(subgraph, operation->output.index,
                       calc_raw_size(&operation->output));
      }
   }

   /* Compile */
   util_dynarray_foreach (&subgraph->operations, struct rkt_operation,
                          operation) {
      rkt_split_tasks(subgraph, operation);
      compile_operation(subgraph, operation);
   }

   if (!build_jobs(subgraph)) {
      rkt_ml_subgraph_destroy(pdevice, &subgraph->base);
      return NULL;
   }

   return &subgraph->base;
}

static void
convert_input_nhwc_to_nc1hwc0(uint8_t *restrict dst_base,
                              const uint8_t *restrict src_base,
                              unsigned width, unsigned height,
                              unsigned channels, uint8_t zero_point)
{
   const uint64_t flip = 0x8080808080808080ULL;
   size_t pixels = (size_t)width * height;
   unsigned full_groups = channels / FEATURE_ATOMIC_SIZE;
   unsigned rem = channels % FEATURE_ATOMIC_SIZE;

   for (unsigned u = 0; u < full_groups; u++) {
      uint8_t *dst = dst_base + (size_t)u * pixels * FEATURE_ATOMIC_SIZE;
      const uint8_t *src = src_base + (size_t)u * FEATURE_ATOMIC_SIZE;
      for (size_t p = 0; p < pixels; p++) {
         uint64_t v0, v1;
         memcpy(&v0, src, 8);
         memcpy(&v1, src + 8, 8);
         v0 ^= flip;
         v1 ^= flip;
         memcpy(dst, &v0, 8);
         memcpy(dst + 8, &v1, 8);
         src += channels;
         dst += FEATURE_ATOMIC_SIZE;
      }
   }

   if (rem) {
      uint8_t pad = (uint8_t)(zero_point ^ 0x80);
      uint64_t pad8 = (uint64_t)pad * 0x0101010101010101ULL;
      uint8_t *dst =
         dst_base + (size_t)full_groups * pixels * FEATURE_ATOMIC_SIZE;
      const uint8_t *src =
         src_base + (size_t)full_groups * FEATURE_ATOMIC_SIZE;

      if (rem == 3) {
#if UTIL_ARCH_LITTLE_ENDIAN
         uint64_t pad_lo_mask = pad8 & ~0xffffffULL;
         for (size_t p = 0; p < pixels; p++) {
            uint64_t v0 = pad_lo_mask |
                          (uint64_t)(uint8_t)(src[0] ^ 0x80) |
                          ((uint64_t)(uint8_t)(src[1] ^ 0x80) << 8) |
                          ((uint64_t)(uint8_t)(src[2] ^ 0x80) << 16);
            memcpy(dst, &v0, 8);
            memcpy(dst + 8, &pad8, 8);
            src += channels;
            dst += FEATURE_ATOMIC_SIZE;
         }
#else
         for (size_t p = 0; p < pixels; p++) {
            memcpy(dst, &pad8, 8);
            memcpy(dst + 8, &pad8, 8);
            dst[0] = src[0] ^ 0x80;
            dst[1] = src[1] ^ 0x80;
            dst[2] = src[2] ^ 0x80;
            src += channels;
            dst += FEATURE_ATOMIC_SIZE;
         }
#endif
      } else {
         for (size_t p = 0; p < pixels; p++) {
            memcpy(dst, &pad8, 8);
            memcpy(dst + 8, &pad8, 8);
            for (unsigned c = 0; c < rem; c++)
               dst[c] = src[c] ^ 0x80;
            src += channels;
            dst += FEATURE_ATOMIC_SIZE;
         }
      }
   }
}

static void
convert_output_nc1hwc0_to_nhwc(uint8_t *restrict dst_base,
                               const uint8_t *restrict src_base,
                               unsigned width, unsigned height,
                               unsigned channels)
{
   const uint64_t flip = 0x8080808080808080ULL;
   size_t pixels = (size_t)width * height;
   unsigned full_groups = channels / FEATURE_ATOMIC_SIZE;
   unsigned rem = channels % FEATURE_ATOMIC_SIZE;

   for (size_t p = 0; p < pixels; p++) {
      uint8_t *dst = dst_base + p * channels;
      for (unsigned g = 0; g < full_groups; g++) {
         const uint8_t *src =
            src_base + (g * pixels + p) * FEATURE_ATOMIC_SIZE;
         uint64_t v0, v1;
         memcpy(&v0, src, 8);
         memcpy(&v1, src + 8, 8);
         v0 ^= flip;
         v1 ^= flip;
         memcpy(dst, &v0, 8);
         memcpy(dst + 8, &v1, 8);
         dst += FEATURE_ATOMIC_SIZE;
      }
      if (rem) {
         const uint8_t *src =
            src_base + (full_groups * pixels + p) * FEATURE_ATOMIC_SIZE;
         for (unsigned c = 0; c < rem; c++)
            dst[c] = src[c] ^ 0x80;
      }
   }
}

void
rkt_ml_subgraph_invoke(struct pipe_context *pcontext,
                       struct pipe_ml_subgraph *psubgraph,
                       unsigned inputs_count, unsigned input_idxs[],
                       void *inputs[], bool is_signed[])
{
   struct rkt_screen *screen = rkt_screen(pcontext->screen);
   struct rkt_ml_subgraph *subgraph = (struct rkt_ml_subgraph *)(psubgraph);
   int ret;

   DBG("Processing input\n");

   for (int i = 0; i < inputs_count; i++) {
      const struct rkt_feature_map *tensor_map;
      struct rkt_operation *operation =
         find_first_reader(subgraph, input_idxs[i], &tensor_map);
      struct pipe_resource *input =
         &rkt_get_tensor(subgraph, input_idxs[i])->base;
      unsigned input_channels = tensor_map->channels;

      struct rkt_resource *input_tensor =
         rkt_get_tensor(subgraph, tensor_map->index);
      if (is_raw_input(operation, tensor_map)) {
         pipe_buffer_copy(pcontext, &input_tensor->base, input, 0, 0,
                          pipe_buffer_size(input));
      } else {
         unsigned input_width = tensor_map->width;
         unsigned input_height = tensor_map->height;
         unsigned zero_point = tensor_map->zero_point;
         struct pipe_transfer *transfer_out;
         uint8_t(*input_in)[input_height][input_channels] = inputs[i];
         uint8_t *map = pipe_buffer_map(pcontext, &input_tensor->base,
                                        PIPE_MAP_WRITE, &transfer_out);

         DBG("Converting data\n");

         /*
          * From the NVDLA docs: "For int8, one element of data refers to an 8-bit
          * signed integer." But only when transposing do we seem to need to
          * convert to signed. The DMA unit seems to be able to convert from
          * unsigned to signed though.
          */
         if (input_channels == 1 &&
             operation->type == RKT_OPERATION_TYPE_CONVOLUTION &&
             tensor_map == &operation->input) {
            unsigned n = 0;
            for (int x = 0; x < input_width; x++) {
               for (int y = 0; y < MAX2(input_height, FEATURE_ATOMIC_SIZE); y++) {
                  if (y < input_height)
                     map[n++] = input_in[x][y][0];
                  else
                     map[n++] = zero_point;
               }
            }
         } else {
            convert_input_nhwc_to_nc1hwc0(map, inputs[i], input_width,
                                          input_height, input_channels,
                                          zero_point);
         }

         if (DBG_ENABLED(ROCKET_DBG_DUMP_BOS))
            rkt_dump_buffer(map, "input", 0, 0, 0,
                            rkt_get_tensor(subgraph, input_idxs[i])->bo_size);

         DBG("Converted data\n");

         pipe_buffer_unmap(pcontext, transfer_out);
      }
   }
   DBG("Processed input\n");

   DBG("Submitting graph\n");

   unsigned job_count =
      util_dynarray_num_elements(&subgraph->jobs, struct drm_rocket_job);
   if (job_count > 0) {
      struct drm_rocket_submit submit = {0};
      submit.job_struct_size = sizeof(struct drm_rocket_job);
      submit.jobs = (uint64_t)(uintptr_t)util_dynarray_begin(&subgraph->jobs);
      submit.job_count = job_count;

      ret = drmIoctl(screen->fd, DRM_IOCTL_ROCKET_SUBMIT, &submit);
      assert(ret == 0);
   }

   DBG("Submitted graph\n");
}

void
rkt_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                             struct pipe_ml_subgraph *psubgraph,
                             unsigned outputs_count,
                             unsigned output_idxs[], void *outputs[],
                             bool is_signed[])
{
   struct rkt_ml_subgraph *subgraph = (struct rkt_ml_subgraph *)(psubgraph);

   DBG("Processing output\n");

   for (int i = 0; i < outputs_count; i++) {

      struct rkt_operation *operation =
         rkt_find_producer(subgraph, output_idxs[i]);
      struct rkt_resource *output_tensor =
         rkt_get_tensor(subgraph, output_idxs[i]);
      struct pipe_transfer *transfer = NULL;
      uint8_t *raw_output;

      DBG("Before pipe_buffer_map\n");
      raw_output = pipe_buffer_map(pcontext, &output_tensor->base, PIPE_MAP_READ,
                                   &transfer);
      DBG("After pipe_buffer_map\n");

      DBG("Converting data\n");

      if (DBG_ENABLED(ROCKET_DBG_DUMP_BOS))
         rkt_dump_buffer(raw_output, "output", 0, 0, 0, output_tensor->bo_size);

      convert_output_nc1hwc0_to_nhwc(outputs[i], raw_output,
                                     operation->output.width,
                                     operation->output.height,
                                     operation->output.channels);

      DBG("Converted data\n");

      pipe_buffer_unmap(pcontext, transfer);
   }

   DBG("Processed output\n");
}

static void
free_operation(struct rkt_operation *operation)
{
   util_dynarray_fini(&operation->tasks);
   pipe_resource_reference(&operation->regcmd, NULL);

   switch (operation->type) {
   case RKT_OPERATION_TYPE_CONVOLUTION:
      pipe_resource_reference(&operation->conv.weights, NULL);
      pipe_resource_reference(&operation->conv.biases, NULL);
      break;
   case RKT_OPERATION_TYPE_ELTWISE:
      break;
   default:
      UNREACHABLE("Unsupported operation type");
   }
}

void
rkt_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                        struct pipe_ml_subgraph *psubgraph)
{
   struct rkt_ml_subgraph *subgraph = (struct rkt_ml_subgraph *)(psubgraph);

   util_dynarray_foreach (&subgraph->jobs, struct drm_rocket_job, job) {
      free((void *)(uintptr_t)job->in_bo_handles);
      free((void *)(uintptr_t)job->out_bo_handles);
      free((void *)(uintptr_t)job->tasks);
   }
   util_dynarray_fini(&subgraph->jobs);

   util_dynarray_foreach (&subgraph->operations, struct rkt_operation, operation)
      free_operation(operation);
   util_dynarray_fini(&subgraph->operations);

   util_dynarray_foreach (&subgraph->tensors, struct pipe_resource *, tensor)
      if (tensor)
         pipe_resource_reference(tensor, NULL);
   util_dynarray_fini(&subgraph->tensors);

   free(subgraph);
}
