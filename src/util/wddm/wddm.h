/*
 * Copyright 2026 anonymix007
 * SPDX-License-Identifier: MIT
 */

#ifndef WDDM_H
#define WDDM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct wddm_adapter;
struct wddm_device;

struct wddm_luid {
   uint32_t low;
   uint32_t high;
};

struct wddm_pci_address {
   uint16_t domain;
   uint8_t bus;
   uint8_t dev;
   uint8_t func;
};

struct wddm_pci_ids {
   uint16_t vendor_id;
   uint16_t device_id;
   uint32_t subsys_id;
   uint32_t revision_id;
};

/* Matches DXGK_ENGINE_TYPE */
enum wddm_engine_type {
   WDDM_ENGINE_TYPE_OTHER = 0,
   WDDM_ENGINE_TYPE_3D = 1,
   WDDM_ENGINE_TYPE_VIDEO_DECODE = 2,
   WDDM_ENGINE_TYPE_VIDEO_ENCODE = 3,
   WDDM_ENGINE_TYPE_VIDEO_PROCESSING = 4,
   WDDM_ENGINE_TYPE_SCENE_ASSEMBLY = 5,
   WDDM_ENGINE_TYPE_COPY = 6,
   WDDM_ENGINE_TYPE_OVERLAY = 7,
   WDDM_ENGINE_TYPE_CRYPTO = 8,
};

struct wddm_node_info {
   uint32_t ordinal;
   enum wddm_engine_type engine_type;
   char name[128]; /* UTF-8 */
};

struct wddm_segment_sizes {
   uint64_t dedicated_video;
   uint64_t dedicated_system;
   uint64_t shared_system;
};

enum wddm_memory_segment_group {
   WDDM_MEMORY_SEGMENT_GROUP_LOCAL,
   WDDM_MEMORY_SEGMENT_GROUP_NON_LOCAL,
};

struct wddm_video_memory_info {
   uint64_t budget;
   uint64_t current_usage;
   uint64_t current_reservation;
   uint64_t available_for_reservation;
};

enum wddm_gpu_va_protection {
   WDDM_GPU_VA_PROTECTION_WRITE = 1u << 0,
   WDDM_GPU_VA_PROTECTION_EXECUTE = 1u << 1,
   WDDM_GPU_VA_PROTECTION_ZERO = 1u << 2,
   WDDM_GPU_VA_PROTECTION_NO_ACCESS = 1u << 3,
};

/* Where a GPU VA range may be placed */
struct wddm_gpu_va_constraint {
   /* Exact address, or 0 to let the kernel pick one in [min_address, max_address) */
   uint64_t address;
   uint64_t min_address;
   uint64_t max_address;
};

struct wddm_gpu_va_map {
   /* 0 maps the range without backing, with ZERO or NO_ACCESS protection */
   uint32_t allocation;
   struct wddm_gpu_va_constraint va;
   /* Byte offset into the allocation, page aligned */
   uint64_t offset;
   /* In bytes, rounded up to whole pages */
   uint64_t size;
   uint32_t protection;
   uint64_t driver_protection;
};

enum wddm_gpu_va_update_type {
   WDDM_GPU_VA_UPDATE_MAP,
   WDDM_GPU_VA_UPDATE_UNMAP,
   WDDM_GPU_VA_UPDATE_COPY,
   WDDM_GPU_VA_UPDATE_MAP_PROTECT,
};

struct wddm_gpu_va_update_op {
   enum wddm_gpu_va_update_type type;
   union {
      /* WDDM_GPU_VA_UPDATE_MAP */
      struct {
         uint64_t base_address;
         uint64_t size;
         uint32_t allocation;
         uint64_t allocation_offset;
         uint64_t allocation_size;
      } map;
      /* WDDM_GPU_VA_UPDATE_MAP_PROTECT */
      struct {
         uint64_t base_address;
         uint64_t size;
         uint32_t allocation;
         uint64_t allocation_offset;
         uint64_t allocation_size;
         uint32_t protection;
         uint64_t driver_protection;
      } map_protect;
      /* WDDM_GPU_VA_UPDATE_UNMAP */
      struct {
         uint64_t base_address;
         uint64_t size;
         uint32_t protection;
      } unmap;
      /* WDDM_GPU_VA_UPDATE_COPY */
      struct {
         uint64_t src_address;
         uint64_t dst_address;
         uint64_t size;
      } copy;
   };
};

struct wddm_bo {
   union {
      struct {
         uint32_t local;
         uint32_t global;
      } kmt;
      uintptr_t d3d;
   } resource;

   uint32_t allocation;
   uint32_t keyed_mutex;

