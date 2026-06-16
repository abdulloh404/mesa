/*
 * Copyright 2026 NXP
 * SPDX-License-Identifier: MIT
 */

#include "util/os_mman.h"
#include "util/u_inlines.h"
#include "util/u_surface.h"
#include "util/u_transfer.h"

#include <xf86drm.h>

#include "drm-uapi/neutron_accel.h"

#include "neutron_device.h"
#include "neutron_ml.h"

static const struct debug_named_value neutron_debug_options[] = {
   {"dbg_msgs", NEUTRON_DBG_MSGS, "Print debug messages"},
   {"dump_bos", NEUTRON_DBG_DUMP_BOS, "Dump buffers for analysis"},
   {"zero_bos", NEUTRON_DBG_ZERO, "Zero buffers for debugging"},
   DEBUG_NAMED_VALUE_END};

DEBUG_GET_ONCE_FLAGS_OPTION(neutron_debug, "NEUTRON_DEBUG",
                            neutron_debug_options, 0)
int neutron_debug = 0;

static void
neutron_screen_destroy(struct pipe_screen *pscreen)
{
   struct neutron_screen *screen = neutron_screen(pscreen);

   ralloc_free(screen);
}

static void
neutron_context_destroy(struct pipe_context *pctx)
{
   struct neutron_context *ctx = neutron_context(pctx);
   struct neutron_screen *screen = neutron_screen(pctx->screen);

   drmSyncobjDestroy(screen->fd, ctx->syncobj_handle);
   ralloc_free(ctx);
}

static void *
neutron_buffer_map(struct pipe_context *pctx,
                   struct pipe_resource *prsc, unsigned level,
                   unsigned usage, const struct pipe_box *box,
                   struct pipe_transfer **out_transfer)
{
   struct neutron_screen *screen = neutron_screen(pctx->screen);
   struct neutron_resource *rsc = neutron_resource(prsc);
   struct drm_neutron_sync_bo arg = {0};
   int ret;

   assert(level == 0);
   assert(prsc->target == PIPE_BUFFER);
   assert(box->y == 0);
   assert(box->z == 0);
   assert(box->height == 1);
   assert(box->depth == 1);

   struct pipe_transfer *transfer = rzalloc(NULL, struct pipe_transfer);
   transfer->level = level;
   transfer->usage = usage;
   transfer->box = *box;

   pipe_resource_reference(&transfer->resource, prsc);

   if (transfer->usage & PIPE_MAP_READ) {
      arg.handle = rsc->handle;
      arg.direction = DRM_NEUTRON_SYNC_FROM_DEVICE;
      arg.size = box->width;
      arg.offset = box->x;

      ret = drmIoctl(screen->fd, DRM_IOCTL_NEUTRON_SYNC_BO, &arg);
      if (ret < 0)
         goto free_transfer;
   }

   *out_transfer = transfer;

   return (uint8_t *)rsc->map + box->x;

free_transfer:
   pipe_resource_reference(&transfer->resource, NULL);
   ralloc_free(transfer);
   return NULL;
}

static void
neutron_buffer_unmap(struct pipe_context *pctx,
                     struct pipe_transfer *transfer)
{
   struct neutron_resource *rsrc = neutron_resource(transfer->resource);
   struct neutron_screen *screen = neutron_screen(pctx->screen);
   struct drm_neutron_sync_bo arg = {0};
   int ret;

   if (transfer->usage & PIPE_MAP_WRITE) {
      arg.handle = rsrc->handle;
      arg.direction = DRM_NEUTRON_SYNC_TO_DEVICE;
      arg.size = transfer->box.width;
      arg.offset = transfer->box.x;

      ret = drmIoctl(screen->fd, DRM_IOCTL_NEUTRON_SYNC_BO, &arg);
      assert(ret >= 0);
   }

   pipe_resource_reference(&transfer->resource, NULL);
   ralloc_free(transfer);
}

