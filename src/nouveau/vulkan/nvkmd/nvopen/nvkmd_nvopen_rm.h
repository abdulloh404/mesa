/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 *
 * Clean C interface to NVIDIA open-gpu-kernel-modules
 * (/dev/nvidiactl, /dev/nvidiaN, and nvidia-drm).
 *
 * Intentionally includes no NVIDIA SDK headers so Mesa and Rust bindgen
 * never encounter typedef or macro collisions (such as NvBool / nvtypes.h).
 */
#ifndef NVKMD_NVOPEN_RM_H
#define NVKMD_NVOPEN_RM_H 1

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct nvopen_pdev;
struct nvopen_dev;
struct nvopen_bo;
struct nvopen_chan;

struct nvopen_zcull_info {
   uint32_t width_align_pixels;
   uint32_t height_align_pixels;
   uint32_t pixel_squares_by_aliquots;
   uint32_t aliquot_total;
   uint32_t zcull_region_byte_multiplier;
   uint32_t zcull_region_header_size;
   uint32_t zcull_subregion_header_size;
   uint32_t subregion_count;
   uint32_t subregion_width_align_pixels;
   uint32_t subregion_height_align_pixels;
   uint32_t ctxsw_size;
   uint32_t ctxsw_align;
};

struct nvopen_gpu_props {
   uint32_t gpu_id;
   uint32_t device_instance;
   uint32_t minor_num;
   uint16_t pci_device_id;
   uint16_t chipset;
   uint8_t gpc_count;
   uint16_t tpc_count;

   uint64_t vram_size_B;
   uint64_t bar1_size_B;

   uint16_t cls_eng3d;
   uint16_t cls_compute;
   uint16_t cls_copy;
   uint16_t cls_m2mf;
   uint16_t cls_eng2d;
   uint16_t cls_gpfifo;
   uint16_t cls_usermode;

   uint32_t generic_page_kind;
   bool supports_semsurf;
   bool supports_sync_fd;
   bool has_transfer_queue;

   bool has_zcull_info;
   struct nvopen_zcull_info zcull_info;
};

struct nvopen_bo_info {
   uint64_t size_B;
   uint64_t map_offset;
   uint32_t page_size_B;
   uint32_t gem_handle;
   uint32_t rm_handle;
   uint8_t pte_kind;
   uint16_t tile_mode;
   bool is_vidmem;
   bool is_coherent;
};

struct nvopen_push_seg {
   uint64_t addr;
   uint32_t size_B;
   bool no_prefetch;
};

struct nvopen_sync_op {
   uint32_t syncobj;
   uint64_t timeline_value; /* 0 for binary syncobj */
};

#define NVOPEN_MAX_CHAN_MARKS 32u

struct nvopen_chan_marks {
   uint32_t count;
   uint32_t chan_handle[NVOPEN_MAX_CHAN_MARKS];
   uint64_t target_seq[NVOPEN_MAX_CHAN_MARKS];
};

int nvopen_pdev_probe(const char *render_path,
                    struct nvopen_pdev **pdev_out,
                    struct nvopen_gpu_props *props_out);
void nvopen_pdev_destroy(struct nvopen_pdev *pdev);
uint64_t nvopen_pdev_get_vram_used(struct nvopen_pdev *pdev);

int nvopen_dev_create(struct nvopen_pdev *pdev,
                    uint64_t internal_va_base,
                    uint64_t internal_va_size,
                    struct nvopen_dev **dev_out);
void nvopen_dev_destroy(struct nvopen_dev *dev);
int nvopen_dev_drm_fd(const struct nvopen_dev *dev);
uint64_t nvopen_dev_get_timestamp(struct nvopen_dev *dev);
void nvopen_dev_snapshot_chan_marks(struct nvopen_dev *dev,
                                  struct nvopen_chan_marks *marks_out);
bool nvopen_dev_chan_marks_passed(struct nvopen_dev *dev,
                                const struct nvopen_chan_marks *marks);
int nvopen_dev_wait_syncs(struct nvopen_dev *dev,
                        const struct nvopen_sync_op *waits,
                        uint32_t wait_count);
int nvopen_dev_signal_syncs(struct nvopen_dev *dev,
                          const struct nvopen_sync_op *signals,
                          uint32_t signal_count);

int nvopen_bo_alloc(struct nvopen_dev *dev,
                  uint64_t size_B,
                  uint64_t align_B,
                  bool vram,
                  bool allow_gart_fallback,
                  bool coherent,
                  bool allow_compr,
                  uint8_t pte_kind,
                  uint16_t tile_mode,
                  struct nvopen_bo **bo_out);
int nvopen_bo_import_dma_buf(struct nvopen_dev *dev,
                           int dmabuf_fd,
                           struct nvopen_bo **bo_out);
void nvopen_bo_unref(struct nvopen_bo *bo);
const struct nvopen_bo_info *nvopen_bo_get_info(const struct nvopen_bo *bo);
uint32_t nvopen_bo_log_handle(const struct nvopen_bo *bo);
void *nvopen_bo_map(struct nvopen_bo *bo, int prot, void *fixed_addr);
int nvopen_bo_export_dma_buf(struct nvopen_bo *bo, int *fd_out);

int nvopen_va_alloc(struct nvopen_dev *dev,
                  uint64_t fixed_addr,
                  uint64_t size_B,
                  uint64_t align_B,
                  bool fixed,
                  bool sparse,
                  uint32_t *va_handle_out,
                  uint64_t *addr_out);
void nvopen_va_free(struct nvopen_dev *dev, uint32_t va_handle);
int nvopen_va_bind(struct nvopen_dev *dev,
                 uint32_t va_handle,
                 uint64_t va_addr,
                 struct nvopen_bo *bo,
                 uint64_t bo_offset_B,
                 uint64_t range_B,
                 uint8_t pte_kind);
int nvopen_va_unbind(struct nvopen_dev *dev,
                   uint32_t va_handle,
                   uint64_t va_addr,
                   uint64_t range_B);

#define NVOPEN_CHAN_ENGINE_COPY    (1u << 0)
#define NVOPEN_CHAN_ENGINE_2D      (1u << 1)
#define NVOPEN_CHAN_ENGINE_3D      (1u << 2)
#define NVOPEN_CHAN_ENGINE_M2MF    (1u << 3)
#define NVOPEN_CHAN_ENGINE_COMPUTE (1u << 4)

int nvopen_chan_create(struct nvopen_dev *dev,
                     uint32_t engine_mask,
                     struct nvopen_chan **chan_out);
void nvopen_chan_destroy(struct nvopen_chan *chan);
int nvopen_chan_submit(struct nvopen_chan *chan,
                     const struct nvopen_push_seg *pushes,
                     uint32_t push_count,
                     const struct nvopen_sync_op *waits,
                     uint32_t wait_count,
                     const struct nvopen_sync_op *signals,
                     uint32_t signal_count);
int nvopen_chan_sync(struct nvopen_chan *chan);

#endif /* NVKMD_NVOPEN_RM_H */
