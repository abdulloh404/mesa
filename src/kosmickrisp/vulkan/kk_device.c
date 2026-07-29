/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "kk_device.h"

#include "kk_acceleration_structure.h"
#include "kk_cmd_buffer.h"
#include "kk_entrypoints.h"
#include "kk_instance.h"
#include "kk_physical_device.h"
#include "kk_shader.h"

#include "kosmickrisp/bridge/mtl_bridge.h"
#include "kosmickrisp/bridge/mtl_device.h"
#include "kosmickrisp/bridge/ns_process_info.h"
#include "kosmickrisp/compiler/nir_to_msl.h"

#include "kk_dispatch_cmd.h"
#include "vk_cmd_enqueue_entrypoints.h"
#include "vk_common_entrypoints.h"

#include "vulkan/wsi/wsi_common.h"
#include "vk_pipeline_cache.h"

#include <time.h>

struct kk_mtl_compiler {
   mtl_compiler *handle;
   uint32_t refcount;
};

static struct hash_table compilers_ht;
static simple_mtx_t compilers_ht_lock;
static once_flag compilers_ht_once = ONCE_FLAG_INIT;

static void
kk_init_compiler_table()
{
   _mesa_pointer_hash_table_init(&compilers_ht, NULL);
   simple_mtx_init(&compilers_ht_lock, mtx_plain);
}

static mtl_compiler *
kk_acquire_compiler(struct kk_device *dev)
{
   /* KK_WORKAROUND_11 */
   if (dev->disabled_workarounds & BITFIELD64_BIT(11)) {
      return mtl_new_compiler(dev->mtl_handle);
   }

   call_once(&compilers_ht_once, kk_init_compiler_table);
   simple_mtx_lock(&compilers_ht_lock);

   struct hash_entry *ent =
      _mesa_hash_table_search(&compilers_ht, dev->mtl_handle);

   struct kk_mtl_compiler *compiler;
   if (ent == NULL) {
      compiler = ralloc(NULL, struct kk_mtl_compiler);
      if (compiler == NULL) {
         simple_mtx_unlock(&compilers_ht_lock);
         return NULL;
      }

      compiler->handle = mtl_new_compiler(dev->mtl_handle);
      if (compiler->handle == NULL) {
         ralloc_free(compiler);
         simple_mtx_unlock(&compilers_ht_lock);
         return NULL;
      }

      compiler->refcount = 1;
      _mesa_hash_table_insert(&compilers_ht, dev->mtl_handle, compiler);
   } else {
      compiler = ent->data;
      compiler->refcount++;
   }

   simple_mtx_unlock(&compilers_ht_lock);
   return compiler->handle;
}

static void
kk_release_compiler(struct kk_device *dev)
{
   /* KK_WORKAROUND_11 */
   if (dev->disabled_workarounds & BITFIELD64_BIT(11)) {
      mtl_release(dev->mtl_compiler_handle);
      return;
   }

   simple_mtx_lock(&compilers_ht_lock);

   struct hash_entry *ent =
      _mesa_hash_table_search(&compilers_ht, dev->mtl_handle);
   if (ent != NULL) {
      struct kk_mtl_compiler *compiler = ent->data;
      --compiler->refcount;

      if (compiler->refcount == 0) {
         _mesa_hash_table_remove(&compilers_ht, ent);
         mtl_release(compiler->handle);
         ralloc_free(compiler);
      }
   }

   simple_mtx_unlock(&compilers_ht_lock);
}

DERIVE_HASH_TABLE(mtl_sampler_packed);

static VkResult
kk_init_sampler_heap(struct kk_device *dev, struct kk_sampler_heap *h)
{
   h->ht = mtl_sampler_packed_table_create(NULL);
   if (!h->ht)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   /* We optimistically size the table to fit the maximum number of samplers we
    * advertise. If this exceeds the hardware sampler limit, it is handled by
    * additional checks in `kk_sampler_heap_add_locked` */
   VkResult result = kk_query_table_init(dev, &h->table, MSL_MAX_SAMPLERS);

   if (result != VK_SUCCESS) {
      ralloc_free(h->ht);
      return result;
   }

   simple_mtx_init(&h->lock, mtx_plain);
   return VK_SUCCESS;
}

static void
kk_destroy_sampler_heap(struct kk_device *dev, struct kk_sampler_heap *h)
{
   struct hash_entry *entry = _mesa_hash_table_next_entry(h->ht, NULL);
   while (entry) {
      struct kk_rc_sampler *sampler = (struct kk_rc_sampler *)entry->data;
      mtl_release(sampler->handle);
      entry = _mesa_hash_table_next_entry(h->ht, entry);
   }
   kk_query_table_finish(dev, &h->table);
   ralloc_free(h->ht);
   simple_mtx_destroy(&h->lock);
}

