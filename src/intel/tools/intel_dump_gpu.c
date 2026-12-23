/*
 * Copyright © 2015 Intel Corporation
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

#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <signal.h>
#include <stdarg.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/sysmacros.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/mman.h>
#include <dlfcn.h>
#include "drm-uapi/drm.h"
#include "drm-uapi/i915_drm.h"
#include "drm-uapi/xe_drm.h"
#include <inttypes.h>

#include "intel_aub.h"
#include "aub_write.h"

#include "c11/threads.h"
#include "dev/intel_debug.h"
#include "dev/intel_device_info.h"
#include "dev/intel_kmd.h"
#include "common/intel_debug_identifier.h"
#include "common/intel_gem.h"
#include "util/macros.h"
#include "util/u_math.h"

static int close_init_helper(int fd);
static int ioctl_init_helper(int fd, unsigned long request, ...);
static int munmap_init_helper(void *addr, size_t length);

static int (*libc_close)(int fd) = close_init_helper;
static int (*libc_ioctl)(int fd, unsigned long request, ...) = ioctl_init_helper;
static int (*libc_munmap)(void *addr, size_t length) = munmap_init_helper;

static int drm_fd = -1;
static enum intel_kmd_type drm_kmd = INTEL_KMD_TYPE_INVALID;
static char *output_filename = NULL;
static FILE *output_file = NULL;
static int verbose = 0;
static bool device_override = false;
static bool capture_only = false;
static int64_t frame_id = -1;
static bool capture_finished = false;

#define MAX_FD_COUNT 256
#define MAX_BO_COUNT 256 * 1024

struct bo {
   uint32_t size;
   uint64_t offset;
   void *map;
   /* Whether the buffer has been positioned in the GTT already. */
   bool gtt_mapped : 1;
   /* Tracks userspace mmapping of the buffer */
   bool user_mapped : 1;
   /* Using the i915-gem mmapping ioctl & execbuffer ioctl, track whether a
    * buffer has been updated.
    */
   bool dirty : 1;
};

static struct bo *bos;

/* Per-fd Xe exec_queue table. The exec_queue_id returned by
 * DRM_IOCTL_XE_EXEC_QUEUE_CREATE is small and dense, so a flat array works
 * fine. */
#define MAX_XE_QUEUE_COUNT 1024
struct xe_exec_queue {
   bool valid;
   enum intel_engine_class engine_class;
   uint32_t aub_ctx_id;
};
static struct xe_exec_queue *xe_queues;

#define DRM_MAJOR 226

/* We set bit 0 in the map pointer for userptr BOs so we know not to
 * munmap them on DRM_IOCTL_GEM_CLOSE.
 */
#define USERPTR_FLAG 1
#define IS_USERPTR(p) ((uintptr_t) (p) & USERPTR_FLAG)
#define GET_PTR(p) ( (void *) ((uintptr_t) p & ~(uintptr_t) 1) )

#define fail_if(cond, ...) _fail_if(cond, "intel_dump_gpu", __VA_ARGS__)

/* Function enter/exit call tracing for debugging the shim itself.
 * Set INTEL_DUMP_GPU_DEBUG_CALL_TRACE to 0 to disable the tracing. */
#ifndef INTEL_DUMP_GPU_DEBUG_CALL_TRACE
#define INTEL_DUMP_GPU_DEBUG_CALL_TRACE 1
#endif

#if INTEL_DUMP_GPU_DEBUG_CALL_TRACE
static inline void
intel_dump_gpu_trace_exit(const char *const *name)
{
   if (verbose)
      fprintf(stderr, "[intel_dump_gpu] exit  %s\n", *name);
}
/* Usage: TRACE_FUNC("fmt", args...). Pass "" when there are no arguments.
 * Output is gated on the runtime `verbose` flag (set via the
 * INTEL_DUMP_GPU_CONFIG file), so tracing only fires once config has been
 * parsed and verbose is non-zero. */
