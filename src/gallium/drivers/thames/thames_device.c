/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include "thames_device.h"
#include "thames_ml.h"

#include <errno.h>
#include <inttypes.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

#include "util/os_misc.h"
#include "util/os_mman.h"
#include "util/u_debug.h"
#include "util/u_inlines.h"
#include "util/u_transfer.h"

static const struct debug_named_value thames_debug_options[] = {
   {"dbg_msgs", THAMES_DBG_MSGS, "Print debug messages"},
   {"dump_bos", THAMES_DBG_DUMP_BOS,
    "write the kernel, the params and constants buffers and every host-edge "
    "tensor to the working directory after each run"},
   DEBUG_NAMED_VALUE_END};

DEBUG_GET_ONCE_FLAGS_OPTION(thames_debug, "THAMES_DEBUG", thames_debug_options, 0)
int thames_debug = 0;

static void
thames_destroy_screen(struct pipe_screen *pscreen)
{
   struct thames_screen *screen = thames_screen(pscreen);
   int fd = screen->fd;

   util_vma_heap_finish(&screen->va_heap);
   simple_mtx_destroy(&screen->va_lock);
   ralloc_free(screen);
   close(fd);
}

static void
thames_destroy_context(struct pipe_context *pctx)
{
   struct thames_context *ctx = thames_context(pctx);

   ralloc_free(ctx);
}

/*
 * Waits for the NPU to be done with the buffer and invalidates the CPU caches,
 * so that what the NPU wrote is visible to the CPU.
 *
 * PIPE_MAP_UNSYNCHRONIZED is deliberately not honoured: the wait and the cache
 * maintenance are the same operation for the kernel driver, and skipping it
 * would leave the CPU reading stale cache lines.
 */
static bool
thames_bo_prep(struct thames_screen *screen, struct thames_resource *rsc,
               unsigned usage)
{
   /* The timeout is absolute, so 0 is always in the past and makes the wait
    * return immediately, and INT64_MAX is as good as waiting forever.
    */
   struct drm_thames_bo_prep bo_prep = {
      .handle = rsc->handle,
      .timeout_ns = INT64_MAX,
   };

   if (usage & PIPE_MAP_DONTBLOCK)
      bo_prep.timeout_ns = 0;

   if (drmIoctl(screen->fd, DRM_IOCTL_THAMES_BO_PREP, &bo_prep) < 0) {
      const bool cannot_wait = usage & PIPE_MAP_DONTBLOCK;
      const bool timed_out = errno == ETIME || errno == ETIMEDOUT;
      const bool busy = errno == EBUSY;
      const char *error = strerror(errno);

      /* Only a caller that asked not to block can be told that the BO is
       * busy, and only then is a timeout an expected outcome. Anything else
       * is a real failure, and the callers of buffer_map() have no way of
       * reporting it, so it has to be logged here.
       */
      if (cannot_wait && (timed_out || busy)) {
         DBG("BO %u is still in use, not blocking for it\n", rsc->handle);
         return false;
      }

      mesa_loge("preparing BO %u for CPU access failed: %s", rsc->handle,
                error);
      return false;
   }

   return true;
}

/*
 * Maps the whole BO on first use and keeps the mapping until the resource is
 * destroyed, so that a transfer can only ever fail on the prep ioctl.
 */
static void *
thames_bo_map(struct thames_screen *screen, struct thames_resource *rsc)
{
   struct drm_thames_bo_mmap_offset bo_mmap_offset = {.handle = rsc->handle};
   void *map;
   int result;
   const int prot = PROT_READ | PROT_WRITE;

   if (rsc->map)
      return rsc->map;

   result = drmIoctl(screen->fd, DRM_IOCTL_THAMES_BO_MMAP_OFFSET,
                     &bo_mmap_offset);
   if (result < 0) {
      const char *error = strerror(errno);

      mesa_loge("getting the mmap offset of BO %u failed: %s", rsc->handle,
                error);
      return NULL;
   }

   map = os_mmap(NULL, rsc->bo_size, prot, MAP_SHARED, screen->fd,
                 bo_mmap_offset.offset);
   if (map == MAP_FAILED) {
      const uint64_t offset = bo_mmap_offset.offset;
      const char *error = strerror(errno);

      mesa_loge("mapping BO %u (offset 0x%" PRIx64 ", size %" PRIu64
                ") failed: %s",
                rsc->handle, offset, rsc->bo_size, error);
      return NULL;
   }

   rsc->map = map;

   return map;
}

