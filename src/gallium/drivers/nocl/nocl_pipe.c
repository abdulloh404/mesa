/*
 * Copyright © 2025 Karol Herbst
 * SPDX-License-Identifier: MIT
 */

#include "nocl_private.h"
#include "compiler/nir_to_ptx.h"
#include "util/blob.h"
#include "util/disk_cache.h"
#include "util/helpers.h"
#include "util/mesa-blake3.h"
#include "util/u_debug.h"
#include "util/u_screen.h"
#include "util/u_transfer.h"

#include "git_sha1.h"
#include "nir.h"
#include "nir_serialize.h"

/* clang-format off */
static const struct debug_named_value nocl_debug_options[] = {
   {"nir",         NOCL_DBG_NIR,         "Dump the generated NIRs"},
   {"ptx",         NOCL_DBG_PTX,         "Dump the PTX and compiler info messages"},
   {"jit_no_opts", NOCL_DBG_JIT_NO_OPTS, "Disables all JIT optimizations"},
   {"verbose",     NOCL_DBG_VERBOSE,     "Enables verbose logging"},
   DEBUG_NAMED_VALUE_END
};
/* clang-format on */

static void
nocl_bind_compute_state(struct pipe_context *pctx, void *cso)
{
   struct nocl_context *ctx = nocl_context(pctx);
   ctx->prog = nocl_program(cso);
}

static void
nocl_bind_sampler_states(struct pipe_context *pctx,
                         mesa_shader_stage shader,
                         unsigned start_slot, unsigned num_samplers,
                         void **samplers)
{
   assert(!num_samplers);
}

static void *
nocl_buffer_map(struct pipe_context *pctx,
                struct pipe_resource *pres,
                unsigned level,
                unsigned usage,  /* a combination of PIPE_MAP_x */
                const struct pipe_box *box,
                struct pipe_transfer **out_transfer)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   struct nocl_buffer *res = nocl_buffer(pres);
   struct nocl_transfer *xfer = CALLOC_STRUCT(nocl_transfer);
   bool sync = !(usage & PIPE_MAP_UNSYNCHRONIZED);

   if (!xfer)
      return NULL;

   void *ptr;
   if (pres->usage & PIPE_USAGE_STAGING) {
      ptr = res->ptr + box->x;
   } else {
      if (NOCL_CALL(cuMemAllocHost_v2(&xfer->ptr, box->width)))
         goto err_alloc_host;

      if (!(usage & (PIPE_MAP_DISCARD_WHOLE_RESOURCE | PIPE_MAP_DISCARD_RANGE))) {
         if (NOCL_CALL(cuMemcpyDtoHAsync_v2(xfer->ptr, res->dptr + box->x, box->width, ctx->cu_stream)))
            goto err_copy_host;
      }

      ptr = xfer->ptr;
   }

   if (sync)
      NOCL_CALL(cuStreamSynchronize(ctx->cu_stream));

   *out_transfer = &xfer->base;
   xfer->base = (struct pipe_transfer) {
      .box = *box,
      .level = level,
      .resource = pres,
      .usage = usage,
   };

   return ptr;

err_copy_host:
   NOCL_CALL(cuMemFreeHost(xfer->ptr));
err_alloc_host:
   FREE(xfer);
   return NULL;
}

static void
nocl_buffer_subdata(struct pipe_context *pctx,
                    struct pipe_resource *pres,
                    unsigned usage,
                    unsigned offset,
                    unsigned size,
                    const void *data)
{
   nocl_context_and_make_current(pctx);
   struct nocl_buffer *res = nocl_buffer(pres);
   NOCL_CALL(cuMemcpyHtoD_v2(res->dptr + offset, data, size));
}

static void
nocl_buffer_unmap(struct pipe_context *pctx,
                  struct pipe_transfer *pxfer)
{
   struct nocl_transfer *xfer = nocl_transfer(pxfer);
   struct nocl_buffer *res = nocl_buffer(pxfer->resource);

   if (!(res->base.usage & PIPE_USAGE_STAGING)) {
      nocl_context_and_make_current(pctx);
      if (pxfer->usage & PIPE_MAP_WRITE) {
         /* TODO: use async and delay freeing the host alloc until finish? */
         NOCL_CALL(cuMemcpyHtoD_v2(res->dptr + pxfer->box.x, xfer->ptr, pxfer->box.width));
      }

      NOCL_CALL(cuMemFreeHost(xfer->ptr));
   }

   FREE(xfer);
}