#define TRACE_FUNC(fmt, ...)                                                  \
   const char *const __trace_func                                             \
      __attribute__((cleanup(intel_dump_gpu_trace_exit))) = __func__;         \
   do {                                                                       \
      if (verbose)                                                            \
         fprintf(stderr, "[intel_dump_gpu] enter %s(" fmt ")\n",               \
                 __trace_func, ##__VA_ARGS__);                                \
   } while (0)
#else
#define TRACE_FUNC(fmt, ...) do {} while (0)
#endif

static struct bo *
get_bo(unsigned fd, uint32_t handle)
{
   TRACE_FUNC("fd=%u, handle=%u", fd, handle);
   struct bo *bo;

   fail_if(handle >= MAX_BO_COUNT, "bo handle too large\n");
   fail_if(fd >= MAX_FD_COUNT, "bo fd too large\n");
   bo = &bos[handle + fd * MAX_BO_COUNT];

   return bo;
}

static struct intel_device_info devinfo = {0};
static int device = 0;
static struct aub_file aub_file;

static void
ensure_device_info(int fd)
{
   TRACE_FUNC("fd=%d", fd);
   /* We can't do this at open time as we're not yet authenticated. */
   if (device == 0) {
      fail_if(!intel_get_device_info_from_fd(fd, &devinfo, -1, -1),
              "failed to identify chipset.\n");
      device = devinfo.pci_device_id;
   } else if (devinfo.ver == 0) {
      fail_if(!intel_get_device_info_from_pci_id(device, &devinfo),
              "failed to identify chipset.\n");
   }
}

static int32_t
auto_detect_cmd_dump_platform(int fd)
{
   ensure_device_info(fd);
   switch(devinfo.verx10) {
      case 300:
         return 1300; /* PTL */
      case 200:
         if (devinfo.has_local_mem)
            return 1274; /* BMG */
         else
            return 1275; /* LNL */
      case 125:
         if (devinfo.has_local_mem)
            return 1270; /* DG2 */
         else
            return 1272; /* MTL */
   }
   return -1;
}

static void *
relocate_bo(int fd, struct bo *bo, const struct drm_i915_gem_execbuffer2 *execbuffer2,
            const struct drm_i915_gem_exec_object2 *obj)
{
   TRACE_FUNC("fd=%d, bo=%p, execbuffer2=%p, obj=%p",
              fd, (void *)bo, (const void *)execbuffer2, (const void *)obj);
   const struct drm_i915_gem_exec_object2 *exec_objects =
      (struct drm_i915_gem_exec_object2 *) (uintptr_t) execbuffer2->buffers_ptr;
   const struct drm_i915_gem_relocation_entry *relocs =
      (const struct drm_i915_gem_relocation_entry *) (uintptr_t) obj->relocs_ptr;
   void *relocated;
   int handle;

   relocated = malloc(bo->size);
   fail_if(relocated == NULL, "out of memory\n");
   memcpy(relocated, GET_PTR(bo->map), bo->size);
   for (size_t i = 0; i < obj->relocation_count; i++) {
      fail_if(relocs[i].offset >= bo->size, "reloc outside bo\n");

      if (execbuffer2->flags & I915_EXEC_HANDLE_LUT)
         handle = exec_objects[relocs[i].target_handle].handle;
      else
         handle = relocs[i].target_handle;

      aub_write_reloc(&devinfo, ((char *)relocated) + relocs[i].offset,
                      get_bo(fd, handle)->offset + relocs[i].delta);
   }

   return relocated;
}

static int
gem_ioctl(int fd, unsigned long request, void *argp)
{
   TRACE_FUNC("fd=%d, request=0x%lx, argp=%p", fd, request, argp);
   int ret;

   do {
      ret = libc_ioctl(fd, request, argp);
   } while (ret == -1 && (errno == EINTR || errno == EAGAIN));

   return ret;
}

static void *
gem_mmap(int fd, uint32_t handle, uint64_t offset, uint64_t size)
{
   TRACE_FUNC("fd=%d, handle=%u, offset=%" PRIu64 ", size=%" PRIu64,
              fd, handle, offset, size);
   struct drm_i915_gem_mmap mmap = {
      .handle = handle,
      .offset = offset,
      .size = size
   };

   if (gem_ioctl(fd, DRM_IOCTL_I915_GEM_MMAP, &mmap) == -1)
      return MAP_FAILED;

   return (void *)(uintptr_t) mmap.addr_ptr;
}

static enum intel_engine_class
engine_class_from_ring_flag(uint32_t ring_flag)
{
   TRACE_FUNC("ring_flag=0x%x", ring_flag);
   switch (ring_flag) {
   case I915_EXEC_DEFAULT:
   case I915_EXEC_RENDER:
      return INTEL_ENGINE_CLASS_RENDER;
   case I915_EXEC_BSD:
      return INTEL_ENGINE_CLASS_VIDEO;
   case I915_EXEC_BLT:
      return INTEL_ENGINE_CLASS_COPY;
   case I915_EXEC_VEBOX:
      return INTEL_ENGINE_CLASS_VIDEO_ENHANCE;
   default:
      return INTEL_ENGINE_CLASS_INVALID;
   }
}

/*
 * CmdParser-compatible batch-buffer dumping.
 *
 * When the cmd_dump_dir config key is set (via the wrapper's --cmd-dump-dir
 * option), we emit per-EXEC dumps in the raw-binary + sidecar-metadata
 * format consumed by Intel's internal command-buffer disassembler.
 *
 * For each EXEC submission we write:
 *   - One metadata file "<q>_<c>.dump" listing every BO and the platform.
 *   - One raw binary file per BO, named
 *       "<q>_<c>_<chained>_<secondary>_<engineType>_<resource>".
 *     where engineType is "rcs"/"ccs"/"bcs". The batch BO uses resource=0;
 *     other BOs needed for MI_BATCH_BUFFER_START chasing get resource>=1.
 *
 * Metadata grammar (single line, terminator-delimited tokens):
 *     <file>,0x<addr16hex>; ... ; [0x<sshAddr>@] <platformInt># <drv>!
 * where <drv> is V (Vulkan) or O (OpenGL).
 *
 * The platform integer is an IGFX_* PRODUCT_FAMILY value as used by the
 * Intel Windows graphics driver stack.
 */
#define CMD_DUMP_MAX_QUEUES 32

static const char *cmd_dump_dir = NULL;
static int cmd_dump_platform = 0; /* IGFX_* */
static char cmd_dump_driver_letter = 'V';
static uint32_t cmd_dump_cmd_index[MAX_FD_COUNT][CMD_DUMP_MAX_QUEUES];

/* Trailing-zero trimming: BOs are typically a full 2 MB but hold only a few
 * KB of live data. We drop the trailing run of zero bytes, keeping a small
 * zero-pad margin so that references landing just past the live data still
 * read zero from the file rather than off the end. A value of 0 disables
 * trimming entirely. */
#define CMD_DUMP_TRIM_PAD_DEFAULT 0
static uint32_t cmd_dump_trim_pad = CMD_DUMP_TRIM_PAD_DEFAULT;

/* Return the number of bytes to write for a BO of the given size after
 * dropping the trailing zeros (rounded up to a 4-byte/DWord boundary and
 * padded by cmd_dump_trim_pad). Never returns 0 for a non-empty BO. */
static uint32_t
cmd_dump_trimmed_size(const void *data, uint32_t size)
{
   if (cmd_dump_trim_pad == 0 || size == 0 || cmd_dump_trim_pad > size)
      return size;

   const uint8_t *p = data;
   uint32_t last = size;
   while (last > 0 && p[last - 1] == 0)
      last--;

   if (last == 0)
      last = 1; /* keep at least one byte for an all-zero BO */

   /* DWord-align, add margin, and clamp to the real size. */
   last = (last + 3) & ~3u;
   if (last > size - cmd_dump_trim_pad)
      return size;
   last += cmd_dump_trim_pad;
   return last > size ? size : last;
}

static const char *
cmd_dump_engine_string(enum intel_engine_class e)
{
   switch (e) {
   case INTEL_ENGINE_CLASS_RENDER:  return "rcs";
   case INTEL_ENGINE_CLASS_COMPUTE: return "ccs";
   case INTEL_ENGINE_CLASS_COPY:    return "bcs";
   default:                         return "rcs";
   }
}

static void
cmd_dump_write_binary(const char *dir, const char *name,
                       const void *data, size_t size)
{
   size = cmd_dump_trimmed_size(data, (uint32_t)size);

   char path[4096];
   snprintf(path, sizeof(path), "%s/%s", dir, name);
   FILE *f = fopen(path, "wb");
   if (!f) {
      fprintf(stderr, "[intel_dump_gpu] failed to open %s: %s\n",
              path, strerror(errno));
      return;
   }
   if (fwrite(data, 1, size, f) != size) {
      fprintf(stderr, "[intel_dump_gpu] short write to %s\n", path);
   }
   fclose(f);
}

struct cmd_dump_bo_entry {
   uint64_t addr;
   const void *data;
   uint32_t size;
};

static void
cmd_dump_submission(int fd, uint32_t queue_index,
                          enum intel_engine_class engine_class,
                          uint64_t batch_addr,
                          const void *batch_data, uint32_t batch_size,
                          const struct cmd_dump_bo_entry *extra_bos,
                          uint32_t extra_count)
{
   if (!cmd_dump_dir)
      return;
   if (fd < 0 || fd >= MAX_FD_COUNT)
      return;
   if (queue_index >= CMD_DUMP_MAX_QUEUES)
      queue_index = 0;

   uint32_t cmd_index = cmd_dump_cmd_index[fd][queue_index]++;
   const char *etype = cmd_dump_engine_string(engine_class);

   char meta_path[4096];
   snprintf(meta_path, sizeof(meta_path), "%s/%u_%u.dump",
            cmd_dump_dir, queue_index, cmd_index);
   FILE *meta = fopen(meta_path, "w");
   if (!meta) {
      fprintf(stderr, "[intel_dump_gpu] failed to open %s: %s\n",
              meta_path, strerror(errno));
      return;
   }

   /* Batch entry point (resource=0). */
   char name[256];
   snprintf(name, sizeof(name), "%u_%u_0_0_%s_0",
            queue_index, cmd_index, etype);
   fprintf(meta, "%s,0x%016" PRIx64 ";", name, batch_addr);
   cmd_dump_write_binary(cmd_dump_dir, name, batch_data, batch_size);

   /* Auxiliary BOs (potential MI_BATCH_BUFFER_START targets, etc.). */
   for (uint32_t i = 0; i < extra_count; i++) {
      snprintf(name, sizeof(name), "%u_%u_0_0_%s_%u",
               queue_index, cmd_index, etype, i + 1);
      fprintf(meta, "%s,0x%016" PRIx64 ";",
              name, extra_bos[i].addr);
      cmd_dump_write_binary(cmd_dump_dir, name,
                             extra_bos[i].data, extra_bos[i].size);
   }

   /* No SSH heap reported (no '@' token). Platform and driver letter. */
   fprintf(meta, "%d#%c!", cmd_dump_platform, cmd_dump_driver_letter);
   fclose(meta);

   if (verbose) {
      fprintf(stderr,
              "[cmd_dump: %s (batch 0x%" PRIx64
              ", %u bytes) +%u BOs, platform=%d]\n",
              meta_path, batch_addr, batch_size, extra_count,
              cmd_dump_platform);
   }
}

static void
dump_execbuffer2(int fd, struct drm_i915_gem_execbuffer2 *execbuffer2)
{
   TRACE_FUNC("fd=%d, execbuffer2=%p", fd, (void *)execbuffer2);
   struct drm_i915_gem_exec_object2 *exec_objects =
      (struct drm_i915_gem_exec_object2 *) (uintptr_t) execbuffer2->buffers_ptr;
   uint32_t ring_flag = execbuffer2->flags & I915_EXEC_RING_MASK;
   uint32_t offset;
   struct drm_i915_gem_exec_object2 *obj;
   struct bo *bo, *batch_bo;
   int batch_index;
   void *data;

   ensure_device_info(fd);

   if (capture_finished)
      return;

   if (!aub_file.file) {
      aub_file_init(&aub_file, output_file,
                    verbose == 2 ? stdout : NULL,
                    device, program_invocation_short_name);
      aub_write_default_setup(&aub_file);

      if (verbose)
         printf("[running, output file %s, chipset id 0x%04x, gen %d]\n",
                output_filename, device, devinfo.ver);
   }

   if (aub_use_execlists(&aub_file))
      offset = 0x1000;
   else
      offset = aub_gtt_size(&aub_file);

   for (uint32_t i = 0; i < execbuffer2->buffer_count; i++) {
      obj = &exec_objects[i];
      bo = get_bo(fd, obj->handle);

      /* If bo->size == 0, this means they passed us an invalid
       * buffer.  The kernel will reject it and so should we.
       */
      if (bo->size == 0) {
         if (verbose)
            printf("BO #%d is invalid!\n", obj->handle);
         return;
      }

      if (obj->flags & EXEC_OBJECT_PINNED) {
         if (bo->offset != obj->offset)
            bo->gtt_mapped = false;
         bo->offset = obj->offset;
      } else {
         if (obj->alignment != 0)
            offset = align(offset, obj->alignment);
         bo->offset = offset;
         offset = align(offset + bo->size + 4095, 4096);
      }

      if (bo->map == NULL && bo->size > 0)
         bo->map = gem_mmap(fd, obj->handle, 0, bo->size);
      fail_if(bo->map == MAP_FAILED, "bo mmap failed\n");
   }

   uint64_t current_frame_id = 0;
   if (frame_id >= 0) {
      for (uint32_t i = 0; i < execbuffer2->buffer_count; i++) {
         obj = &exec_objects[i];
         bo = get_bo(fd, obj->handle);

         /* Check against frame_id requirements. */
         if (memcmp(bo->map, intel_debug_identifier(),
                    intel_debug_identifier_size()) == 0) {
            const struct intel_debug_block_frame *frame_desc =
               intel_debug_get_identifier_block(bo->map, bo->size,
                                                INTEL_DEBUG_BLOCK_TYPE_FRAME);

            current_frame_id = frame_desc ? frame_desc->frame_id : 0;
            break;
         }
      }
   }

   if (verbose)
      printf("Dumping execbuffer2 (frame_id=%"PRIu64", buffers=%u):\n",
             current_frame_id, execbuffer2->buffer_count);

   /* Check whether we can stop right now. */
   if (frame_id >= 0) {
      if (current_frame_id < frame_id)
         return;

      if (current_frame_id > frame_id) {
         aub_file_finish(&aub_file);
         capture_finished = true;
         return;
      }
   }


   /* Map buffers into the PPGTT. */
   for (uint32_t i = 0; i < execbuffer2->buffer_count; i++) {
      obj = &exec_objects[i];
      bo = get_bo(fd, obj->handle);

      if (verbose) {
         printf("BO #%d (%dB) @ 0x%" PRIx64 "\n",
                obj->handle, bo->size, bo->offset);
      }

      if (aub_use_execlists(&aub_file) && !bo->gtt_mapped) {
         aub_map_ppgtt(&aub_file, bo->offset, bo->size);
         bo->gtt_mapped = true;
      }
   }

   /* Write the buffer content into the Aub. */
   batch_index = (execbuffer2->flags & I915_EXEC_BATCH_FIRST) ? 0 :
      execbuffer2->buffer_count - 1;
   batch_bo = get_bo(fd, exec_objects[batch_index].handle);
   for (uint32_t i = 0; i < execbuffer2->buffer_count; i++) {
      obj = &exec_objects[i];
      bo = get_bo(fd, obj->handle);

      if (obj->relocation_count > 0)
         data = relocate_bo(fd, bo, execbuffer2, obj);
      else
         data = bo->map;

      bool write = !capture_only || (obj->flags & EXEC_OBJECT_CAPTURE);

      if (write && bo->dirty) {
         if (bo == batch_bo) {
            aub_write_trace_block(&aub_file, AUB_TRACE_TYPE_BATCH,
                                  GET_PTR(data), bo->size, bo->offset);
         } else {
            aub_write_trace_block(&aub_file, AUB_TRACE_TYPE_NOTYPE,
                                  GET_PTR(data), bo->size, bo->offset);
         }

         if (!bo->user_mapped)
            bo->dirty = false;
      }

      if (data != bo->map)
         free(data);
   }

   uint32_t ctx_id = execbuffer2->rsvd1;

   aub_write_exec(&aub_file, ctx_id,
                  batch_bo->offset + execbuffer2->batch_start_offset,
                  offset, engine_class_from_ring_flag(ring_flag));

   /* Optional CmdParser-format side-channel dump. */
   if (cmd_dump_dir && batch_bo->map) {
      struct cmd_dump_bo_entry extras[256];
      uint32_t extra_count = 0;
      for (uint32_t i = 0; i < execbuffer2->buffer_count &&
                           extra_count < ARRAY_SIZE(extras); i++) {
         struct bo *bo = get_bo(fd, exec_objects[i].handle);
         if (bo == batch_bo || bo->size == 0 || bo->map == NULL)
            continue;
         extras[extra_count++] = (struct cmd_dump_bo_entry){
            .addr = bo->offset,
            .data = GET_PTR(bo->map),
            .size = bo->size,
         };
      }
      /* CmdParser decodes the entry-point file sequentially from offset 0,
       * treating file offset 0 as the GPU address we report. The batch may
       * not begin at the very start of the BO (anv embeds the debug
       * identifier blob there), so slice the BO down to [batch_start..end]. */
      uint64_t batch_gpu_addr =
         batch_bo->offset + execbuffer2->batch_start_offset;
      uint64_t bo_off = batch_gpu_addr - batch_bo->offset;
      const uint8_t *batch_ptr = (const uint8_t *)GET_PTR(batch_bo->map) + bo_off;
      uint32_t batch_bytes = batch_bo->size - (uint32_t)bo_off;
      cmd_dump_submission(
         fd, ring_flag, engine_class_from_ring_flag(ring_flag),
         batch_gpu_addr, batch_ptr, batch_bytes,
         extras, extra_count);
   }

   if (device_override &&
       (execbuffer2->flags & I915_EXEC_FENCE_ARRAY) != 0) {
      struct drm_i915_gem_exec_fence *fences =
         (void*)(uintptr_t)execbuffer2->cliprects_ptr;
      for (uint32_t i = 0; i < execbuffer2->num_cliprects; i++) {
         if ((fences[i].flags & I915_EXEC_FENCE_SIGNAL) != 0) {
            struct drm_syncobj_array arg = {
               .handles = (uintptr_t)&fences[i].handle,
               .count_handles = 1,
               .pad = 0,
            };
            libc_ioctl(fd, DRM_IOCTL_SYNCOBJ_SIGNAL, &arg);
         }
      }
   }
}

static void
add_new_bo(unsigned fd, int handle, uint64_t size, void *map)
{
   TRACE_FUNC("fd=%u, handle=%d, size=%" PRIu64 ", map=%p",
              fd, handle, size, map);
   struct bo *bo = &bos[handle + fd * MAX_BO_COUNT];

   fail_if(handle >= MAX_BO_COUNT, "bo handle out of range\n");
   fail_if(fd >= MAX_FD_COUNT, "bo fd out of range\n");
   fail_if(size == 0, "bo size is invalid\n");

   bo->size = size;
   bo->map = map;
   bo->user_mapped = false;
   bo->gtt_mapped = false;
}

static enum intel_engine_class
engine_class_from_xe(uint16_t xe_class)
{
   switch (xe_class) {
   case DRM_XE_ENGINE_CLASS_RENDER:        return INTEL_ENGINE_CLASS_RENDER;
   case DRM_XE_ENGINE_CLASS_COPY:          return INTEL_ENGINE_CLASS_COPY;
   case DRM_XE_ENGINE_CLASS_VIDEO_DECODE:  return INTEL_ENGINE_CLASS_VIDEO;
   case DRM_XE_ENGINE_CLASS_VIDEO_ENHANCE: return INTEL_ENGINE_CLASS_VIDEO_ENHANCE;
   case DRM_XE_ENGINE_CLASS_COMPUTE:       return INTEL_ENGINE_CLASS_COMPUTE;
   default:                                return INTEL_ENGINE_CLASS_INVALID;
   }
}

static struct xe_exec_queue *
get_xe_queue(unsigned fd, uint32_t queue_id)
{
   fail_if(fd >= MAX_FD_COUNT, "xe queue fd out of range\n");
   fail_if(queue_id >= MAX_XE_QUEUE_COUNT, "xe queue id out of range\n");
   return &xe_queues[queue_id + fd * MAX_XE_QUEUE_COUNT];
}

/* mmap the contents of an Xe BO read-only, so we can snapshot it into the
 * AUB. Uses libc_ioctl/mmap directly so we don't recurse through our own
 * interposers. */
static void *
xe_gem_mmap(int fd, uint32_t handle, uint64_t size)
{
   struct drm_xe_gem_mmap_offset mmo = { .handle = handle };
   if (libc_ioctl(fd, DRM_IOCTL_XE_GEM_MMAP_OFFSET, &mmo) != 0)
      return MAP_FAILED;
   return mmap(NULL, size, PROT_READ, MAP_SHARED, fd, mmo.offset);
}

/* Capture an Xe submission into the AUB. The model is much simpler than i915:
 *  - GPU virtual addresses are assigned by VM_BIND, not per-submit relocations.
 *  - Engine class comes from the exec_queue (recorded at queue create time).
 *  - The submission only carries a batch address (or array of addresses).
 */
static void
dump_xe_exec(int fd, struct drm_xe_exec *exec)
{
   TRACE_FUNC("fd=%d, exec=%p", fd, (void *)exec);

   if (verbose)
      fprintf(stderr,
              "[xe exec: queue=%u address=0x%" PRIx64
              " num_batch_buffer=%u]\n",
              exec->exec_queue_id, (uint64_t)exec->address,
              exec->num_batch_buffer);

   if (capture_finished)
      return;

   /* Make sure the AUB header has been written. maybe_init() opens the
    * file, but only writes the header lazily on first submission, mirroring
    * dump_execbuffer2. */
   if (!aub_file.file) {
      aub_file_init(&aub_file, output_file,
                    verbose == 2 ? stdout : NULL,
                    device, program_invocation_short_name);
      aub_write_default_setup(&aub_file);

      if (verbose)
         printf("[running, output file %s, chipset id 0x%04x, gen %d]\n",
                output_filename, device, devinfo.ver);
   }

   /* We only handle the common single-batch case for now. */
   if (exec->num_batch_buffer != 1) {
      if (verbose)
         fprintf(stderr, "[dump_xe_exec: skip num_batch_buffer=%u]\n",
                 exec->num_batch_buffer);
      return;
   }

   /* We only handle render/copy/video engines for now.
    * TODO: Handle compute queue as well.
    */
   struct xe_exec_queue *q = get_xe_queue(fd, exec->exec_queue_id);
   enum intel_engine_class engine =
      q->valid ? q->engine_class : INTEL_ENGINE_CLASS_RENDER;
   if (engine != INTEL_ENGINE_CLASS_RENDER &&
       engine != INTEL_ENGINE_CLASS_COPY &&
       engine != INTEL_ENGINE_CLASS_VIDEO) {
      fprintf(stderr, "[dump_xe_exec: skip due to unsupported engine %u]\n",
              engine);
      return;
   }

   /* Mesa passes the batch address in canonical 48-bit form (sign-extended
    * through bits 63:48 when bit 47 is set), but VM_BIND records GPU VAs
    * with the high bits zero. Strip the sign-extension so the lookup
    * matches.
    */
   uint64_t batch_addr = exec->address & ((1ULL << 48) - 1);

   /* Locate the batch BO and PPGTT-map every bound BO. We have to walk the
    * full per-fd table because Xe BOs don't accompany the EXEC ioctl. */
   struct bo *base = &bos[fd * MAX_BO_COUNT];
   struct bo *batch_bo = NULL;
   for (uint32_t i = 0; i < MAX_BO_COUNT; i++) {
      struct bo *bo = &base[i];
      if (bo->size == 0 || bo->offset == 0)
         continue;

      if (batch_addr >= bo->offset && batch_addr < bo->offset + bo->size)
         batch_bo = bo;

      if (!bo->gtt_mapped) {
         aub_map_ppgtt(&aub_file, bo->offset, bo->size);
         bo->gtt_mapped = true;
      }
   }

   if (batch_bo == NULL) {
      if (verbose) {
         fprintf(stderr, "[dump_xe_exec: no BO covers batch addr 0x%" PRIx64
                         " queue=%u; bound BOs:]\n",
                 batch_addr, exec->exec_queue_id);
         for (uint32_t i = 0; i < MAX_BO_COUNT; i++) {
            struct bo *bo = &base[i];
            if (bo->size == 0)
               continue;
            fprintf(stderr,
                    "[  handle=%u size=%u offset=0x%" PRIx64
                    " dirty=%d user_mapped=%d gtt=%d]\n",
                    i, bo->size, bo->offset, bo->dirty,
                    bo->user_mapped, bo->gtt_mapped);
         }
      }
      return;
   }

   /* Upload current BO contents for everything dirty. We treat all BOs as
    * potentially-needed since we don't know which the batch references.
    * TODO: Find way to reduce iterations over this loop as there are a lot of them.
    */
   for (uint32_t i = 0; i < MAX_BO_COUNT; i++) {
      struct bo *bo = &base[i];
      if (bo->size == 0 || bo->offset == 0 || !bo->dirty)
         continue;

      if (bo->map == NULL) {
         bo->map = xe_gem_mmap(fd, i, bo->size);
         if (bo->map == MAP_FAILED) {
            bo->map = NULL;
            continue;
         }
      }

      uint32_t type = (bo == batch_bo) ? AUB_TRACE_TYPE_BATCH
                                       : AUB_TRACE_TYPE_NOTYPE;
      aub_write_trace_block(&aub_file, type, GET_PTR(bo->map),
                            bo->size, bo->offset);

      if (!bo->user_mapped)
         bo->dirty = false;
   }

   uint32_t ctx_id = q->valid ? q->aub_ctx_id : 0;
   aub_write_exec(&aub_file, ctx_id, batch_addr,
                  aub_gtt_size(&aub_file), engine);

   /* Optional CmdParser-format side-channel dump. */
   if (cmd_dump_dir && batch_bo->map) {
      struct cmd_dump_bo_entry extras[256];
      uint32_t extra_count = 0;
      for (uint32_t i = 0; i < MAX_BO_COUNT &&
                           extra_count < ARRAY_SIZE(extras); i++) {
         struct bo *bo = &base[i];
         if (bo == batch_bo || bo->size == 0 || bo->offset == 0 ||
             bo->map == NULL)
            continue;
         extras[extra_count++] = (struct cmd_dump_bo_entry){
            .addr = bo->offset,
            .data = GET_PTR(bo->map),
            .size = bo->size,
         };
      }
      /* See dump_execbuffer2 for the rationale: slice the batch BO so that
       * file offset 0 corresponds to the GPU address we report. */
      uint64_t bo_off = batch_addr - batch_bo->offset;
      const uint8_t *batch_ptr = (const uint8_t *)GET_PTR(batch_bo->map) + bo_off;
      uint32_t batch_bytes = batch_bo->size - (uint32_t)bo_off;
      cmd_dump_submission(fd, exec->exec_queue_id, engine,
                                batch_addr, batch_ptr, batch_bytes,
                                extras, extra_count);
   }
}

static void
remove_bo(int fd, int handle)
{
   TRACE_FUNC("fd=%d, handle=%d", fd, handle);
   struct bo *bo = get_bo(fd, handle);

   if (bo->map && !IS_USERPTR(bo->map))
      munmap(bo->map, bo->size);
   memset(bo, 0, sizeof(*bo));
}

__attribute__ ((visibility ("default"))) int
close(int fd)
{
   TRACE_FUNC("fd=%d", fd);
   if (fd == drm_fd) {
      drm_fd = -1;
      drm_kmd = INTEL_KMD_TYPE_INVALID;
   }

   return libc_close(fd);
}

static int
get_pci_id(int fd, int *pci_id)
{
   TRACE_FUNC("fd=%d, pci_id=%p", fd, (void *)pci_id);
   if (device_override) {
      *pci_id = device;
      return 0;
   }

   switch (drm_kmd) {
   case INTEL_KMD_TYPE_I915:
      return intel_gem_get_param(fd, I915_PARAM_CHIPSET_ID, pci_id) ? 0 : -1;
   case INTEL_KMD_TYPE_XE: {
      /* Query device id via DRM_IOCTL_XE_DEVICE_QUERY(CONFIG). Two-step:
       * first call returns required size, second call fills the buffer. */
      struct drm_xe_device_query query = {
         .query = DRM_XE_DEVICE_QUERY_CONFIG,
      };
      if (libc_ioctl(fd, DRM_IOCTL_XE_DEVICE_QUERY, &query) != 0)
         return -1;

      struct drm_xe_query_config *config = calloc(1, query.size);
      if (config == NULL)
         return -1;
      query.data = (uintptr_t)config;
      if (libc_ioctl(fd, DRM_IOCTL_XE_DEVICE_QUERY, &query) != 0) {
         free(config);
         return -1;
      }

      *pci_id = config->info[DRM_XE_QUERY_CONFIG_REV_AND_DEVICE_ID] & 0xffff;
      free(config);
      return 0;
   }
   default:
      return -1;
   }
}

/* Detect the KMD type for a freshly-latched drm_fd. Uses libc_ioctl directly
 * (rather than going through libdrm's drmGetVersion) because we are already
 * inside the LD_PRELOAD ioctl interposer with the reentrancy guard set, and
 * to avoid pulling more libdrm code paths into this shim. */
static enum intel_kmd_type
detect_drm_kmd(int fd)
{
   char name[16] = {0};
   struct drm_version version = {
      .name_len = sizeof(name) - 1,
      .name = name,
   };

   if (libc_ioctl(fd, DRM_IOCTL_VERSION, &version) != 0)
      return INTEL_KMD_TYPE_INVALID;

   if (strcmp(name, "i915") == 0)
      return INTEL_KMD_TYPE_I915;
   if (strcmp(name, "xe") == 0)
      return INTEL_KMD_TYPE_XE;
   return INTEL_KMD_TYPE_INVALID;
}

static void
maybe_init(int fd)
{
   TRACE_FUNC("fd=%d", fd);
   static bool initialized = false;
   FILE *config;
   char *key, *value;

   if (initialized)
      return;

   initialized = true;

   const char *config_path = os_get_option("INTEL_DUMP_GPU_CONFIG");
   fail_if(config_path == NULL, "INTEL_DUMP_GPU_CONFIG is not set\n");

   config = fopen(config_path, "r");
   fail_if(config == NULL, "failed to open file %s\n", config_path);

   while (fscanf(config, "%m[^=]=%m[^\n]\n", &key, &value) != EOF) {
      if (!strcmp(key, "verbose")) {
         if (!strcmp(value, "1")) {
            verbose = 1;
         } else if (!strcmp(value, "2")) {
            verbose = 2;
         }
      } else if (!strcmp(key, "device")) {
         fail_if(device != 0, "Device/Platform override specified multiple times.\n");
         fail_if(sscanf(value, "%i", &device) != 1,
                 "failed to parse device id '%s'\n",
                 value);
         device_override = true;
      } else if (!strcmp(key, "platform")) {
         fail_if(device != 0, "Device/Platform override specified multiple times.\n");
         device = intel_device_name_to_pci_device_id(value);
         fail_if(device == -1, "Unknown platform '%s'\n", value);
         device_override = true;
      } else if (!strcmp(key, "file")) {
         free(output_filename);
         if (output_file)
            fclose(output_file);
         output_filename = strdup(value);
         output_file = fopen(output_filename, "w+");
         fail_if(output_file == NULL,
                 "failed to open file '%s'\n",
                 output_filename);
      } else if (!strcmp(key, "capture_only")) {
         capture_only = atoi(value);
      } else if (!strcmp(key, "frame")) {
         frame_id = atol(value);
      } else if (!strcmp(key, "cmd_dump_dir")) {
         free((void *)(uintptr_t)cmd_dump_dir);
         cmd_dump_dir = strdup(value);
      } else if (!strcmp(key, "cmd_dump_platform")) {
         cmd_dump_platform = atoi(value);
      } else if (!strcmp(key, "cmd_dump_driver")) {
         if (value[0])
            cmd_dump_driver_letter = value[0];
      } else if (!strcmp(key, "cmd_dump_trim_pad")) {
         cmd_dump_trim_pad = (uint32_t)atoi(value);
      } else {
         fprintf(stderr, "unknown option '%s'\n", key);
      }

      free(key);
      free(value);
   }
   fclose(config);

   bos = calloc(MAX_FD_COUNT * MAX_BO_COUNT, sizeof(bos[0]));
   fail_if(bos == NULL, "out of memory\n");

   xe_queues = calloc(MAX_FD_COUNT * MAX_XE_QUEUE_COUNT, sizeof(xe_queues[0]));
   fail_if(xe_queues == NULL, "out of memory\n");

   fail_if(get_pci_id(fd, &device) != 0, "failed to get pci id\n");

   /* Populate the global devinfo from the pci id. Without this the verbose
    * banner prints "gen 0", and Xe-only paths (which never go through
    * ensure_device_info()) would not have a valid devinfo to consult. */
   fail_if(!intel_get_device_info_from_pci_id(device, &devinfo),
           "failed to identify chipset 0x%04x.\n", device);

   aub_file_init(&aub_file, output_file,
                 verbose == 2 ? stdout : NULL,
                 device, program_invocation_short_name);
   aub_write_default_setup(&aub_file);

   /* CmdParser-format dumping is configured via the wrapper's --cmd-dump-*
    * options (config keys cmd_dump_dir/cmd_dump_platform/cmd_dump_driver/
    * cmd_dump_trim_pad). It is disabled unless cmd_dump_dir names a directory;
    * cmd_dump_platform (an IGFX_* PRODUCT_FAMILY integer) is then required.
    * cmd_dump_driver is the driver letter ('V', 'O', default V) and
    * cmd_dump_trim_pad the trailing-zero-trim margin in bytes (default 0,
    * i.e. trimming disabled). */
   if (cmd_dump_dir && cmd_dump_dir[0]) {
      if (mkdir(cmd_dump_dir, 0755) != 0 && errno != EEXIST) {
         fprintf(stderr,
                 "[intel_dump_gpu] cmd_dump: failed to create dir "
                 "%s: %s; disabling cmd dump\n",
                 cmd_dump_dir, strerror(errno));
         free((void *)(uintptr_t)cmd_dump_dir);
         cmd_dump_dir = NULL;
      }
   } else {
      free((void *)(uintptr_t)cmd_dump_dir);
      cmd_dump_dir = NULL;
   }

   if (cmd_dump_dir && cmd_dump_platform <= 0) {
      cmd_dump_platform = auto_detect_cmd_dump_platform(fd);
      if (cmd_dump_platform <= 0) {
         fprintf(stderr,
                 "[intel_dump_gpu] cmd_dump: unable to autodetect platform. "
                 "(IGFX_* PRODUCT_FAMILY integer); disabling cmd dump. "
                 "Use --cmd-dump-platform to provide a valid PRODUCT_FAMILY integer\n");
         free((void *)(uintptr_t)cmd_dump_dir);
         cmd_dump_dir = NULL;
      }
   }

   if (cmd_dump_dir && verbose) {
      fprintf(stderr,
              "[intel_dump_gpu] cmd_dump enabled: dir=%s "
              "platform=%d driver=%c trim_pad=%u\n",
              cmd_dump_dir, cmd_dump_platform,
              cmd_dump_driver_letter, cmd_dump_trim_pad);
   }

   if (verbose)
      printf("[running, output file %s, chipset id 0x%04x, gen %d]\n",
             output_filename, device, devinfo.ver);
}

static int
intercept_ioctl(int fd, unsigned long request, ...)
{
   TRACE_FUNC("fd=%d, request=0x%lx", fd, request);
   va_list args;
   void *argp;
   int ret;
   struct stat buf;

   va_start(args, request);
   argp = va_arg(args, void *);
   va_end(args);

   if (_IOC_TYPE(request) == DRM_IOCTL_BASE &&
       drm_fd != fd && fstat(fd, &buf) == 0 &&
       (buf.st_mode & S_IFMT) == S_IFCHR && major(buf.st_rdev) == DRM_MAJOR) {
      drm_fd = fd;
      drm_kmd = detect_drm_kmd(fd);
      if (verbose)
         printf("[intercept drm ioctl on fd %d, kmd=%s]\n", fd,
                drm_kmd == INTEL_KMD_TYPE_I915 ? "i915" :
                drm_kmd == INTEL_KMD_TYPE_XE   ? "xe"   : "unknown");
   }

   if (fd == drm_fd) {
      maybe_init(fd);

      switch (request) {
      case DRM_IOCTL_SYNCOBJ_WAIT:
      case DRM_IOCTL_I915_GEM_WAIT: {
         if (device_override)
            return 0;
         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GET_RESET_STATS: {
         if (device_override) {
            struct drm_i915_reset_stats *stats = argp;

            stats->reset_count = 0;
            stats->batch_active = 0;
            stats->batch_pending = 0;
            return 0;
         }
         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GETPARAM: {
         struct drm_i915_getparam *getparam = argp;

         ensure_device_info(fd);

         if (getparam->param == I915_PARAM_CHIPSET_ID)
            return get_pci_id(fd, getparam->value);

         if (device_override) {
            switch (getparam->param) {
            case I915_PARAM_CS_TIMESTAMP_FREQUENCY:
               *getparam->value = devinfo.timestamp_frequency;
               return 0;

            case I915_PARAM_HAS_WAIT_TIMEOUT:
            case I915_PARAM_HAS_EXECBUF2:
            case I915_PARAM_MMAP_VERSION:
            case I915_PARAM_HAS_EXEC_ASYNC:
            case I915_PARAM_HAS_EXEC_FENCE:
            case I915_PARAM_HAS_EXEC_FENCE_ARRAY:
               *getparam->value = 1;
               return 0;

            case I915_PARAM_HAS_EXEC_SOFTPIN:
               *getparam->value = devinfo.ver >= 8 && devinfo.platform != INTEL_PLATFORM_CHV;
               return 0;

            default:
               return -1;
            }
         }

         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GEM_CONTEXT_GETPARAM: {
         struct drm_i915_gem_context_param *getparam = argp;

         ensure_device_info(fd);

         if (device_override) {
            switch (getparam->param) {
            case I915_CONTEXT_PARAM_GTT_SIZE:
               if (devinfo.platform == INTEL_PLATFORM_EHL)
                  getparam->value = 1ull << 36;
               else if (devinfo.ver >= 8 && devinfo.platform != INTEL_PLATFORM_CHV)
                  getparam->value = 1ull << 48;
               else
                  getparam->value = 1ull << 31;
               return 0;

            default:
               return -1;
            }
         }

         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GEM_EXECBUFFER: {
         static bool once;
         if (!once) {
            fprintf(stderr,
                    "application uses DRM_IOCTL_I915_GEM_EXECBUFFER, not handled\n");
            once = true;
         }
         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GEM_EXECBUFFER2:
      case DRM_IOCTL_I915_GEM_EXECBUFFER2_WR: {
         dump_execbuffer2(fd, argp);
         if (device_override)
            return 0;

         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_I915_GEM_CONTEXT_CREATE: {
         uint32_t *ctx_id = NULL;
         struct drm_i915_gem_context_create *create = argp;
         ret = 0;
         if (!device_override) {
            ret = libc_ioctl(fd, request, argp);
            ctx_id = &create->ctx_id;
         }

         if (ret == 0)
            create->ctx_id = aub_write_context_create(&aub_file, ctx_id);

         return ret;
      }

      case DRM_IOCTL_I915_GEM_CONTEXT_CREATE_EXT: {
         uint32_t *ctx_id = NULL;
         struct drm_i915_gem_context_create_ext *create = argp;
         ret = 0;
         if (!device_override) {
            ret = libc_ioctl(fd, request, argp);
            ctx_id = &create->ctx_id;
         }

         if (ret == 0)
            create->ctx_id = aub_write_context_create(&aub_file, ctx_id);

         return ret;
      }

      case DRM_IOCTL_I915_GEM_CREATE: {
         struct drm_i915_gem_create *create = argp;

         ret = libc_ioctl(fd, request, argp);
         if (ret == 0)
            add_new_bo(fd, create->handle, create->size, NULL);

         return ret;
      }

      case DRM_IOCTL_I915_GEM_CREATE_EXT: {
         struct drm_i915_gem_create_ext *create = argp;

         ret = libc_ioctl(fd, request, argp);
         if (ret == 0)
            add_new_bo(fd, create->handle, create->size, NULL);

         return ret;
      }

      case DRM_IOCTL_I915_GEM_USERPTR: {
         struct drm_i915_gem_userptr *userptr = argp;

         ret = libc_ioctl(fd, request, argp);
         if (ret == 0)
            add_new_bo(fd, userptr->handle, userptr->user_size,
                       (void *) (uintptr_t) (userptr->user_ptr | USERPTR_FLAG));

         return ret;
      }

      case DRM_IOCTL_GEM_CLOSE: {
         struct drm_gem_close *close = argp;

         remove_bo(fd, close->handle);

         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_GEM_OPEN: {
         struct drm_gem_open *open = argp;

         ret = libc_ioctl(fd, request, argp);
         if (ret == 0)
            add_new_bo(fd, open->handle, open->size, NULL);

         return ret;
      }

      case DRM_IOCTL_PRIME_FD_TO_HANDLE: {
         struct drm_prime_handle *prime = argp;

         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            off_t size;

            size = lseek(prime->fd, 0, SEEK_END);
            fail_if(size == -1, "failed to get prime bo size\n");
            add_new_bo(fd, prime->handle, size, NULL);

         }

         return ret;
      }

      case DRM_IOCTL_I915_GEM_MMAP: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_i915_gem_mmap *mmap = argp;
            struct bo *bo = get_bo(fd, mmap->handle);
            bo->user_mapped = true;
            bo->dirty = true;
         }
         return ret;
      }

      case DRM_IOCTL_I915_GEM_MMAP_OFFSET: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_i915_gem_mmap_offset *mmap = argp;
            struct bo *bo = get_bo(fd, mmap->handle);
            bo->user_mapped = true;
            bo->dirty = true;
         }
         return ret;
      }

      /* ------------------------------------------------------------------
       * Xe KMD ioctls. These request numbers are distinct from i915's so
       * keeping them in the same switch is fine.
       * ------------------------------------------------------------------ */

      case DRM_IOCTL_XE_GEM_CREATE: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_xe_gem_create *create = argp;
            add_new_bo(fd, create->handle, create->size, NULL);
            /* Contents are unknown until userspace writes via the mmap
             * returned by GEM_MMAP_OFFSET, so flag dirty pre-emptively. */
            struct bo *bo = get_bo(fd, create->handle);
            bo->dirty = true;
         }
         return ret;
      }

      case DRM_IOCTL_XE_GEM_MMAP_OFFSET: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_xe_gem_mmap_offset *mmo = argp;
            /* The PCI_BARRIER flavour uses handle==0 and isn't a real BO. */
            if (mmo->handle != 0) {
               struct bo *bo = get_bo(fd, mmo->handle);
               bo->user_mapped = true;
               bo->dirty = true;
            }
         }
         return ret;
      }

      case DRM_IOCTL_XE_VM_BIND: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_xe_vm_bind *bind = argp;
            const struct drm_xe_vm_bind_op *ops;

            if (bind->num_binds == 1) {
               ops = &(bind->bind);
            } else {
               ops = (const struct drm_xe_vm_bind_op *)(uintptr_t)
                     bind->vector_of_binds;
            }

            if (verbose)
               fprintf(stderr, "[xe vm_bind: vm_id=%u num_binds=%u]\n",
                       bind->vm_id, bind->num_binds);

            for (uint32_t i = 0; i < bind->num_binds; i++) {
               const struct drm_xe_vm_bind_op *op = &ops[i];
               if (verbose) {
                  fprintf(stderr,
                          "[xe vm_bind op[%u]: op=%u obj=%u addr=0x%" PRIx64
                          " range=0x%" PRIx64 " flags=0x%x]\n",
                          i, op->op, op->obj, (uint64_t)op->addr,
                          (uint64_t)op->range, op->flags);
               }
               if (op->op != DRM_XE_VM_BIND_OP_MAP)
                  continue; /* MAP_USERPTR / UNMAP / PREFETCH: skip for now */
               if (op->obj == 0)
                  continue;
               struct bo *bo = get_bo(fd, op->obj);
               if (bo->size == 0)
                  continue;
               if (bo->offset != op->addr) {
                  bo->offset = op->addr;
                  bo->gtt_mapped = false;
                  bo->dirty = true;
               }
            }
         }
         return ret;
      }

      case DRM_IOCTL_XE_EXEC_QUEUE_CREATE: {
         ret = libc_ioctl(fd, request, argp);
         if (ret == 0) {
            struct drm_xe_exec_queue_create *create = argp;
            const struct drm_xe_engine_class_instance *insts =
               (const struct drm_xe_engine_class_instance *)(uintptr_t)
               create->instances;
            uint16_t xe_class = (create->width && create->num_placements && insts)
                                ? insts[0].engine_class
                                : DRM_XE_ENGINE_CLASS_RENDER;

            struct xe_exec_queue *q = get_xe_queue(fd, create->exec_queue_id);
            q->valid = true;
            q->engine_class = engine_class_from_xe(xe_class);

            /* Create a matching AUB context. The aub_file may not be open
             * yet on the first queue create; allocate it lazily. */
            if (!aub_file.file) {
               aub_file_init(&aub_file, output_file,
                             verbose == 2 ? stdout : NULL,
                             device, program_invocation_short_name);
               aub_write_default_setup(&aub_file);
               if (verbose)
                  printf("[running, output file %s, chipset id 0x%04x, gen %d]\n",
                         output_filename, device, devinfo.ver);
            }
            uint32_t aub_ctx_id = aub_write_context_create(&aub_file, NULL);
            q->aub_ctx_id = aub_ctx_id;

            if (verbose)
               fprintf(stderr,
                       "[xe exec_queue_create: queue=%u xe_class=%u"
                       " engine=%d aub_ctx=%u]\n",
                       create->exec_queue_id, xe_class,
                       (int)q->engine_class, aub_ctx_id);
         }
         return ret;
      }

      case DRM_IOCTL_XE_EXEC: {
         dump_xe_exec(fd, argp);
         if (device_override)
            return 0;
         return libc_ioctl(fd, request, argp);
      }

      case DRM_IOCTL_XE_WAIT_USER_FENCE: {
         if (device_override)
            return 0;
         return libc_ioctl(fd, request, argp);
      }

      default:
         return libc_ioctl(fd, request, argp);
      }
   } else {
      return libc_ioctl(fd, request, argp);
   }
}

