/* SPDX-License-Identifier: MIT */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <gbm.h>
#include <xf86drm.h>

enum { W = 384, H = 256, Y = W * H, SKIP = 77 };

struct test_case {
   const char *name;
   uint32_t format;
   uint64_t modifier;
   int planes;
   int strides[2];
   int uv_offset;
   unsigned bytes[2]; /* Zero bytes for plane 1 means shared storage. */
};

static const struct test_case cases[] = {
   /* Each 128-byte column holds 96 P030 or 128 NV12 pixels. */
   { "p030-sand128", DRM_FORMAT_P030, DRM_FORMAT_MOD_BROADCOM_SAND128,
     2, { H, H / 2 }, 0, { 4 * 128 * H, 4 * 128 * H / 2 } },
   { "nv12-sand128", DRM_FORMAT_NV12, DRM_FORMAT_MOD_BROADCOM_SAND128,
     2, { H, H / 2 }, 0, { Y, Y / 2 } },
   { "nv12-linear", DRM_FORMAT_NV12, DRM_FORMAT_MOD_LINEAR,
     2, { W, W }, 0, { Y, Y / 2 } },
   { "nv12-shared", DRM_FORMAT_NV12, DRM_FORMAT_MOD_LINEAR,
     2, { W, W }, Y, { Y + Y / 2, 0 } },
   /* In each column the UV rows follow the Y rows. */
   { "nv12-sand128-param", DRM_FORMAT_NV12,
     DRM_FORMAT_MOD_BROADCOM_SAND128_COL_HEIGHT(H + H / 2),
     2, { W, W }, 128 * H, { Y + Y / 2, 0 } },
   { "xrgb8888", DRM_FORMAT_XRGB8888, DRM_FORMAT_MOD_LINEAR,
     1, { 4 * W, 0 }, 0, { 4 * Y, 0 } },
};

static bool
node_unavailable(int err)
{
   return err == ENOENT || err == ENODEV || err == ENXIO ||
          err == EACCES || err == EPERM;
}

static int
open_v3d(int *other)
{
   drmDevicePtr devices[64];
   int n = drmGetDevices2(0, devices, 64);
   if (n < 0) {
      fprintf(stderr, "drmGetDevices2: %s\n", strerror(-n));
      return node_unavailable(-n) ? -1 : -2;
   }

   int result = -1;
   for (int i = 0; i < n; i++) {
      if (!(devices[i]->available_nodes & (1 << DRM_NODE_RENDER)))
         continue;

      const char *path = devices[i]->nodes[DRM_NODE_RENDER];
      int fd = open(path, O_RDWR | O_CLOEXEC);
      if (fd < 0) {
         if (!node_unavailable(errno)) {
            perror(path);
            result = -2;
         }
         continue;
      }

      errno = 0;
      drmVersionPtr v = drmGetVersion(fd);
      if (!v || !v->name) {
         if (v || !node_unavailable(errno)) {
            fprintf(stderr, "Cannot identify DRM driver on %s\n", path);
            result = -2;
         }
      } else if (!strcmp(v->name, "v3d")) {
         *other = open(path, O_RDWR | O_CLOEXEC);
         if (*other >= 0) {
            printf("V3D render node: %s\n", path);
            drmFreeVersion(v);
            result = fd;
            break;
         }
         if (!node_unavailable(errno)) {
            perror(path);
            result = -2;
         }
      }
      if (v)
         drmFreeVersion(v);
      close(fd);
   }
   drmFreeDevices(devices, n);
   return result;
}

/* Use linear BOs only as backing storage. No pixel data is read or written. */
static int
allocate_fd(struct gbm_device *dev, unsigned bytes)
{
   struct gbm_bo *bo = gbm_bo_create(dev, 1024, (bytes + 4095) / 4096,
                                     GBM_FORMAT_XRGB8888,
                                     GBM_BO_USE_LINEAR | GBM_BO_USE_RENDERING);
   if (!bo) {
      perror("gbm_bo_create");
      return -1;
   }
   int fd = gbm_bo_get_fd(bo);
   if (fd < 0)
      perror("gbm_bo_get_fd");
   gbm_bo_destroy(bo);
   if (fd < 0)
      return -1;
   struct stat st;
   if (fstat(fd, &st) || st.st_size < (off_t)bytes) {
      fprintf(stderr, "Cannot verify backing storage size (%u bytes)\n", bytes);
      close(fd);
      return -1;
   }
   return fd;
}