static void
nocl_clear_buffer(struct pipe_context *pctx,
                  struct pipe_resource *pres,
                  unsigned offset,
                  unsigned size,
                  const void *clear_value,
                  int clear_value_size)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   struct nocl_buffer *res = nocl_buffer(pres);
   CUdeviceptr ptr = res->dptr + offset;

   uint32_t clamped;

   if (clear_value_size > 4) {
      if (util_lower_clearsize_to_dword(clear_value, &clear_value_size, &clamped))
         clear_value = &clamped;
   }

   switch (clear_value_size) {
   case 1:
      NOCL_CALL(cuMemsetD8Async(ptr, *(uint8_t*)clear_value, size, ctx->cu_stream));
      break;
   case 2:
      NOCL_CALL(cuMemsetD16Async(ptr, *(uint16_t*)clear_value, size / 2, ctx->cu_stream));
      break;
   case 4:
      NOCL_CALL(cuMemsetD32Async(ptr, *(uint32_t*)clear_value, size / 4, ctx->cu_stream));
      break;
   default:
      /* TODO: accelerate */
      u_default_clear_buffer(pctx, pres, offset, size, clear_value, clear_value_size);
      break;
   }
}

static void
nocl_context_destroy(struct pipe_context *pctx)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   NOCL_CALL(cuEventDestroy_v2(ctx->cu_timestamp_start));
   NOCL_CALL(cuStreamSynchronize(ctx->cu_stream));
   NOCL_CALL(cuStreamDestroy_v2(ctx->cu_stream));
   ralloc_free(ctx);
}

static struct nocl_program *
nocl_compile_nir(struct nocl_screen *nocl, nir_shader *nir)
{
   const char *kernel_name = nir_shader_get_entrypoint(nir)->function->name;
   CUlinkState cu_linker = NULL;
   void *cubin = NULL;
   cache_key key;

   struct nocl_program *prog = rzalloc(nocl, struct nocl_program);
   if (!prog)
      return NULL;

   unsigned int threads;
   if (nir->info.workgroup_size_variable) {
      threads = nir->info.cs.workgroup_size_hint[0]
         * nir->info.cs.workgroup_size_hint[1]
         * nir->info.cs.workgroup_size_hint[2];
   } else {
      threads = nir->info.workgroup_size[0]
         * nir->info.workgroup_size[1]
         * nir->info.workgroup_size[2];
   }

   if (nocl->disk_cache) {
      struct blob blob;
      size_t size;

      blob_init(&blob);
      nir_serialize(&blob, nir, false);
      disk_cache_compute_key(nocl->disk_cache, blob.data, blob.size, key);
      blob_finish(&blob);

      cubin = disk_cache_get(nocl->disk_cache, key, &size);
   }

   if (!cubin) {
      NIR_PASS(_, nir, nocl_nir_lower_cf);
      nir_foreach_function_impl(impl, nir) {
         nir_metadata_require(impl, nir_metadata_block_index);
      }

      if (nocl->debug & NOCL_DBG_NIR)
         nir_print_shader(nir, stdout);

      char *error_log = CALLOC(1, NOCL_COMPILER_LOG_SIZE);
      if (!error_log)
         goto out_err;

      char *info_log = CALLOC(1, NOCL_COMPILER_LOG_SIZE);
      if (!info_log) {
         FREE(error_log);
         goto out_err;
      }

      /* TODO: better occupancy calculation, e.g. take shared_memory usage into account */
      CUjit_option options[] = {
         CU_JIT_TARGET_FROM_CUCONTEXT,
         CU_JIT_INFO_LOG_BUFFER,
         CU_JIT_INFO_LOG_BUFFER_SIZE_BYTES,
         CU_JIT_ERROR_LOG_BUFFER,
         CU_JIT_ERROR_LOG_BUFFER_SIZE_BYTES,
         CU_JIT_LOG_VERBOSE,
         CU_JIT_OPTIMIZATION_LEVEL,
         CU_JIT_MAX_REGISTERS,
         CU_JIT_POSITION_INDEPENDENT_CODE,
         /* Keep last so we can skip setting it */
         CU_JIT_THREADS_PER_BLOCK,
      };

      void * values[] = {
         NULL,
         info_log,
         (void *)(uintptr_t)NOCL_COMPILER_LOG_SIZE,
         error_log,
         (void *)(uintptr_t)NOCL_COMPILER_LOG_SIZE,
         (void *)(nocl->debug & NOCL_DBG_VERBOSE ? 1ull : 0ull),
         (void *)(nocl->debug & NOCL_DBG_JIT_NO_OPTS ? 0ull : 4ull),
         (void *)255,
         (void *)0,
         (void *)(uintptr_t)threads,
      };
      STATIC_ASSERT(ARRAY_SIZE(options) == ARRAY_SIZE(values));

      unsigned num_options = ARRAY_SIZE(options);
      if (threads == 0)
         num_options -= 1;

      struct NirToPtxOptions ptx_options = {
         .target_sm = nocl->sm,
         .target_ptx = nocl->ptx,
      };
      struct NirToPtxOutput ptx = nir_to_ptx(nir, ptx_options);
      if (nocl->debug & NOCL_DBG_PTX)
         printf("PTX input:\n%s\n", ptx.ptx);

      size_t cubin_size;
      NOCL_CALL(cuLinkCreate_v2(num_options, options, values, &cu_linker));
      if (!NOCL_CALL(cuLinkAddData_v2(cu_linker, CU_JIT_INPUT_PTX, ptx.ptx, ptx.ptx_len, kernel_name, 0, NULL, NULL)))
         NOCL_CALL(cuLinkComplete(cu_linker, &cubin, &cubin_size));
      nir_to_ptx_free(ptx);

      if (nocl->debug & NOCL_DBG_PTX) {
         if (strlen(info_log))
            printf("PTXJIT info log:\n%s\n", info_log);
      }

      if (strlen(error_log))
         printf("PTXJIT error log:\n%s\n", error_log);

      FREE(info_log);
      FREE(error_log);

      if (!cubin)
         goto out_err;

      if (nocl->disk_cache)
         disk_cache_put(nocl->disk_cache, key, cubin, cubin_size, NULL);
   }

   prog->shared_size = nir->info.shared_size;

   CUjit_option options[] = {
      CU_JIT_TARGET_FROM_CUCONTEXT,
      CU_JIT_OPTIMIZATION_LEVEL,
      CU_JIT_MAX_REGISTERS,
      CU_JIT_POSITION_INDEPENDENT_CODE,
      /* Keep last so we can skip setting it */
      CU_JIT_THREADS_PER_BLOCK,
   };

   unsigned num_options = ARRAY_SIZE(options);
   if (threads == 0)
      num_options -= 1;

   void * values[] = {
      NULL,
      (void *)(nocl->debug & NOCL_DBG_JIT_NO_OPTS ? 0ull : 4ull),
      (void *)256,
      (void *)0,
      (void *)(uintptr_t)threads,
   };
   STATIC_ASSERT(ARRAY_SIZE(options) == ARRAY_SIZE(values));

   NOCL_CALL(cuModuleLoadDataEx(&prog->cu_mod, cubin, num_options, options, values));
   NOCL_CALL(cuModuleGetFunction(&prog->cu_func, prog->cu_mod, kernel_name));

   /* The linker owns the cubin, so destroy only after creating the lib object */
   if (cu_linker)
      NOCL_CALL(cuLinkDestroy(cu_linker));

out_err:
   return prog;
}