__attribute__ ((visibility ("default"))) int
ioctl(int fd, unsigned long request, ...)
{
   TRACE_FUNC("fd=%d, request=0x%lx", fd, request);
   static thread_local bool entered = false;
   va_list args;
   void *argp;
   int ret;

   va_start(args, request);
   argp = va_arg(args, void *);
   va_end(args);

   /* Some of the functions called by intercept_ioctl call ioctls of their
    * own. These need to go to the libc ioctl instead of being passed back to
    * intercept_ioctl to avoid a stack overflow. */
   if (entered) {
      return libc_ioctl(fd, request, argp);
   } else {
      entered = true;
      ret = intercept_ioctl(fd, request, argp);
      entered = false;
      return ret;
   }
}

static void
init(void)
{
   TRACE_FUNC("");
   libc_close = dlsym(RTLD_NEXT, "close");
   libc_ioctl = dlsym(RTLD_NEXT, "ioctl");
   libc_munmap = dlsym(RTLD_NEXT, "munmap");
   fail_if(libc_close == NULL || libc_ioctl == NULL,
           "failed to get libc ioctl or close\n");
}

static int
close_init_helper(int fd)
{
   TRACE_FUNC("fd=%d", fd);
   init();
   return libc_close(fd);
}

static int
ioctl_init_helper(int fd, unsigned long request, ...)
{
   TRACE_FUNC("fd=%d, request=0x%lx", fd, request);
   va_list args;
   void *argp;

   va_start(args, request);
   argp = va_arg(args, void *);
   va_end(args);

   init();
   return libc_ioctl(fd, request, argp);
}

static int
munmap_init_helper(void *addr, size_t length)
{
   TRACE_FUNC("addr=%p, length=%zu", addr, length);
   init();
   for (uint32_t i = 0; i < MAX_FD_COUNT * MAX_BO_COUNT; i++) {
      struct bo *bo = &bos[i];
      if (bo->map == addr) {
         bo->user_mapped = false;
         break;
      }
   }
   return libc_munmap(addr, length);
}

static void __attribute__ ((destructor))
fini(void)
{
   TRACE_FUNC("");
   if (devinfo.ver != 0) {
      free(output_filename);
      if (!capture_finished)
         aub_file_finish(&aub_file);
      free(bos);
   }
}