static void *
thames_buffer_map(struct pipe_context *pctx, struct pipe_resource *prsc,
                  unsigned level, unsigned usage, const struct pipe_box *box,
                  struct pipe_transfer **out_transfer)
{
   struct thames_screen *screen = thames_screen(pctx->screen);
   struct thames_resource *rsc = thames_resource(prsc);
   struct pipe_transfer *transfer;
   uint8_t *map;
   const bool wrong_resource = prsc->target != PIPE_BUFFER || level != 0;
   const bool box_offset = box->y != 0 || box->z != 0;
   const bool box_sized = box->height != 1 || box->depth != 1;

   if (wrong_resource || box_offset || box_sized) {
      mesa_loge("only linear buffers can be mapped");
      return NULL;
   }

   transfer = rzalloc(NULL, struct pipe_transfer);

   transfer->level = level;
   transfer->usage = usage;
   transfer->box = *box;

   pipe_resource_reference(&transfer->resource, prsc);

   if (!thames_bo_prep(screen, rsc, usage))
      goto free_transfer;

   map = thames_bo_map(screen, rsc);
   if (!map)
      goto free_transfer;

   *out_transfer = transfer;

   return map + box->x;

free_transfer:
   pipe_resource_reference(&transfer->resource, NULL);
   ralloc_free(transfer);
   return NULL;
}

static void
thames_buffer_unmap(struct pipe_context *pctx, struct pipe_transfer *transfer)
{
   struct thames_screen *screen = thames_screen(pctx->screen);
   struct thames_resource *rsc = thames_resource(transfer->resource);

   if (transfer->usage & PIPE_MAP_WRITE) {
      /* Flush the CPU caches, so that what we wrote is visible to the NPU. */
      struct drm_thames_bo_fini bo_fini = {.handle = rsc->handle};

      if (drmIoctl(screen->fd, DRM_IOCTL_THAMES_BO_FINI, &bo_fini) < 0) {
         const char *error = strerror(errno);

         mesa_loge("flushing the caches of BO %u failed: %s", rsc->handle,
                   error);
      }
   }

   pipe_resource_reference(&transfer->resource, NULL);
   ralloc_free(transfer);
}

static struct pipe_context *
thames_create_context(struct pipe_screen *pscreen, void *priv, unsigned flags)
{
   struct thames_context *ctx = rzalloc(NULL, struct thames_context);
   struct pipe_context *pctx;

   pctx = &ctx->base;
   pctx->screen = pscreen;
   pctx->priv = priv;

   pctx->destroy = thames_destroy_context;

   pctx->buffer_map = thames_buffer_map;
   pctx->buffer_unmap = thames_buffer_unmap;
   pctx->buffer_subdata = u_default_buffer_subdata;

   pctx->ml_subgraph_invoke = thames_ml_subgraph_invoke;
   pctx->ml_subgraph_read_output = thames_ml_subgraph_read_outputs;

   return pctx;
}

static uint64_t
thames_va_alloc(struct thames_screen *screen, uint64_t size)
{
   uint64_t alignment;
   uint64_t address;

   if (!os_get_page_size(&alignment))
      alignment = 4096;

   simple_mtx_lock(&screen->va_lock);
   address = util_vma_heap_alloc(&screen->va_heap, size, alignment);
   simple_mtx_unlock(&screen->va_lock);

   return address;
}

static void
thames_va_free(struct thames_screen *screen, uint64_t address, uint64_t size)
{
   simple_mtx_lock(&screen->va_lock);
   util_vma_heap_free(&screen->va_heap, address, size);
   simple_mtx_unlock(&screen->va_lock);
}

static int
thames_bo_bind(struct thames_screen *screen, uint32_t handle, uint32_t flags,
               uint64_t dsp_va)
{
   struct drm_thames_bind_op op = {
      .handle = handle,
      .flags = flags,
      .dsp_va = dsp_va,
   };
   struct drm_thames_bo_bind bo_bind = {
      .ops = {
         .stride = sizeof(op),
         .count = 1,
         .array = (uintptr_t)&op,
      },
   };

   return drmIoctl(screen->fd, DRM_IOCTL_THAMES_BO_BIND, &bo_bind);
}

static void
thames_bo_close(struct thames_screen *screen, uint32_t handle)
{
   struct drm_gem_close gem_close = {.handle = handle};

   if (drmIoctl(screen->fd, DRM_IOCTL_GEM_CLOSE, &gem_close) < 0)
      mesa_loge("closing BO %u failed: %s", handle, strerror(errno));
}