static void
nocl_delete_compute_state(struct pipe_context *, void *mod_ptr)
{
   struct nocl_program *prog = nocl_program(mod_ptr);
   NOCL_CALL(cuModuleUnload(prog->cu_mod));
   ralloc_free(prog);
}

static void *
nocl_create_compute_state(struct pipe_context *pctx,
                          const struct pipe_compute_state *comp)
{
   assert(comp->ir_type == PIPE_SHADER_IR_NIR);

   struct nocl_screen *nocl = nocl_screen_and_make_current(pctx->screen);
   nir_shader *nir = (void *)comp->prog;

   struct nocl_program *prog = nocl_compile_nir(nocl, nir);
   if (!prog->cu_mod || !prog->cu_func) {
      nocl_delete_compute_state(pctx, prog);
      prog = NULL;
      goto out_err;
   }

out_err:
   ralloc_free(nir);
   return prog;
}

static struct pipe_query *
nocl_create_query(struct pipe_context *pctx,
                  unsigned query_type,
                  unsigned index)
{
   assert(query_type == PIPE_QUERY_TIMESTAMP);
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);

   struct pipe_query *query = CALLOC_STRUCT(pipe_query);
   if (!query)
      return NULL;

   NOCL_CALL(cuEventCreate(&query->cu_event_base, CU_EVENT_DEFAULT));
   NOCL_CALL(cuEventCreate(&query->cu_event, CU_EVENT_BLOCKING_SYNC));
   if (!query->cu_event_base || !query->cu_event) {
      if (query->cu_event)
         NOCL_CALL(cuEventDestroy(query->cu_event));
      if (query->cu_event_base)
         NOCL_CALL(cuEventDestroy(query->cu_event_base));
      FREE(query);
      return NULL;
   }

   NOCL_CALL(cuEventRecord(query->cu_event_base, ctx->cu_stream));
   return query;
}

static void *
nocl_create_sampler_state(struct pipe_context *,
                          const struct pipe_sampler_state *)
{
   assert(false);
   return NULL;
}

static void
nocl_delete_sampler_state(struct pipe_context *, void *)
{
   assert(false);
}

static void
nocl_destroy_query(struct pipe_context *pipe,
                   struct pipe_query *query)
{
   NOCL_CALL(cuEventDestroy(query->cu_event));
   NOCL_CALL(cuEventDestroy(query->cu_event_base));
   FREE(query);
}

static bool
nocl_end_query(struct pipe_context *pctx, struct pipe_query *query)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   NOCL_CALL(cuEventRecord(query->cu_event, ctx->cu_stream));
   return true;
}