   uint32_t legacy_fence;
   uint64_t fence_value;

   uint64_t gpu_va;
};

/* WDDM2 monitored fence */
struct wddm_sync {
   uint32_t handle;
   volatile uint64_t *value_map;
};

struct wddm_exec_context_virtual {
   union {
      uint32_t kmt;
      uintptr_t d3d;
   };
};

struct wddm_paging_queue {
   uint32_t handle;
   struct wddm_sync paging_fence;
};

struct wddm_hw_queue {
   union {
      uint32_t kmt;
      uintptr_t d3d;
   };
   struct wddm_sync progress_fence;
};

struct wddm_context_create_info {
   const struct wddm_node_info *node;
   bool hw_queue;
   bool sync_only;
   bool disable_gpu_timeout;

   void *priv;
   uint32_t priv_size;
};

struct wddm_hw_queue_create_info {
   bool disable_gpu_timeout;

   void *priv;
   uint32_t priv_size;
};

struct wddm_sync_create_info {
   uint64_t initial_value;
   bool shared;
   bool gpu_access;  /* also makes the fence value 64-bit */
};

struct wddm_bo_create_info {
   void *res_priv;
   uint32_t res_priv_size;
   void *alloc_priv;
   uint32_t alloc_priv_size;

   const void *host_ptr;
   uint32_t priority; /* D3DDDI_ALLOCATIONPRIORITY_*, 0 keeps the default */

   bool shared;
   bool nt_shared;
   bool non_secure;
   bool read_only;

   /* TODO: consumed by the D3DDDI backend once it is wired up */
   const void *d3d_ext;
};

struct wddm_bo_open_info {
   struct wddm_bo bo;

   void *runtime_priv;
   uint32_t runtime_priv_size;

   void *res_priv;
   uint32_t res_priv_size;

   void *alloc_priv;
   uint32_t alloc_priv_size;

   /* D3DDDI_OPENALLOCATIONINFO2 for NT handles, D3DDDI_OPENALLOCATIONINFO for KMT handles */
   void *open_alloc_info;
   uint32_t num_allocs;
};

/* An adapter can be opened and queried without creating a device on it. */
struct wddm_adapter *wddm_open_adapter_by_luid(const struct wddm_luid *luid);
struct wddm_adapter *wddm_open_adapter_by_pci_id(uint16_t vendor_id, uint16_t device_id);

void wddm_close_adapter(struct wddm_adapter *adapter);

uintptr_t wddm_adapter_get_handle(const struct wddm_adapter *adapter);
struct wddm_luid wddm_adapter_get_luid(const struct wddm_adapter *adapter);

/* The adapter must outlive the device. */
struct wddm_device *wddm_create_device(struct wddm_adapter *adapter);

/* Open an adapter and create a device on it. The device owns the adapter. */
struct wddm_device *wddm_open_device_by_luid(const struct wddm_luid *luid);
struct wddm_device *wddm_open_device_by_pci_id(uint16_t vendor_id, uint16_t device_id);

/* Destroys a device from any of the above */
void wddm_close_device(struct wddm_device *device);

const struct wddm_adapter *wddm_device_get_adapter(const struct wddm_device *device);
uintptr_t wddm_device_get_device_handle(const struct wddm_device *device);

/* Return value is NTSTATUS */

uint32_t wddm_query_adapter_info(const struct wddm_adapter *adapter,
                                 void *priv, uint32_t priv_size);

uint32_t wddm_query_adapter_address(const struct wddm_adapter *adapter,
                                    struct wddm_pci_address *addr);

uint32_t wddm_query_adapter_id(const struct wddm_adapter *adapter,
                               struct wddm_pci_ids *ids);

/* Call with nodes == NULL to get the node count */
uint32_t wddm_query_nodes(const struct wddm_adapter *adapter,
                          uint32_t *count, struct wddm_node_info *nodes);

uint32_t wddm_query_segment_sizes(const struct wddm_adapter *adapter,
                                  struct wddm_segment_sizes *sizes);

/* Adapter description from the registry, as UTF-8. If it doesn't fit in size
 * bytes, returns STATUS_BUFFER_TOO_SMALL and leaves name empty.
 */
uint32_t wddm_query_adapter_name(const struct wddm_adapter *adapter,
                                 char *name, size_t size);

uint32_t wddm_query_video_memory_info(const struct wddm_adapter *adapter,
                                      enum wddm_memory_segment_group group,
                                      struct wddm_video_memory_info *info);

uint32_t wddm_escape(struct wddm_device *device,
                     const struct wddm_exec_context_virtual *ctx,
                     void *priv, uint32_t priv_size);