static VkResult
kk_sampler_heap_add_locked(struct kk_device *dev, struct kk_sampler_heap *h,
                           struct mtl_sampler_packed desc,
                           struct kk_rc_sampler **out)
{
   struct kk_physical_device *pdev = kk_device_physical(dev);

   struct hash_entry *ent = _mesa_hash_table_search(h->ht, &desc);
   if (ent != NULL) {
      *out = ent->data;

      assert((*out)->refcount != 0);
      (*out)->refcount++;

      return VK_SUCCESS;
   }

   /* Constrain to device max sampler count */
   if (h->ht->entries >= pdev->info.max_sampler_count)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   struct kk_rc_sampler *rc = ralloc(h->ht, struct kk_rc_sampler);
   if (!rc)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   mtl_sampler *handle = kk_sampler_create(dev, &desc);
   uint64_t gpu_id = mtl_sampler_get_gpu_resource_id(handle);

   uint32_t index;
   VkResult result = kk_query_table_add(dev, &h->table, gpu_id, &index);
   if (result != VK_SUCCESS) {
      mtl_release(handle);
      ralloc_free(rc);
      return result;
   }

   *rc = (struct kk_rc_sampler){
      .key = desc,
      .handle = handle,
      .refcount = 1,
      .index = index,
   };

   _mesa_hash_table_insert(h->ht, &rc->key, rc);
   *out = rc;

   return VK_SUCCESS;
}

VkResult
kk_sampler_heap_add(struct kk_device *dev, struct mtl_sampler_packed desc,
                    struct kk_rc_sampler **out)
{
   struct kk_sampler_heap *h = &dev->samplers;

   simple_mtx_lock(&h->lock);
   VkResult result = kk_sampler_heap_add_locked(dev, h, desc, out);
   simple_mtx_unlock(&h->lock);

   return result;
}

static void
kk_sampler_heap_remove_locked(struct kk_device *dev, struct kk_sampler_heap *h,
                              struct kk_rc_sampler *rc)
{
   assert(rc->refcount != 0);
   rc->refcount--;

   if (rc->refcount == 0) {
      mtl_release(rc->handle);
      kk_query_table_remove(dev, &h->table, rc->index);
      _mesa_hash_table_remove_key(h->ht, &rc->key);
      ralloc_free(rc);
   }
}

void
kk_sampler_heap_remove(struct kk_device *dev, struct kk_rc_sampler *rc)
{
   struct kk_sampler_heap *h = &dev->samplers;

   simple_mtx_lock(&h->lock);
   kk_sampler_heap_remove_locked(dev, h, rc);
   simple_mtx_unlock(&h->lock);
}

static void
kk_parse_device_environment_options(struct kk_device *dev)
{
   dev->gpu_capture_enabled =
      debug_get_bool_option("MESA_KK_GPU_CAPTURE", false);
   if (dev->gpu_capture_enabled) {
      const char *capture_directory =
         debug_get_option("MESA_KK_GPU_CAPTURE_DIRECTORY", NULL);
      mtl_start_gpu_capture(dev->mtl_handle, capture_directory);
   }

   const char *list = debug_get_option("MESA_KK_DISABLE_WORKAROUNDS", "");
   const char *all_workarounds = "all";
   const size_t all_len = strlen(all_workarounds);
   for (unsigned n; n = strcspn(list, ","), *list; list += MAX2(1, n)) {
      if (n == all_len && !strncmp(list, all_workarounds, n)) {
         dev->disabled_workarounds = UINT64_MAX;
         break;
      }

      int index = atoi(list);
      dev->disabled_workarounds |= BITFIELD64_BIT(index);
   }

   /* Workarounds resolved on macOS 27 */
   if (ns_is_os_version_at_least(27, 0, 0)) {
      dev->disabled_workarounds |= BITFIELD64_MASK(7);
      dev->disabled_workarounds |= BITFIELD64_BIT(12);
   }
}

static VkResult
kk_get_timestamp(struct vk_device *device, uint64_t *timestamp)
{
   struct kk_device *dev = container_of(device, struct kk_device, vk);

   uint64_t gpu_ns = mtl_device_get_gpu_timestamp(dev->mtl_handle);
   uint64_t frequency = mtl_device_timestamp_frequency(dev->mtl_handle);

   *timestamp =
      (uint64_t)(((unsigned __int128)gpu_ns * frequency) / 1000000000ull);
   return VK_SUCCESS;
}