static void
nocl_flush(struct pipe_context *pctx,
           struct pipe_fence_handle **fence,
           unsigned flags)
{
   struct pipe_fence_handle *new_fence = CALLOC_STRUCT(pipe_fence_handle);
   if (!new_fence) {
      *fence = NULL;
      return;
   }

   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   if (NOCL_CALL(cuEventCreate(&new_fence->cu_event, CU_EVENT_BLOCKING_SYNC))) {
      *fence = NULL;
      FREE(new_fence);
   } else {
      NOCL_CALL(cuEventRecord(new_fence->cu_event, ctx->cu_stream));
      pipe_reference_init(&new_fence->ref, 1);
      *fence = new_fence;
   }
}

static void
nocl_get_compute_state_info(struct pipe_context *pctx, void *cso,
                            struct pipe_compute_state_object_info *info)
{
   struct nocl_screen *nocl = nocl_screen(pctx->screen);
   struct nocl_program *prog = nocl_program(cso);

   if (!prog)
      return;

   *info = (struct pipe_compute_state_object_info) {
      .max_threads = nocl->base.compute_caps.max_threads_per_block,
      .preferred_simd_size = nocl->base.caps.shader_subgroup_size,
      .simd_sizes = nocl->base.compute_caps.subgroup_sizes,
   };

   NOCL_CALL(cuFuncGetAttribute((int*)&info->private_memory, CU_FUNC_ATTRIBUTE_LOCAL_SIZE_BYTES, prog->cu_func));
   NOCL_CALL(cuFuncGetAttribute((int*)&info->max_threads, CU_FUNC_ATTRIBUTE_MAX_THREADS_PER_BLOCK, prog->cu_func));
}

static bool
nocl_get_query_result(struct pipe_context *pctx,
                      struct pipe_query *query,
                      bool wait,
                      union pipe_query_result *result)
{
   assert(wait);

   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   float time_base, time;

   /* In order to not lose precision over time, we'll use two event objects */
   NOCL_CALL(cuEventSynchronize(query->cu_event));
   NOCL_CALL(cuEventElapsedTime_v1(&time_base, ctx->cu_timestamp_start, query->cu_event_base));
   NOCL_CALL(cuEventElapsedTime_v1(&time, query->cu_event_base, query->cu_event));

   double hires_time_base = (double)time_base;
   double hires_time = (double)time;

   /* the resolution is 0.5us, so let's add half of that that just in case */
   result->u64 = ceil((hires_time_base + hires_time) * 1000000) + ctx->timestamp_start + 250;
   return true;
}

static void
nocl_launch_grid(struct pipe_context *pctx,
                 const struct pipe_grid_info *info)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   struct nocl_program *prog = ctx->prog;

   void *input[] = {
      CU_LAUNCH_PARAM_BUFFER_POINTER, (void *)ctx->kernel_input,
      CU_LAUNCH_PARAM_BUFFER_SIZE,    &ctx->kernel_input_size,
      CU_LAUNCH_PARAM_END
   };

   NOCL_CALL(cuLaunchKernel(
      prog->cu_func,
      info->grid[0], info->grid[1], info->grid[2],
      info->block[0], info->block[1], info->block[2],
      prog->shared_size + info->variable_shared_mem,
      ctx->cu_stream,
      NULL,
      input
   ));
}

static void
nocl_memory_barrier(struct pipe_context *, unsigned flags)
{
   // assert(false);
}

static void
nocl_resource_copy_region(struct pipe_context *pctx,
                          struct pipe_resource *pdst,
                          unsigned dst_level,
                          unsigned dstx, unsigned dsty, unsigned dstz,
                          struct pipe_resource *psrc,
                          unsigned src_level,
                          const struct pipe_box *src_box)
{
   struct nocl_context *ctx = nocl_context_and_make_current(pctx);
   struct nocl_buffer *src = nocl_buffer(psrc);
   struct nocl_buffer *dst = nocl_buffer(pdst);

   if (psrc->target == PIPE_BUFFER && pdst->target == PIPE_BUFFER) {
      NOCL_CALL(cuMemcpyAsync(dst->dptr + dstx, src->dptr + src_box->x, src_box->width, ctx->cu_stream));
   } else {
      assert(false);
   }
}

static void
nocl_sampler_view_destroy(struct pipe_context *ctx,
                          struct pipe_sampler_view *view)
{
   assert(false);
}

static void
nocl_sampler_view_release(struct pipe_context *ctx,
                          struct pipe_sampler_view *view)
{
   assert(false);
}