uint32_t wddm_create_context_virtual(const struct wddm_device *device,
                                     const struct wddm_context_create_info *info,
                                     struct wddm_exec_context_virtual *ctx);

uint32_t wddm_destroy_context_virtual(const struct wddm_device *device,
                                      struct wddm_exec_context_virtual *ctx);

uint32_t wddm_create_hw_queue(const struct wddm_device *device,
                              const struct wddm_exec_context_virtual *ctx,
                              const struct wddm_hw_queue_create_info *info,
                              struct wddm_hw_queue *hw_queue);

uint32_t wddm_destroy_hw_queue(const struct wddm_device *device,
                               const struct wddm_exec_context_virtual *ctx,
                               struct wddm_hw_queue *hw_queue);

uint32_t wddm_create_paging_queue(const struct wddm_device *device,
                                  struct wddm_paging_queue *queue);

uint32_t wddm_destroy_paging_queue(const struct wddm_device *device,
                                   struct wddm_paging_queue *queue);

uint32_t wddm_create_sync(const struct wddm_device *device,
                          const struct wddm_sync_create_info *info,
                          struct wddm_sync *sync);

struct wddm_sync *wddm_lookup_sync(const struct wddm_device *device,
                                   uint32_t handle);

uint32_t wddm_open_sync_from_nt_handle(const struct wddm_device *device,
                                       uintptr_t nt_handle,
                                       bool shared, bool gpu_access,
                                       struct wddm_sync *sync);

#ifdef _WIN32
uint32_t wddm_open_sync_nt_handle_from_name(const struct wddm_device *device,
                                            const wchar_t *name, uint32_t access,
                                            uintptr_t *nt_handle);
#endif

uint32_t wddm_destroy_sync(const struct wddm_device *device,
                           struct wddm_sync *sync);

uint32_t wddm_signal_syncs_from_cpu(const struct wddm_device *device,
                                    uint32_t num_syncs,
                                    const uint32_t *sync_handles,
                                    const uint64_t *values,
                                    bool allow_fence_rewind);

uint32_t wddm_wait_syncs_from_cpu(const struct wddm_device *device,
                                  uint32_t num_syncs,
                                  const uint32_t *sync_handles,
                                  const uint64_t *values,
                                  bool wait_any, uintptr_t async_event);

/* Maximum num_syncs for a single GPU wait or signal, on a context or on a
 * hardware queue. The kernel rejects larger calls.
 */
#define WDDM_MAX_GPU_WAIT_SYNCS   32
#define WDDM_MAX_GPU_SIGNAL_SYNCS 32

uint32_t wddm_submit_signal_syncs_to_hw_queue(const struct wddm_device *device,
                                              const struct wddm_hw_queue *hw_queue,
                                              uint32_t num_syncs,
                                              const uint32_t *sync_handles,
                                              const uint64_t *values,
                                              bool allow_fence_rewind,
                                              bool signal_at_submission);

uint32_t wddm_submit_wait_syncs_to_hw_queue(const struct wddm_device *device,
                                            const struct wddm_hw_queue *hw_queue,
                                            uint32_t num_syncs,
                                            const uint32_t *sync_handles,
                                            const uint64_t *values);

uint32_t wddm_submit_broadcast_signal_syncs_to_hw_queue(
                                            const struct wddm_device *device,
                                            uint32_t num_hw_queues,
                                            const uint32_t *hw_queue_handles,
                                            uint32_t num_syncs,
                                            const uint32_t *sync_handles,
                                            const uint64_t *values);

uint32_t wddm_signal_syncs_from_gpu(const struct wddm_device *device,
                                    const struct wddm_exec_context_virtual *ctx,
                                    uint32_t num_syncs,
                                    const uint32_t *sync_handles,
                                    const uint64_t *values,
                                    bool allow_fence_rewind,
                                    bool signal_at_submission);

uint32_t wddm_wait_syncs_from_gpu(const struct wddm_device *device,
                                  const struct wddm_exec_context_virtual *ctx,
                                  uint32_t num_syncs,
                                  const uint32_t *sync_handles,
                                  const uint64_t *values);

#define WDDM_TIMEOUT_INFINITE UINT32_MAX

/* timeout_ms may be WDDM_TIMEOUT_INFINITE. */
uint32_t wddm_acquire_keyed_mutex(const struct wddm_device *device,
                                  struct wddm_bo *bo, uint64_t key,
                                  uint32_t timeout_ms);

uint32_t wddm_release_keyed_mutex(const struct wddm_device *device,
                                  struct wddm_bo *bo, uint64_t key);

uint32_t wddm_submit_command(const struct wddm_device *device,
                             const struct wddm_exec_context_virtual *ctx,
                             uint64_t cmd_buf, uint32_t cmd_length,
                             const void *priv, uint32_t priv_size);