static int
run_case(const struct test_case *t, struct gbm_device *alloc,
         struct gbm_device *dev)
{
   struct gbm_import_fd_modifier_data d = {
      .width = W, .height = H, .format = t->format,
      .modifier = t->modifier, .num_fds = t->planes,
      .fds = { -1, -1 }, .strides = { t->strides[0], t->strides[1] },
      .offsets = { 0, t->uv_offset },
   };
   struct gbm_bo *bo = NULL;
   uint32_t handles[2] = { 0 };
   int result = 2;

   for (int i = 0; i < t->planes; i++) {
      d.fds[i] = t->bytes[i] ? allocate_fd(alloc, t->bytes[i]) :
                               fcntl(d.fds[0], F_DUPFD_CLOEXEC, 0);
      if (d.fds[i] < 0) {
         fprintf(stderr, "Cannot prepare plane %d\n", i);
         goto out;
      }
   }
   bo = gbm_bo_import(dev, GBM_BO_IMPORT_FD_MODIFIER, &d, GBM_BO_USE_SCANOUT);
   if (!bo) {
      perror("gbm_bo_import");
      goto out;
   }
   result = 0;
   if (gbm_bo_get_plane_count(bo) != t->planes ||
       gbm_bo_get_format(bo) != t->format ||
       gbm_bo_get_width(bo) != W || gbm_bo_get_height(bo) != H) {
      fprintf(stderr, "Unexpected plane count, format or size\n");
      result = 1;
      goto out;
   }
   uint64_t mod = gbm_bo_get_modifier(bo);
   if (mod != t->modifier) {
      fprintf(stderr, "Modifier: expected %016" PRIx64 ", got %016" PRIx64 "\n",
              t->modifier, mod);
      result = 1;
   }
   for (int i = 0; i < t->planes; i++) {
      struct stat in, exported;
      int fd = gbm_bo_get_fd_for_plane(bo, i);
      if (fd < 0) {
         perror("gbm_bo_get_fd_for_plane");
         result = 1;
         continue;
      }
      if (fstat(d.fds[i], &in) || fstat(fd, &exported)) {
         perror("fstat");
         close(fd);
         result = 2;
         goto out;
      }
      close(fd);
      if (in.st_dev != exported.st_dev || in.st_ino != exported.st_ino ||
          in.st_size != exported.st_size) {
         fprintf(stderr, "Plane %d: DMA-BUF mismatch (inode %ju -> %ju)\n",
                 i, (uintmax_t)in.st_ino, (uintmax_t)exported.st_ino);
         result = 1;
      }
      handles[i] = gbm_bo_get_handle_for_plane(bo, i).u32;
      if (!handles[i] || handles[i] == UINT32_MAX ||
          gbm_bo_get_stride_for_plane(bo, i) != (uint32_t)t->strides[i] ||
          gbm_bo_get_offset(bo, i) != (uint32_t)(i ? t->uv_offset : 0)) {
         fprintf(stderr, "Plane %d: invalid handle, stride or offset\n", i);
         result = 1;
      }
   }
   if (t->planes == 2 && ((handles[0] == handles[1]) != (t->bytes[1] == 0))) {
      fprintf(stderr, "Unexpected handle sharing: %u, %u\n", handles[0], handles[1]);
      result = 1;
   }
out:
   if (bo)
      gbm_bo_destroy(bo);
   for (int i = 0; i < t->planes; i++)
      if (d.fds[i] >= 0)
         close(d.fds[i]);
   return result;
}

int
main(int argc, char **argv)
{
   const struct test_case *t = NULL;
   if (argc == 2 || argc == 3)
      for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
         if (!strcmp(argv[1], cases[i].name))
            t = &cases[i];
   if (!t) {
      fprintf(stderr, "Usage: %s CASE [DRM_NODE]\n", argv[0]);
      return 2;
   }
   int other = -1;
   int fd = argc == 3 ? open(argv[2], O_RDWR | O_CLOEXEC) : open_v3d(&other);
   if (fd < 0) {
      if (argc == 3)
         perror(argv[2]);
      else if (fd == -1)
         fprintf(stderr, "No accessible V3D render node\n");
      return argc == 2 && fd == -1 ? SKIP : 2;
   }
   /* A separate open gives the allocator its own DRM file description. */
   if (argc == 3)
      other = open(argv[2], O_RDWR | O_CLOEXEC);
   if (other < 0) {
      fprintf(stderr, "Cannot reopen DRM node\n");
      close(fd);
      return 2;
   }
   struct gbm_device *alloc = gbm_create_device(other);
   struct gbm_device *dev = gbm_create_device(fd);
   int rc = 2;
   if (alloc && dev)
      rc = run_case(t, alloc, dev);
   else
      fprintf(stderr, "gbm_create_device failed\n");
   if (dev)
      gbm_device_destroy(dev);
   if (alloc)
      gbm_device_destroy(alloc);
   close(other);
   close(fd);
   return rc;
}