static void
nocl_set_constant_buffer(struct pipe_context *pctx,
                         mesa_shader_stage shader, uint index,
                         const struct pipe_constant_buffer *buf)
{
   struct nocl_context *ctx = nocl_context(pctx);
   assert(index == 0);
   assert(shader == MESA_SHADER_COMPUTE);

   if (buf) {
      assert(buf->buffer == NULL);
      assert(buf->buffer_offset == 0);

      if (buf->buffer_size > ctx->kernel_input_capacity) {
         ralloc_free(ctx->kernel_input);
         ctx->kernel_input = ralloc_size(ctx, buf->buffer_size);
      }

      ctx->kernel_input_size = buf->buffer_size;
      memcpy(ctx->kernel_input, buf->user_buffer, buf->buffer_size);
   } else {
      ctx->kernel_input_size = 0;
   }
}

static void
nocl_set_global_binding(struct pipe_context *pctx,
                        unsigned first, unsigned count,
                        struct pipe_resource **resources,
                        uint32_t **handles)
{
   if (!resources)
      return;

   for (unsigned i = 0; i < count; i++) {
      struct nocl_buffer *res = nocl_buffer(resources[i]);
      uint64_t handle;

      memcpy(&handle, handles[i], 8);
      handle += res->dptr;
      memcpy(handles[i], &handle, 8);
   }
}

static void
nocl_set_sampler_views(struct pipe_context *pctx,
                       mesa_shader_stage shader,
                       unsigned start_slot, unsigned num_views,
                       unsigned unbind_num_trailing_slots,
                       struct pipe_sampler_view **views)
{
   assert(!num_views);
}

static void
nocl_set_shader_images(struct pipe_context *pctx,
                       mesa_shader_stage shader,
                       unsigned start_slot, unsigned count,
                       unsigned unbind_num_trailing_slots,
                       const struct pipe_image_view *images)
{
   assert(!count);
}

static void *
nocl_texture_map(struct pipe_context *,
                 struct pipe_resource *resource,
                 unsigned level,
                 unsigned usage,  /* a combination of PIPE_MAP_x */
                 const struct pipe_box *,
                 struct pipe_transfer **out_transfer)
{
   assert(false);
   return NULL;
}

static void
nocl_texture_subdata(struct pipe_context *,
                     struct pipe_resource *,
                     unsigned level,
                     unsigned usage, /* a combination of PIPE_MAP_x */
                     const struct pipe_box *,
                     const void *data,
                     unsigned stride,
                     uintptr_t layer_stride)
{
   assert(false);
}

static void
nocl_texture_unmap(struct pipe_context *,
                   struct pipe_transfer *transfer)
{
   assert(false);
}

static struct pipe_context *
nocl_context_create(struct pipe_screen *pscreen, void *priv, unsigned flags)
{
   nocl_screen_and_make_current(pscreen);
   struct nocl_context *ctx = rzalloc(pscreen, struct nocl_context);

   ctx->base = (struct pipe_context) {
      .bind_compute_state = nocl_bind_compute_state,
      .bind_sampler_states = nocl_bind_sampler_states,
      .buffer_map = nocl_buffer_map,
      .buffer_subdata = nocl_buffer_subdata,
      .buffer_unmap = nocl_buffer_unmap,
      .clear_buffer = nocl_clear_buffer,
      .create_compute_state = nocl_create_compute_state,
      .create_query = nocl_create_query,
      .create_sampler_state = nocl_create_sampler_state,
      .delete_compute_state = nocl_delete_compute_state,
      .delete_sampler_state = nocl_delete_sampler_state,
      .destroy = nocl_context_destroy,
      .destroy_query = nocl_destroy_query,
      .end_query = nocl_end_query,
      .flush = nocl_flush,
      .get_compute_state_info = nocl_get_compute_state_info,
      .get_query_result = nocl_get_query_result,
      .launch_grid = nocl_launch_grid,
      .memory_barrier = nocl_memory_barrier,
      .resource_copy_region = nocl_resource_copy_region,
      .sampler_view_destroy = nocl_sampler_view_destroy,
      .sampler_view_release = nocl_sampler_view_release,
      .set_constant_buffer = nocl_set_constant_buffer,
      .set_global_binding = nocl_set_global_binding,
      .set_sampler_views = nocl_set_sampler_views,
      .set_shader_images = nocl_set_shader_images,
      .screen = pscreen,
      .texture_map = nocl_texture_map,
      .texture_subdata = nocl_texture_subdata,
      .texture_unmap = nocl_texture_unmap,
   };

   /* TODO: support multiple streams */
   ctx->cu_stream = NULL;
   // if (nocl_error(cuStreamCreate(&ctx->cu_stream, CU_STREAM_NON_BLOCKING))) {
   //    FREE(ctx);
   //    return NULL;
   // }

   NOCL_CALL(cuEventCreate(&ctx->cu_timestamp_start, CU_EVENT_BLOCKING_SYNC));
   NOCL_CALL(cuEventRecord(ctx->cu_timestamp_start, ctx->cu_stream));
   NOCL_CALL(cuEventSynchronize(ctx->cu_timestamp_start));
   /* Need to fetch the host time after waiting on the event */
   ctx->timestamp_start = pscreen->get_timestamp(pscreen);

   return &ctx->base;
}