static struct pipe_resource *
thames_resource_create(struct pipe_screen *pscreen,
                       const struct pipe_resource *templat)
{
   struct thames_screen *screen = thames_screen(pscreen);
   struct drm_thames_bo_create bo_create = {0};
   struct thames_resource *rsc;
   const bool wrong_target = templat->target != PIPE_BUFFER;
   const bool wrong_shape = templat->height0 != 1 || templat->depth0 != 1;
   const bool wrong_array = templat->array_size != 1;

   if (wrong_target || wrong_shape || wrong_array) {
      mesa_loge("only linear buffers can be allocated");
      return NULL;
   }

   rsc = rzalloc(NULL, struct thames_resource);

   rsc->base = *templat;
   rsc->base.screen = pscreen;
   pipe_reference_init(&rsc->base.reference, 1);

   bo_create.size = templat->width0;

   if (templat->flags & THAMES_RESOURCE_FLAG_EXECUTABLE)
      bo_create.flags |= DRM_THAMES_BO_EXECUTABLE;
   if (templat->flags & THAMES_RESOURCE_FLAG_READ_ONLY)
      bo_create.flags |= DRM_THAMES_BO_READ_ONLY;
   if (templat->flags & THAMES_RESOURCE_FLAG_CONTIGUOUS)
      bo_create.flags |= DRM_THAMES_BO_CONTIGUOUS;

   if (drmIoctl(screen->fd, DRM_IOCTL_THAMES_BO_CREATE, &bo_create) < 0) {
      const char *error = strerror(errno);

      mesa_loge("allocating a %u-byte BO failed: %s", templat->width0,
                error);
      ralloc_free(rsc);
      return NULL;
   }

   rsc->handle = bo_create.handle;
   rsc->bo_size = bo_create.size;

   rsc->iova = thames_va_alloc(screen, rsc->bo_size);
   if (!rsc->iova) {
      mesa_loge("no DSP address range left for a %" PRIu64 "-byte BO",
                rsc->bo_size);
      goto close_bo;
   }

   if (thames_bo_bind(screen, rsc->handle, 0, rsc->iova) < 0) {
      const char *error = strerror(errno);

      mesa_loge("binding BO %u at 0x%" PRIx64 " failed: %s", rsc->handle,
                rsc->iova, error);
      goto free_va;
   }

   DBG("allocated BO %u (%" PRIu64 " bytes) at 0x%" PRIx64 "\n",
       rsc->handle, rsc->bo_size, rsc->iova);

   return &rsc->base;

free_va:
   thames_va_free(screen, rsc->iova, rsc->bo_size);
close_bo:
   thames_bo_close(screen, rsc->handle);
   ralloc_free(rsc);
   return NULL;
}

static void
thames_resource_destroy(struct pipe_screen *pscreen,
                        struct pipe_resource *prsc)
{
   struct thames_screen *screen = thames_screen(pscreen);
   struct thames_resource *rsc = thames_resource(prsc);

   if (rsc->map && os_munmap(rsc->map, rsc->bo_size) < 0)
      mesa_loge("unmapping BO %u failed: %s", rsc->handle, strerror(errno));

   if (thames_bo_bind(screen, rsc->handle, DRM_THAMES_BIND_OP_UNBIND, 0) < 0)
      mesa_loge("unbinding BO %u failed: %s", rsc->handle, strerror(errno));
   else
      thames_va_free(screen, rsc->iova, rsc->bo_size);

   thames_bo_close(screen, rsc->handle);

   ralloc_free(rsc);
}

static int
thames_screen_get_fd(struct pipe_screen *pscreen)
{
   return thames_screen(pscreen)->fd;
}

static void
thames_ml_device_destroy(struct pipe_ml_device *pdevice)
{
   /* The device is embedded in the screen, which owns its memory. */
}

static struct pipe_ml_device *
thames_get_ml_device(struct pipe_screen *pscreen)
{
   struct thames_screen *screen = thames_screen(pscreen);

   return &screen->ml_device.base;
}

/*
 * A screen can be created from any file descriptor the loader hands us, so
 * check that the device behind it is one we know how to drive before issuing
 * any ioctl on it.
 */