static struct pipe_context *
neutron_context_create(struct pipe_screen *pscreen,
                       void *priv, unsigned flags)
{
   struct neutron_context *ctx = rzalloc(NULL, struct neutron_context);
   struct neutron_screen *screen = neutron_screen(pscreen);
   struct pipe_context *pctx = &ctx->base;
   int ret;

   if (!ctx)
      return NULL;

   ret = drmSyncobjCreate(screen->fd, 0, &ctx->syncobj_handle);
   if (ret)
      return NULL;

   pctx->screen = pscreen;
   pctx->priv = priv;

   pctx->destroy = neutron_context_destroy;

   pctx->buffer_map = neutron_buffer_map;
   pctx->buffer_unmap = neutron_buffer_unmap;
   pctx->resource_copy_region = util_resource_copy_region;
   pctx->buffer_subdata = u_default_buffer_subdata;
   pctx->clear_buffer = u_default_clear_buffer;

   pctx->ml_subgraph_invoke = neutron_ml_subgraph_invoke;
   pctx->ml_subgraph_read_output = neutron_ml_subgraph_read_outputs;

   return pctx;
}

static struct pipe_resource *
neutron_resource_create(struct pipe_screen *pscreen,
                        const struct pipe_resource *template)
{
   struct neutron_screen *screen = neutron_screen(pscreen);
   struct drm_neutron_create_bo arg = {0};
   struct neutron_resource *rsc;
   int ret;

   assert(template->target == PIPE_BUFFER);
   assert(template->height0 == 1);
   assert(template->depth0 == 1);
   assert(template->array_size == 1);

   rsc = rzalloc(NULL, struct neutron_resource);
   if (!rsc)
      return NULL;

   rsc->base = *template;
   rsc->base.screen = pscreen;
   rsc->base.nr_samples = template->nr_samples;
   pipe_reference_init(&rsc->base.reference, 1);

   arg.size = template->width0;

   ret = drmIoctl(screen->fd, DRM_IOCTL_NEUTRON_CREATE_BO, &arg);
   if (ret < 0)
      goto free_rsc;

   rsc->handle = arg.handle;
   rsc->size = arg.size;

   rsc->map = os_mmap(NULL, rsc->size, PROT_READ | PROT_WRITE, MAP_SHARED,
                      screen->fd, arg.map_offset);
   if (rsc->map == MAP_FAILED)
      goto close_bo;

   return &rsc->base;

close_bo : {
   struct drm_gem_close close_arg = {.handle = rsc->handle};
   drmIoctl(screen->fd, DRM_IOCTL_GEM_CLOSE, &close_arg);
}
free_rsc:
   ralloc_free(rsc);
   return NULL;
}

static void
neutron_resource_destroy(struct pipe_screen *pscreen,
                         struct pipe_resource *prsc)
{
   struct neutron_resource *rsc = neutron_resource(prsc);
   struct neutron_screen *screen = neutron_screen(pscreen);
   struct drm_gem_close arg = {0};
   int ret;

   os_munmap(rsc->map, rsc->size);

   arg.handle = rsc->handle;

   ret = drmIoctl(screen->fd, DRM_IOCTL_GEM_CLOSE, &arg);
   assert(ret >= 0);

   ralloc_free(rsc);
}

static int
neutron_screen_get_fd(struct pipe_screen *pscreen)
{
   return neutron_screen(pscreen)->fd;
}

static struct pipe_ml_device *
neutron_get_ml_device(struct pipe_screen *pscreen)
{
   return &neutron_screen(pscreen)->ml_device.base;
}

struct pipe_screen *
neutron_screen_create(int fd,
                      const struct pipe_screen_config *config,
                      struct renderonly *ro)
{
   struct neutron_screen *neutron_screen;
   struct pipe_screen *screen;

   neutron_screen = rzalloc(NULL, struct neutron_screen);
   if (!neutron_screen)
      return NULL;

   neutron_debug = debug_get_option_neutron_debug();

   screen = &neutron_screen->pscreen;

   neutron_screen->fd = fd;

   screen->get_screen_fd = neutron_screen_get_fd;
   screen->destroy = neutron_screen_destroy;
   screen->context_create = neutron_context_create;
   screen->resource_create = neutron_resource_create;
   screen->resource_destroy = neutron_resource_destroy;

   neutron_screen->ml_device.base.ml_operation_supported = neutron_ml_operation_supported;
   neutron_screen->ml_device.base.ml_subgraph_create = neutron_ml_subgraph_create;
   neutron_screen->ml_device.base.ml_subgraph_destroy = neutron_ml_subgraph_destroy;
   screen->get_ml_device = neutron_get_ml_device;

   return screen;
}