static void
nocl_destroy(struct pipe_screen *pscreen)
{
   struct nocl_screen *nocl = nocl_screen_and_make_current(pscreen);
#if CUDA_VERSION >= 12090
   NOCL_CALL(cuLogsUnregisterCallback(nocl->verbose_handle));
#endif
   disk_cache_destroy(nocl->disk_cache);
   NOCL_CALL(cuCtxDestroy(nocl->cu_ctx));
   ralloc_free(nocl);
}

#if CUDA_VERSION >= 11040
static void
nocl_get_device_uuid(struct pipe_screen *pscreen, char *uuid)
{
   struct nocl_screen *nocl = nocl_screen(pscreen);
   CUuuid uuid_tmp;

   STATIC_ASSERT(sizeof(uuid_tmp.bytes) == PIPE_UUID_SIZE);
   NOCL_CALL(cuDeviceGetUuid_v2(&uuid_tmp, nocl->cu_dev));
   memcpy(uuid, uuid_tmp.bytes, PIPE_UUID_SIZE);
}
#endif

static void
nocl_get_driver_uuid(struct pipe_screen *screen, char *uuid)
{
   const char* nocl_driver = PACKAGE_VERSION MESA_GIT_SHA1;
   blake3_hasher blake3_ctx;
   uint8_t blake3[BLAKE3_KEY_LEN];

   _mesa_blake3_init(&blake3_ctx);
   _mesa_blake3_update(&blake3_ctx, nocl_driver, strlen(nocl_driver));
   _mesa_blake3_final(&blake3_ctx, blake3);

   memcpy(uuid, blake3, PIPE_UUID_SIZE);
}

static bool
nocl_fence_finish(struct pipe_screen *pscreen,
                  struct pipe_context *pctx,
                  struct pipe_fence_handle *fence,
                  uint64_t timeout)
{
   nocl_screen_and_make_current(pscreen);
   return !NOCL_CALL(cuEventSynchronize(fence->cu_event));
}

static void
nocl_fence_reference(struct pipe_screen *screen,
                     struct pipe_fence_handle **dst,
                     struct pipe_fence_handle *src)
{
   if (pipe_reference(*dst ? &(*dst)->ref : NULL,
                      src ? &src->ref : NULL)) {
      nocl_fence_finish(screen, NULL, *dst, OS_TIMEOUT_INFINITE);
      NOCL_CALL(cuEventDestroy_v2((*dst)->cu_event));
      FREE(*dst);
   }

   *dst = src;
}

static const char *
nocl_get_device_vendor(struct pipe_screen *)
{
   return "NVIDIA?";
}

static struct disk_cache *
nocl_get_disk_shader_cache(struct pipe_screen *pscreen)
{
   return nocl_screen(pscreen)->disk_cache;
}

static const char *
nocl_get_name(struct pipe_screen *pscreen)
{
   struct nocl_screen *nocl = nocl_screen(pscreen);
   return nocl->name;
}

static bool
nocl_is_format_supported(struct pipe_screen *,
                         enum pipe_format format,
                         enum pipe_texture_target target,
                         unsigned sample_count,
                         unsigned storage_sample_count,
                         unsigned bindings)
{
   return false;
}

static struct pipe_resource *
nocl_buffer_create(struct pipe_screen *pscreen,
                   const struct pipe_resource *template)
{
   nocl_screen_and_make_current(pscreen);
   struct nocl_buffer *cu_res = CALLOC_STRUCT_CL(nocl_buffer);
   if (!cu_res)
      return NULL;

   if (template->usage & PIPE_USAGE_STAGING) {
      if (NOCL_CALL(cuMemAllocHost_v2(&cu_res->ptr, template->width0))) {
         FREE(cu_res);
         return NULL;
      }
   } else {
      if (NOCL_CALL(cuMemAlloc_v2(&cu_res->dptr, template->width0))) {
         FREE(cu_res);
         return NULL;
      }
   }

   cu_res->base = *template;
   cu_res->base.screen = pscreen;
   pipe_reference_init(&cu_res->base.reference, 1);
   return &cu_res->base;
}

static struct pipe_resource *
nocl_resource_create(struct pipe_screen *pscreen,
                     const struct pipe_resource *template)
{
   if (template->target == PIPE_BUFFER)
      return nocl_buffer_create(pscreen, template);
   return NULL;
}

static void
nocl_resource_destroy(struct pipe_screen *pscreen,
                      struct pipe_resource *pres)
{
   if (pres->target == PIPE_BUFFER) {
      struct nocl_buffer *res = nocl_buffer(pres);
      if (pres->usage & PIPE_USAGE_STAGING) {
         NOCL_CALL(cuMemFreeHost(res->ptr));
      } else {
         NOCL_CALL(cuMemFree_v2(res->dptr));
      }
   }