static bool
thames_check_device(int fd)
{
   drmVersionPtr version = drmGetVersion(fd);
   bool supported;

   if (!version) {
      mesa_loge("getting the DRM version failed");
      return false;
   }

   supported = version->name && !strcmp(version->name, "thames");
   if (supported)
      DBG("kernel driver %s %d.%d.%d\n", version->name, version->version_major,
          version->version_minor, version->version_patchlevel);
   else if (version->name)
      mesa_loge("not a thames device, but a %s one", version->name);
   else
      mesa_loge("not a thames device, but a nameless one");

   drmFreeVersion(version);

   return supported;
}

static const struct thames_core_info thames_core_infos[] = {
   {
      .hardware_id = DRM_THAMES_HW_J722S_C7524,
      .device_id = "thames-j722s",
      .l2_size = 2u * 1024u * 1024u,
      .l2_main_dsp_va = 0x7e000000u,
      .l2_aux_dsp_va = 0x7f000000u,
      .l2_aux_size = 256u * 1024u,
      .dru_realtime_dsp_va = 0x7c460000u,
      .dru_channel_count = 8u,
      .dru_queue_depth = 3u,
      .conv_tile_budget = 222u * 1024u,
      .dw_tile_budget = 224u * 1024u,
      .dru_channel_stride = 0x100u,
      .dru_trigger_offset = 0x8u,
      .dru_status_offset = 0x10u,
      .clock_mhz = 1000u,
      .max_shift = 40u,
   },
};

static const struct thames_core_info *
thames_find_core_info(uint32_t hardware_id)
{
   for (unsigned i = 0; i < ARRAY_SIZE(thames_core_infos); i++) {
      if (thames_core_infos[i].hardware_id == hardware_id)
         return &thames_core_infos[i];
   }

   mesa_loge("unknown hardware ID %u", hardware_id);

   return NULL;
}

static bool
thames_query_caps(int fd, struct drm_thames_caps *caps)
{
   struct drm_thames_dev_query query = {
      .type = DRM_THAMES_DEV_QUERY_CAPS,
      .size = sizeof(*caps),
      .pointer = (uintptr_t)caps,
   };

   if (drmIoctl(fd, DRM_IOCTL_THAMES_DEV_QUERY, &query)) {
      mesa_loge("querying the capabilities failed: %s", strerror(errno));
      return false;
   }

   return true;
}

static void
thames_ml_device_init(struct thames_ml_device *device,
                      const struct thames_core_info *core_info)
{
   struct pipe_ml_device *ml_device = &device->base;

   device->core_info = core_info;

   ml_device->id = core_info->device_id;
   ml_device->ml_operation_supported = thames_ml_operation_supported;
   ml_device->ml_subgraph_create = thames_ml_subgraph_create;
   ml_device->ml_subgraph_destroy = thames_ml_subgraph_destroy;
}

struct pipe_screen *
thames_screen_create(int fd, const struct pipe_screen_config *config,
                     struct renderonly *ro)
{
   const struct thames_core_info *core_info;
   struct thames_screen *screen;
   struct pipe_screen *pscreen;

   thames_debug = debug_get_option_thames_debug();

   /* The screen takes ownership of the file descriptor, so it has to be
    * closed here as well when no screen ends up being created.
    */
   if (!thames_check_device(fd))
      goto close_fd;

   screen = rzalloc(NULL, struct thames_screen);

   screen->fd = fd;

   if (!thames_query_caps(fd, &screen->ml_device.caps)) {
      ralloc_free(screen);
      goto close_fd;
   }

   core_info = thames_find_core_info(screen->ml_device.caps.hardware_id);
   if (!core_info) {
      ralloc_free(screen);
      goto close_fd;
   }

   simple_mtx_init(&screen->va_lock, mtx_plain);
   util_vma_heap_init(&screen->va_heap,
                      screen->ml_device.caps.dsp_va_range.dsp_va,
                      screen->ml_device.caps.dsp_va_range.size);
   screen->va_heap.alloc_high = false;

   pscreen = &screen->pscreen;
   pscreen->get_screen_fd = thames_screen_get_fd;
   pscreen->destroy = thames_destroy_screen;
   pscreen->context_create = thames_create_context;
   pscreen->resource_create = thames_resource_create;
   pscreen->resource_destroy = thames_resource_destroy;
   pscreen->get_ml_device = thames_get_ml_device;

   thames_ml_device_init(&screen->ml_device, core_info);
   screen->ml_device.base.ml_device_destroy = thames_ml_device_destroy;

   return pscreen;

close_fd:
   close(fd);
   return NULL;
}
