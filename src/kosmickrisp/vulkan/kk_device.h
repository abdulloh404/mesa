/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_DEVICE_H
#define KK_DEVICE_H 1

#include "kk_private.h"

#include "kk_query_table.h"
#include "kk_queue.h"

#include "kosmickrisp/bridge/mtl_types.h"

#include "kosmickrisp/clc/kk_precompiled_shader.h"
#include "libkk_shaders.h"

#include "util/rb_tree.h"
#include "util/u_dynarray.h"

#include "vk_device.h"
#include "vk_meta.h"
#include "vk_queue.h"

struct kk_bo;
struct kk_acceleration_structure;
struct kk_physical_device;
struct vk_pipeline_cache;

enum kk_device_lib_pipeline {
   KK_LIB_FILL_ACC_STR_INSTANCE_DESCRIPTORS = 0,
   KK_LIB_EXPAND_AABBS,
   KK_LIB_FLATTEN_INSTANCE_ARRAY_OF_POINTERS,
   KK_LIB_CONVERT_TRACE_RAYS_INDIRECT,
   KK_LIB_CONVERT_TRACE_RAYS_INDIRECT2,
   KK_LIB_COUNT,
};

enum kk_shader_source_type {
   KK_SHADER_SRC_NIR,
   KK_SHADER_SRC_MSL,
};

struct kk_residency_set {
   simple_mtx_t mutex;
   mtl_residency_set *handle;
};

struct mtl_sampler_packed {
   enum mtl_sampler_address_mode mode_u;
   enum mtl_sampler_address_mode mode_v;
   enum mtl_sampler_address_mode mode_w;
   enum mtl_sampler_border_color border_color;

   enum mtl_sampler_min_mag_filter min_filter;
   enum mtl_sampler_min_mag_filter mag_filter;
   enum mtl_sampler_mip_filter mip_filter;

   enum mtl_compare_function compare_func;
   float min_lod;
   float max_lod;
   uint32_t max_anisotropy;
   bool normalized_coordinates;
};

struct kk_rc_sampler {
   struct mtl_sampler_packed key;

   mtl_sampler *handle;

   /* Reference count for this hardware sampler, protected by the heap mutex */
   uint16_t refcount;

   /* Index of this hardware sampler in the hardware sampler heap */
   uint16_t index;
};

struct kk_sampler_heap {
   simple_mtx_t lock;

   struct kk_query_table table;

   /* Map of mtl_sampler_packed to kk_rc_sampler */
   struct hash_table *ht;
};

struct kk_precompiled_cache {
   struct kk_precompiled_shader shaders[LIBKK_NUM_PROGRAMS];
};

struct kk_blas_lookup_entry {
   VkDeviceAddress address;
   uint64_t resource_id;
};

struct kk_device {
   struct vk_device vk;

   mtl_device *mtl_handle;
   mtl_compiler *mtl_compiler_handle;

   /* Dispatch table exposed to the user. Required since we need to record all
    * commands due to Metal limitations */
   struct vk_device_dispatch_table exposed_dispatch_table;

   struct kk_sampler_heap samplers;
   struct kk_query_table occlusion_queries;

   /* Track all heaps the user allocated so we can set them all as resident when
    * recording as required by Metal. */
   struct kk_residency_set residency_set;

   struct kk_precompiled_cache precompiled_cache;
   mtl_compute_pipeline_state *lib_pipelines[KK_LIB_COUNT];

   bool has_queue;
   struct kk_queue queue;

   struct vk_meta_device meta;

   /* Geomtry heap */
   struct kk_bo *heap;
   util_once_flag heap_init_once;

   uint64_t disabled_workarounds;
   bool gpu_capture_enabled;

   struct rb_tree buffer_addr_tree; /* Tree<kk_buffer*> */
   simple_mtx_t buffer_addr_lock;

   /* Bottom-level structures only: nothing else can be named by an instance
    * descriptor, so top-level ones are never registered. */
   struct util_dynarray
      blas_registry; /* dynaarray<kk_acceleration_structure*> */
   simple_mtx_t blas_registry_lock;