   FREE(pres);
}

static struct pipe_resource *
nocl_resource_from_user_memory(struct pipe_screen *pscreen,
                               const struct pipe_resource *pres,
                               void *user_memory)
{
   /* TODO: use cuMemHostRegister */
   return NULL;
}

static uint64_t
nocl_resource_get_address(struct pipe_screen *pscreen,
                          struct pipe_resource *pres)
{
   STATIC_ASSERT(sizeof(CUdeviceptr) == sizeof(void *));
   assert(pres->target == PIPE_BUFFER);
   struct nocl_buffer *res = nocl_buffer(pres);
   return res->dptr;
}

#if CUDA_VERSION >= 12090
static void
nocl_log_callback(void *data, CUlogLevel logLevel, char *message, size_t length)
{
   UNUSED struct nocl_screen *nocl = data;
   printf("NOCL-VERBOSE: %s\n", message);
}
#endif

struct pipe_screen *
nocl_create_screen(struct cuda_pipe_loader_device *dev)
{
   CUdevice cu_dev = dev->dev;
   struct nocl_screen *nocl = rzalloc(NULL, struct nocl_screen);
   if (!nocl)
      return NULL;

   nocl->debug = debug_get_flags_option("NOCL_DEBUG", nocl_debug_options, 0);

#if CUDA_VERSION >= 12090
   if (nocl->debug & NOCL_DBG_VERBOSE)
      NOCL_CALL(cuLogsRegisterCallback(nocl_log_callback, nocl, &nocl->verbose_handle));
#endif

   NOCL_CALL(cuDeviceGetName(nocl->name, sizeof(nocl->name), cu_dev));
   if (NOCL_CALL(cuCtxCreate_v2(&nocl->cu_ctx, CU_CTX_SCHED_AUTO | CU_CTX_MAP_HOST, cu_dev))) {
#if CUDA_VERSION >= 12090
      NOCL_CALL(cuLogsUnregisterCallback(nocl->verbose_handle));
#endif
      ralloc_free(nocl);
      return NULL;
   }

   nocl->sm = debug_get_num_option("NOCL_SM_TARGET", 0);
   if (!nocl->sm) {
      int sm_tmp;
      NOCL_CALL(cuDeviceGetAttribute(&sm_tmp, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MAJOR, cu_dev));
      nocl->sm = sm_tmp * 10;
      NOCL_CALL(cuDeviceGetAttribute(&sm_tmp, CU_DEVICE_ATTRIBUTE_COMPUTE_CAPABILITY_MINOR, cu_dev));
      assert(sm_tmp < 10);
      nocl->sm |= sm_tmp;
   }

   nocl->ptx = debug_get_num_option("NOCL_PTX_VERSION", 0);
   if (!nocl->ptx) {
      /* We have to set the highest PTX version to the sm level we enable features upon
       * e.g. SM80+ enables fp16 min/max and subgroup reduce, therefore the highest PTX version we
       *      use is 7.0. If we'd start supporting `match`, we'd need to check for SM90 -> PTX 7.8
       */
      if (dev->cuda_version >= 11000)
         nocl->ptx = 70; /* SM80 */
      else if (dev->cuda_version >= 10000)
         nocl->ptx = 63; /* SM75 */
      else if (dev->cuda_version >= 9010)
         nocl->ptx = 61; /* SM72 */
      else if (dev->cuda_version >= 9000)
         nocl->ptx = 60; /* SM70 */
      else if (dev->cuda_version >= 8000)
         nocl->ptx = 50; /* SM60/SM61/SM62 */
      else if (dev->cuda_version >= 7500)
         nocl->ptx = 43; /* lop3 */
      else if (dev->cuda_version >= 7000)
         nocl->ptx = 42; /* SM53 */
      else if (dev->cuda_version >= 6500)
         nocl->ptx = 41;
   }

   {
      /* TODO: also check libcuda */
      const struct build_id_note *note = build_id_find_nhdr_for_addr(nocl_create_screen);
      assert(note && build_id_length(note) == 20); /* sha1 */
      const uint8_t *id_sha1 = build_id_data(note);
      assert(id_sha1);

      char timestamp[41];
      _mesa_sha1_format(timestamp, id_sha1);

      uint64_t driver_flags = 0;
      driver_flags |= nocl->sm;
      driver_flags |= nocl->ptx << 16;
      if (nocl->debug & NOCL_DBG_JIT_NO_OPTS)
         driver_flags |= BITFIELD64_BIT(32);

      nocl->disk_cache = disk_cache_create(
         nocl->name, timestamp, driver_flags
      );
   }

   nocl->cu_dev = cu_dev;
   nocl->base.context_create = nocl_context_create;
   nocl->base.destroy = nocl_destroy;
#if CUDA_VERSION >= 11040
   if (nocl_dispatch.cuDeviceGetUuid_v2)
      nocl->base.get_device_uuid = nocl_get_device_uuid;
#endif
   nocl->base.get_driver_uuid = nocl_get_driver_uuid;
   nocl->base.fence_finish = nocl_fence_finish;
   nocl->base.fence_reference = nocl_fence_reference;
   nocl->base.finalize_nir = nocl_finalize_nir;
   nocl->base.get_device_vendor = nocl_get_device_vendor;
   nocl->base.get_disk_shader_cache = nocl_get_disk_shader_cache;
   nocl->base.get_name = nocl_get_name;
   nocl->base.get_timestamp = u_default_get_timestamp;
   nocl->base.is_format_supported = nocl_is_format_supported;
   nocl->base.resource_create = nocl_resource_create;
   nocl->base.resource_destroy = nocl_resource_destroy;
   nocl->base.resource_from_user_memory = nocl_resource_from_user_memory;
   nocl->base.resource_get_address = nocl_resource_get_address;

   struct pipe_caps *caps = (void *)&nocl->base.caps;
   struct pipe_compute_caps *compute_caps = (void *)&nocl->base.compute_caps;
   struct pipe_shader_caps *shader_caps = (void *)&nocl->base.shader_caps[MESA_SHADER_COMPUTE];
   struct nir_shader_compiler_options *nir_options = nocl_get_nir_options(nocl);
   nocl->base.nir_options[MESA_SHADER_COMPUTE] = nir_options;

   caps->accelerated = true;
   caps->compute = true;
   caps->fp16 = nocl->sm >= 53;
   caps->int64 = true;
   caps->max_shader_buffer_size = INT32_MAX;
   caps->query_timestamp = true;
   caps->shader_clock = true;
   caps->shareable_shaders = true;
   if (nocl->sm >= 30 && nocl->ptx >= 60) {
      caps->shader_subgroup_supported_features = PIPE_SHADER_SUBGROUP_FEATURE_MASK;
      caps->shader_subgroup_supported_stages = MESA_SHADER_COMPUTE;
   }
   caps->timer_resolution = 500;

   NOCL_CALL(cuDeviceGetAttribute((int *)&caps->max_constant_buffer_size, CU_DEVICE_ATTRIBUTE_TOTAL_CONSTANT_MEMORY, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&caps->pci_group, CU_DEVICE_ATTRIBUTE_PCI_DOMAIN_ID, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&caps->pci_bus, CU_DEVICE_ATTRIBUTE_PCI_BUS_ID, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&caps->pci_device, CU_DEVICE_ATTRIBUTE_PCI_DEVICE_ID, cu_dev));
   caps->pci_function = 0;
   NOCL_CALL(cuDeviceGetAttribute((int *)&caps->shader_subgroup_size, CU_DEVICE_ATTRIBUTE_WARP_SIZE, cu_dev));

   shader_caps->fp16 = caps->fp16;
   shader_caps->max_const_buffer0_size = caps->max_constant_buffer_size;
   shader_caps->max_const_buffers = 8; // TODO: is there a query for it?
   shader_caps->supported_irs = 1 << PIPE_SHADER_IR_NIR;

   compute_caps->address_bits = nocl->sm < 20 ? 32 : 64;
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_clock_frequency, CU_DEVICE_ATTRIBUTE_CLOCK_RATE, cu_dev));
   compute_caps->max_clock_frequency /= 1000;
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_compute_units, CU_DEVICE_ATTRIBUTE_MULTIPROCESSOR_COUNT, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_threads_per_block, CU_DEVICE_ATTRIBUTE_MAX_THREADS_PER_BLOCK, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_block_size[0], CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_X, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_block_size[1], CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Y, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_block_size[2], CU_DEVICE_ATTRIBUTE_MAX_BLOCK_DIM_Z, cu_dev));
   size_t max_global_size;
   NOCL_CALL(cuDeviceTotalMem_v2(&max_global_size, cu_dev));
   compute_caps->max_global_size = max_global_size;
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_grid_size[0], CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_X, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_grid_size[1], CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Y, cu_dev));
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_grid_size[2], CU_DEVICE_ATTRIBUTE_MAX_GRID_DIM_Z, cu_dev));
   compute_caps->max_mem_alloc_size = INT32_MAX;
   NOCL_CALL(cuDeviceGetAttribute((int *)&compute_caps->max_local_size, CU_DEVICE_ATTRIBUTE_MAX_SHARED_MEMORY_PER_BLOCK, cu_dev));
   compute_caps->max_variable_threads_per_block = compute_caps->max_threads_per_block;

   if (nocl->sm >= 30) {
      compute_caps->max_subgroups = compute_caps->max_threads_per_block / caps->shader_subgroup_size;
      compute_caps->subgroup_sizes = caps->shader_subgroup_size;
   }

   return &nocl->base;
}