VKAPI_ATTR VkResult VKAPI_CALL
kk_CreateDevice(VkPhysicalDevice physicalDevice,
                const VkDeviceCreateInfo *pCreateInfo,
                const VkAllocationCallbacks *pAllocator, VkDevice *pDevice)
{
   VK_FROM_HANDLE(kk_physical_device, pdev, physicalDevice);
   VkResult result = VK_ERROR_OUT_OF_HOST_MEMORY;
   struct kk_device *dev;

   dev = vk_zalloc2(&pdev->vk.instance->alloc, pAllocator, sizeof(*dev), 8,
                    VK_SYSTEM_ALLOCATION_SCOPE_DEVICE);
   if (!dev)
      return vk_error(pdev, VK_ERROR_OUT_OF_HOST_MEMORY);

   /* Fill the dispatch table we will expose to the users */
   dev->exposed_dispatch_table = kk_device_cmd_trampolines;
   vk_device_dispatch_table_from_entrypoints(&dev->exposed_dispatch_table,
                                             &kk_device_entrypoints, false);
   vk_device_dispatch_table_from_entrypoints(&dev->exposed_dispatch_table,
                                             &wsi_device_entrypoints, false);
   vk_device_dispatch_table_from_entrypoints(
      &dev->exposed_dispatch_table, &vk_common_device_entrypoints, false);

   struct vk_device_dispatch_table dispatch_table;
   vk_device_dispatch_table_from_entrypoints(&dispatch_table,
                                             &kk_device_entrypoints, true);
   vk_device_dispatch_table_from_entrypoints(
      &dispatch_table, &vk_common_device_entrypoints, false);
   vk_device_dispatch_table_from_entrypoints(&dispatch_table,
                                             &wsi_device_entrypoints, false);

   result = vk_device_init(&dev->vk, &pdev->vk, &dispatch_table, pCreateInfo,
                           pAllocator);
   if (result != VK_SUCCESS)
      goto fail_alloc;

   dev->vk.shader_ops = &kk_device_shader_ops;
   dev->mtl_handle = pdev->mtl_dev_handle;
   dev->vk.command_buffer_ops = &kk_cmd_buffer_ops;
   dev->vk.command_dispatch_table = &dev->vk.dispatch_table;
   dev->vk.get_timestamp = kk_get_timestamp;

   kk_parse_device_environment_options(dev);

   /* Create a new Metal pipeline compiler for the device */
   dev->mtl_compiler_handle = kk_acquire_compiler(dev);
   if (dev->mtl_compiler_handle == NULL)
      goto fail_init;

   /* We need to initialize the device residency set before any bo is created. */
   simple_mtx_init(&dev->residency_set.mutex, mtx_plain);
   dev->residency_set.handle = mtl_new_residency_set(dev->mtl_handle);
   if (dev->residency_set.handle == NULL)
      goto fail_compiler;

   simple_mtx_init(&dev->deferred_retired_buffers_lock, mtx_plain);
   dev->deferred_retired_buffers = UTIL_DYNARRAY_INIT;

   /* The buffer address map has to exist before anything can bind buffer
    * memory, and the acceleration structure bookkeeping before anything can
    * create one, so set them up alongside the residency set rather than after
    * the helpers below have run. */
   simple_mtx_init(&dev->buffer_addr_lock, mtx_plain);
   rb_tree_init(&dev->buffer_addr_tree);
   simple_mtx_init(&dev->blas_registry_lock, mtx_plain);
   dev->blas_registry = UTIL_DYNARRAY_INIT;

   simple_mtx_init(&dev->as_serialization_lock, mtx_plain);
   dev->as_serialization_map = _mesa_hash_table_u64_create(NULL);
   if (!dev->as_serialization_map) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail_ray_tracing;
   }

   if (pCreateInfo->queueCreateInfoCount > 0) {
      result =
         kk_queue_init(dev, &dev->queue, &pCreateInfo->pQueueCreateInfos[0], 0);
      if (result != VK_SUCCESS)
         goto fail_as_map;
      dev->has_queue = true;
   }

   result = kk_device_init_meta(dev);
   if (result != VK_SUCCESS)
      goto fail_mem_cache;

   result = kk_query_table_init(dev, &dev->occlusion_queries,
                                KK_MAX_OCCLUSION_QUERIES);
   if (result != VK_SUCCESS)
      goto fail_meta;

   result = kk_init_sampler_heap(dev, &dev->samplers);
   if (result != VK_SUCCESS)
      goto fail_query_table;

   result = kk_device_init_lib(dev);
   if (result != VK_SUCCESS)
      goto fail_sampler_heap;

   *pDevice = kk_device_to_handle(dev);

   return VK_SUCCESS;