   /* Maps device addresses to the acceleration structure they resolve to for
    * deserialize. An acceleration structure is keyed both on its own header
    * address and on the address of every blob it has been serialized into. */
   struct hash_table_u64 *as_serialization_map; /* hash_table_u64<uint64_t ->
                                                   kk_acceleration_structure*> */
   simple_mtx_t as_serialization_lock;

   /* Metadata retired by command buffers that were reset without submission.
    * The next real queue submission adopts these buffers and releases them
    * from its Metal completion callback. */
   struct util_dynarray deferred_retired_buffers; /* mtl_buffer * */
   simple_mtx_t deferred_retired_buffers_lock;
};

VK_DEFINE_HANDLE_CASTS(kk_device, vk.base, VkDevice, VK_OBJECT_TYPE_DEVICE)

static inline mtl_compute_pipeline_state *
kk_device_lib_pipeline(const struct kk_device *dev,
                       enum kk_device_lib_pipeline pipeline)
{
   assert(pipeline < KK_LIB_COUNT);
   return dev->lib_pipelines[pipeline];
}

static inline struct kk_physical_device *
kk_device_physical(const struct kk_device *dev)
{
   return (struct kk_physical_device *)dev->vk.physical;
}

VkResult kk_device_init_meta(struct kk_device *dev);
void kk_device_finish_meta(struct kk_device *dev);
VkResult kk_device_init_lib(struct kk_device *dev);
void kk_device_finish_lib(struct kk_device *dev);
void kk_device_add_allocation_to_residency_set(struct kk_device *dev,
                                               mtl_allocation *allocation);
void kk_device_remove_allocation_from_residency_set(struct kk_device *dev,
                                                    mtl_allocation *allocation);
void kk_device_make_resources_resident(struct kk_device *dev);
void kk_device_defer_retired_buffers(struct kk_device *dev,
                                     struct util_dynarray *buffers);
void kk_device_take_deferred_retired_buffers(struct kk_device *dev,
                                             struct util_dynarray *buffers);
void kk_device_release_retired_buffers(struct kk_device *dev,
                                       struct util_dynarray *buffers);

/* Required to create a sampler */
mtl_sampler *kk_sampler_create(struct kk_device *dev,
                               const struct mtl_sampler_packed *packed);
VkResult kk_sampler_heap_add(struct kk_device *dev,
                             struct mtl_sampler_packed desc,
                             struct kk_rc_sampler **out);
void kk_sampler_heap_remove(struct kk_device *dev, struct kk_rc_sampler *rc);

/* Registry of the bottom-level structures an instance descriptor can name.
 * Top-level structures must not be added: they are never referenced this way
 * and would only make the table the instance-conversion shader searches
 * larger. */
void kk_blas_registry_add(struct kk_device *dev,
                          struct kk_acceleration_structure *blas);
void kk_blas_registry_remove(struct kk_device *dev,
                             struct kk_acceleration_structure *blas);
uint32_t kk_blas_registry_count(struct kk_device *dev);
/* Copies the whole registry into entries when it fits in entry_capacity and
 * returns true; otherwise nothing is written and false is returned.  Either
 * way *out_count reports the registry size observed under the lock, so a
 * caller that came up short can resize and retry.  Sizing and copying happen
 * in the same critical section, so the table is never silently truncated by a
 * concurrent create or destroy.  Entries are written sorted by address, which
 * is the order the instance-conversion shader binary searches. */
bool kk_blas_registry_snapshot(struct kk_device *dev,
                               struct kk_blas_lookup_entry *entries,
                               uint32_t entry_capacity, uint32_t *out_count);

/* Drops every serialized-blob entry keyed on a device address in
 * [start, end].  Called when the buffer owning that range goes away, so the
 * map neither grows without bound nor resolves a recycled address to the
 * acceleration structure some earlier allocation was serialized from. */
void kk_as_serialization_purge_range(struct kk_device *dev, uint64_t start,
                                     uint64_t end);

#endif // KK_DEVICE_H