uint32_t wddm_submit_command_to_hw_queue(const struct wddm_device *device,
                                         const struct wddm_hw_queue *hw_queue,
                                         uint64_t progress_fence_value,
                                         uint64_t cmd_buf, uint32_t cmd_length,
                                         const void *priv, uint32_t priv_size,
                                         uint32_t num_primaries,
                                         uint32_t *written_primaries);

uint32_t wddm_allocate_bo(const struct wddm_device *device,
                          const struct wddm_bo_create_info *info,
                          struct wddm_bo *bo);

uint32_t wddm_destroy_bo(const struct wddm_device *device, struct wddm_bo *bo,
                         bool assume_not_in_use, bool synchronous);

uint32_t wddm_map_gpu_va(const struct wddm_device *device,
                         const struct wddm_paging_queue *queue,
                         struct wddm_bo *bo, uint64_t size,
                         uint64_t *paging_fence_value);

uint32_t wddm_make_resident(const struct wddm_device *device,
                            const struct wddm_paging_queue *queue,
                            const struct wddm_bo *bo, uint64_t *paging_fence_value);

uint32_t wddm_evict(const struct wddm_device *device,
                    uint32_t num_allocations, const uint32_t *allocations);

uint32_t wddm_reserve_gpu_va(const struct wddm_device *device,
                             const struct wddm_paging_queue *queue,
                             const struct wddm_gpu_va_constraint *constraint,
                             uint64_t size, uint64_t *va);

uint32_t wddm_free_gpu_va(const struct wddm_device *device,
                          uint64_t base_address, uint64_t size);

uint32_t wddm_map_gpu_va_range(const struct wddm_device *device,
                               const struct wddm_paging_queue *queue,
                               const struct wddm_gpu_va_map *map,
                               uint64_t *va, uint64_t *paging_fence_value);

/* The ops are applied on ctx once fence_handle reaches fence_value */
uint32_t wddm_update_gpu_va(const struct wddm_device *device,
                            const struct wddm_exec_context_virtual *ctx,
                            uint32_t fence_handle, uint64_t fence_value,
                            uint32_t num_ops,
                            const struct wddm_gpu_va_update_op *ops);

/* Caller is supposed to free(*open_info) */

uint32_t wddm_bo_open(const struct wddm_device *device, uint32_t kmt_handle,
                      struct wddm_bo_open_info **open_info);

uint32_t wddm_bo_open_nt_handle(const struct wddm_device *device, uintptr_t nt_handle,
                                struct wddm_bo_open_info **open_info);

uint32_t wddm_lock(struct wddm_device *device,
                   const struct wddm_bo *bo, void **ptr);

uint32_t wddm_unlock(struct wddm_device *device,
                     const struct wddm_bo *bo);

struct wddm_share_info {
   uint32_t access;

   /* The following are ignored on WSL. */

   /* Full NT object path, or NULL for an unnamed object */
   const wchar_t *name;
   /* SECURITY_DESCRIPTOR, or NULL for the default one */
   void *security_descriptor;
   bool inherit_handle;
};

uint32_t wddm_share_objects(const struct wddm_device *device,
                            const struct wddm_share_info *info,
                            uint32_t num_handles,
                            const uint32_t *handles,
                            uintptr_t *nt_handle);

uint32_t wddm_get_device_state(const struct wddm_device *device);

/* Matches D3DKMT_DEVICEEXECUTION_STATE */
enum wddm_execution_state {
   WDDM_EXECUTION_STATE_ACTIVE = 1,
   WDDM_EXECUTION_STATE_RESET = 2,
   WDDM_EXECUTION_STATE_HUNG = 3,
   WDDM_EXECUTION_STATE_STOPPED = 4,
   WDDM_EXECUTION_STATE_ERROR_OUT_OF_MEMORY = 5,
   WDDM_EXECUTION_STATE_ERROR_DMA_FAULT = 6,
   WDDM_EXECUTION_STATE_ERROR_DMA_PAGE_FAULT = 7,
};

struct wddm_page_fault_state {
   /* 0 if no faulting address was reported */
   uint64_t address;
   uint32_t general_error_code;
   uint32_t device_specific_code;
   uint32_t flags;
   uint32_t pipeline_stage;
   uint32_t bind_table_entry;
   uint64_t api_sequence_number;
};

uint32_t wddm_get_execution_state(const struct wddm_device *device,
                                  enum wddm_execution_state *state);

uint32_t wddm_get_page_fault_state(const struct wddm_device *device,
                                   struct wddm_page_fault_state *fault);

#endif /* WDDM_H */