fail_sampler_heap:
   kk_destroy_sampler_heap(dev, &dev->samplers);
fail_query_table:
   kk_query_table_finish(dev, &dev->occlusion_queries);
fail_meta:
   kk_device_finish_meta(dev);
fail_mem_cache:
   if (dev->has_queue) {
      kk_queue_finish(dev, &dev->queue);
      dev->has_queue = false;
   }
fail_as_map:
   _mesa_hash_table_u64_destroy(dev->as_serialization_map);
   dev->as_serialization_map = NULL;
fail_ray_tracing:
   simple_mtx_destroy(&dev->as_serialization_lock);
   util_dynarray_fini(&dev->blas_registry);
   simple_mtx_destroy(&dev->blas_registry_lock);
   simple_mtx_destroy(&dev->buffer_addr_lock);
   kk_device_release_retired_buffers(dev, &dev->deferred_retired_buffers);
   util_dynarray_fini(&dev->deferred_retired_buffers);
   simple_mtx_destroy(&dev->deferred_retired_buffers_lock);
   mtl_release(dev->residency_set.handle);
   simple_mtx_destroy(&dev->residency_set.mutex);
fail_compiler:
   kk_release_compiler(dev);
fail_init:
   vk_device_finish(&dev->vk);
fail_alloc:
   vk_free(&dev->vk.alloc, dev);
   return result;
}

VKAPI_ATTR void VKAPI_CALL
kk_DestroyDevice(VkDevice _device, const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(kk_device, dev, _device);

   if (!dev)
      return;

   /* End capture before we start releasing resources. Otherwise, Metal capture
    * may run into issues. */
   if (dev->gpu_capture_enabled) {
      mtl_stop_gpu_capture();
   }

   /* Meta first since it may destroy Vulkan objects */
   kk_device_finish_meta(dev);
   kk_device_finish_lib(dev);
   kk_query_table_finish(dev, &dev->occlusion_queries);
   kk_destroy_sampler_heap(dev, &dev->samplers);

   /* Geometry heap */
   if (dev->heap)
      kk_destroy_bo(dev, dev->heap);

   if (dev->has_queue) {
      kk_queue_finish(dev, &dev->queue);
      dev->has_queue = false;
   }

   kk_device_release_retired_buffers(dev, &dev->deferred_retired_buffers);
   util_dynarray_fini(&dev->deferred_retired_buffers);
   simple_mtx_destroy(&dev->deferred_retired_buffers_lock);

   util_dynarray_fini(&dev->blas_registry);
   simple_mtx_destroy(&dev->blas_registry_lock);

   /* Cleanup AS serialization mapping */
   _mesa_hash_table_u64_destroy(dev->as_serialization_map);
   simple_mtx_destroy(&dev->as_serialization_lock);

   simple_mtx_destroy(&dev->buffer_addr_lock);

   /* Release the residency set last once all BOs are released. */
   mtl_release(dev->residency_set.handle);
   simple_mtx_destroy(&dev->residency_set.mutex);

   kk_release_compiler(dev);

   vk_device_finish(&dev->vk);

   vk_free(&dev->vk.alloc, dev);
}

/* We need to implement this ourselves so we give the fake ones for vk_common_*
 * to work when executing actual commands */
