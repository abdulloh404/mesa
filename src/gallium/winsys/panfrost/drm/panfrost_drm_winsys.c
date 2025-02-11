/*
 * Copyright © 2014 Broadcom
 * Copyright © 208 Alyssa Rosenzweig
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/dma-heap.h>

#include "util/format/u_format.h"
#include "util/os_file.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/u_screen.h"

#include "drm-uapi/drm.h"
#include "panfrost/pan_public.h"
#include "renderonly/renderonly.h"
#include "panfrost_drm_public.h"
#include "xf86drm.h"

struct renderonly_scanout *
panfrost_create_kms_dumb_buffer_for_resource(struct pipe_resource *rsc,
                                             struct renderonly *ro,
                                             struct winsys_handle *out_handle)
{
   /* Find the smallest width alignment that gives us a 64byte aligned stride */
   unsigned blk_sz = util_format_get_blocksize(rsc->format);
   struct renderonly_scanout *scanout = NULL;
   uint32_t gem_handle, pitch;
   int err, dmabuf_fd = -1;

   assert(blk_sz);

   unsigned align_w = 1;
   for (unsigned i = 1; i <= blk_sz; i++) {
      if (!((64 * i) % blk_sz)) {
         align_w = (64 * i) / blk_sz;
         break;
      }
   }

   if (rsc->bind & PIPE_BIND_PROTECTED) {
      const char *prot_heap_path = getenv("PAN_MESA_PROTECTED_HEAP");
      int prot_heap_fd;

      if (!prot_heap_path)
         prot_heap_path = "/dev/dma_heap/protected";

      prot_heap_fd = open(prot_heap_path, O_CLOEXEC | O_RDWR);
      if (prot_heap_fd < 0) {
         fprintf(stderr, "failed to open dma-heap %s: %m\n", prot_heap_path);
         return NULL;
      }

      pitch = ALIGN_NPOT(rsc->width0, align_w) *
              util_format_get_blocksize(rsc->format);

      size_t size = pitch * rsc->height0;
      struct dma_heap_allocation_data alloc = {
         .len = size,
         .fd_flags = O_CLOEXEC | O_RDWR,
      };

      err = ioctl(prot_heap_fd, DMA_HEAP_IOCTL_ALLOC, &alloc);

      close(prot_heap_fd);

      if (err) {
         fprintf(stderr, "failed to allocate protected memory: %m\n");
         return NULL;
      }

      dmabuf_fd = alloc.fd;
      assert(alloc.fd >= 0);

      err = drmPrimeFDToHandle(ro->kms_fd, dmabuf_fd, &gem_handle);
      if (err < 0) {
         close(dmabuf_fd);
         fprintf(stderr, "failed to import protected buffer: %m\n");
         return NULL;
      }
   } else {
      struct drm_mode_create_dumb create_dumb = {
         .width = ALIGN_NPOT(rsc->width0, align_w),
         .height = rsc->height0,
         .bpp = util_format_get_blocksizebits(rsc->format),
      };

      /* create dumb buffer at scanout GPU */
      int err = drmIoctl(ro->kms_fd, DRM_IOCTL_MODE_CREATE_DUMB, &create_dumb);
      if (err < 0) {
         fprintf(stderr, "DRM_IOCTL_MODE_CREATE_DUMB failed: %s\n",
                 strerror(errno));
         return NULL;
      }

      gem_handle = create_dumb.handle;
      pitch = create_dumb.pitch;

      err = drmPrimeHandleToFD(ro->kms_fd, gem_handle, O_CLOEXEC, &dmabuf_fd);
      if (err < 0) {
         fprintf(stderr, "failed to export dumb buffer: %s\n", strerror(errno));
         goto free_dumb;
      }
   }

   if (pitch % 64)
      goto free_dumb;

   simple_mtx_lock(&ro->bo_map_lock);
   scanout = util_sparse_array_get(&ro->bo_map, gem_handle);
   simple_mtx_unlock(&ro->bo_map_lock);

   if (!scanout)
      goto free_dumb;

   scanout->handle = gem_handle;
   scanout->stride = pitch;

   assert(p_atomic_read(&scanout->refcnt) == 0);
   p_atomic_set(&scanout->refcnt, 1);

   if (!out_handle)
      return scanout;

   /* fill in winsys handle */
   memset(out_handle, 0, sizeof(*out_handle));
   out_handle->type = WINSYS_HANDLE_TYPE_FD;
   out_handle->stride = pitch;
   out_handle->handle = dmabuf_fd;

   return scanout;

free_dumb:
   if (dmabuf_fd != -1)
      close(dmabuf_fd);

   /* If an error occured, make sure we reset the scanout object before
    * leaving.
    */
   if (scanout)
      memset(scanout, 0, sizeof(*scanout));

   struct drm_mode_destroy_dumb destroy_dumb = {
      .handle = gem_handle,
   };

   drmIoctl(ro->kms_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &destroy_dumb);

   return NULL;
}

struct pipe_screen *
panfrost_drm_screen_create(int fd, const struct pipe_screen_config *config)
{
   return u_pipe_screen_lookup_or_create(os_dupfd_cloexec(fd), config, NULL,
                                         panfrost_create_screen);
}

struct pipe_screen *
panfrost_drm_screen_create_renderonly(int fd, struct renderonly *ro,
                                      const struct pipe_screen_config *config)
{
   return u_pipe_screen_lookup_or_create(os_dupfd_cloexec(fd), config, ro,
                                         panfrost_create_screen);
}