static PFN_vkVoidFunction
kk_device_get_proc_addr(const struct kk_device *device, const char *name)
{
   if (device == NULL || name == NULL)
      return NULL;

   struct vk_instance *instance = device->vk.physical->instance;
   return vk_device_dispatch_table_get_if_supported(
      &device->exposed_dispatch_table, name, instance->app_info.api_version,
      &instance->enabled_extensions, &device->vk.enabled_extensions);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL
kk_GetDeviceProcAddr(VkDevice _device, const char *pName)
{
   VK_FROM_HANDLE(kk_device, device, _device);
   return kk_device_get_proc_addr(device, pName);
}

void
kk_device_add_allocation_to_residency_set(struct kk_device *dev,
                                          mtl_allocation *allocation)
{
   simple_mtx_lock(&dev->residency_set.mutex);
   mtl_residency_set_add_allocation(dev->residency_set.handle, allocation);
   simple_mtx_unlock(&dev->residency_set.mutex);
}

void
kk_device_remove_allocation_from_residency_set(struct kk_device *dev,
                                               mtl_allocation *allocation)
{
   simple_mtx_lock(&dev->residency_set.mutex);
   mtl_residency_set_remove_allocation(dev->residency_set.handle, allocation);
   simple_mtx_unlock(&dev->residency_set.mutex);
}

void
kk_device_make_resources_resident(struct kk_device *dev)
{
   simple_mtx_lock(&dev->residency_set.mutex);
   mtl_residency_set_commit(dev->residency_set.handle);
   mtl_residency_set_request_residency(dev->residency_set.handle);
   simple_mtx_unlock(&dev->residency_set.mutex);
}

void
kk_device_defer_retired_buffers(struct kk_device *dev,
                                struct util_dynarray *buffers)
{
   simple_mtx_lock(&dev->deferred_retired_buffers_lock);
   util_dynarray_foreach(buffers, mtl_buffer *, buffer) {
      util_dynarray_append(&dev->deferred_retired_buffers, *buffer);
   }
   util_dynarray_clear(buffers);
   simple_mtx_unlock(&dev->deferred_retired_buffers_lock);
}

void
kk_device_take_deferred_retired_buffers(struct kk_device *dev,
                                        struct util_dynarray *buffers)
{
   simple_mtx_lock(&dev->deferred_retired_buffers_lock);
   *buffers = dev->deferred_retired_buffers;
   dev->deferred_retired_buffers = UTIL_DYNARRAY_INIT;
   simple_mtx_unlock(&dev->deferred_retired_buffers_lock);
}

void
kk_device_release_retired_buffers(struct kk_device *dev,
                                  struct util_dynarray *buffers)
{
   util_dynarray_foreach(buffers, mtl_buffer *, buffer) {
      kk_device_remove_allocation_from_residency_set(dev, *buffer);
      mtl_release(*buffer);
   }
   util_dynarray_clear(buffers);
}

void
kk_blas_registry_add(struct kk_device *dev,
                     struct kk_acceleration_structure *blas)
{
   simple_mtx_lock(&dev->blas_registry_lock);
   util_dynarray_append_typed(&dev->blas_registry,
                              struct kk_acceleration_structure *, blas);
   simple_mtx_unlock(&dev->blas_registry_lock);
}

void
kk_blas_registry_remove(struct kk_device *dev,
                        struct kk_acceleration_structure *blas)
{
   simple_mtx_lock(&dev->blas_registry_lock);
   util_dynarray_delete_unordered(&dev->blas_registry,
                                  struct kk_acceleration_structure *, blas);
   simple_mtx_unlock(&dev->blas_registry_lock);
}

uint32_t
kk_blas_registry_count(struct kk_device *dev)
{
   simple_mtx_lock(&dev->blas_registry_lock);
   uint32_t count = util_dynarray_num_elements(
      &dev->blas_registry, struct kk_acceleration_structure *);
   simple_mtx_unlock(&dev->blas_registry_lock);
   return count;
}

void
kk_as_serialization_purge_range(struct kk_device *dev, uint64_t start,
                                uint64_t end)
{
   simple_mtx_lock(&dev->as_serialization_lock);
   hash_table_u64_foreach(dev->as_serialization_map, entry) {
      if (entry.key >= start && entry.key <= end)
         _mesa_hash_table_u64_remove(dev->as_serialization_map, entry.key);
   }
   simple_mtx_unlock(&dev->as_serialization_lock);
}

static int
kk_blas_lookup_entry_compare(const void *a, const void *b)
{
   uint64_t lhs = ((const struct kk_blas_lookup_entry *)a)->address;
   uint64_t rhs = ((const struct kk_blas_lookup_entry *)b)->address;

   return (lhs > rhs) - (lhs < rhs);
}

bool
kk_blas_registry_snapshot(struct kk_device *dev,
                          struct kk_blas_lookup_entry *entries,
                          uint32_t entry_capacity, uint32_t *out_count)
{
   simple_mtx_lock(&dev->blas_registry_lock);
   uint32_t count = util_dynarray_num_elements(
      &dev->blas_registry, struct kk_acceleration_structure *);
   *out_count = count;

   if (count > entry_capacity) {
      simple_mtx_unlock(&dev->blas_registry_lock);
      return false;
   }

   uint32_t index = 0;
   util_dynarray_foreach(&dev->blas_registry,
                         struct kk_acceleration_structure *, ptr_ptr) {
      entries[index++] = (struct kk_blas_lookup_entry){
         .address = (*ptr_ptr)->header_address,
         .resource_id = (*ptr_ptr)->gpu_resource_id,
      };
   }
   simple_mtx_unlock(&dev->blas_registry_lock);

   /* The instance-conversion shader binary searches this table, so it has to
    * be ordered by address. Header addresses are unique per structure. */
   qsort(entries, count, sizeof(*entries), kk_blas_lookup_entry_compare);
   return true;
}
