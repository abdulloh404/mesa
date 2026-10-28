/*
 * Copyright © 2026 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "tu_pipeline_binary.h"
#include "tu_device.h"
#include "tu_pipeline.h"
#include "tu_shader.h"
#include "util/blob.h"
#include "util/mesa-blake3.h"
#include "util/u_debug.h"
#include "vk_alloc.h"
#include "vk_log.h"
#include "vk_object.h"
#include "vk_pipeline.h"

static void
tu_get_global_pipeline_key(struct tu_device *device,
                           VkPipelineBinaryKeyKHR *pPipelineKey)
{
   struct tu_physical_device *pdev = device->physical_device;
   enum ir3_shader_debug ir3_debug_key = ir3_shader_debug_hash_key();
   struct mesa_blake3 ctx;

   _mesa_blake3_init(&ctx);
   _mesa_blake3_update(&ctx, pdev->cache_uuid, sizeof(pdev->cache_uuid));
   _mesa_blake3_update(&ctx, &ir3_debug_key, sizeof(ir3_debug_key));
   _mesa_blake3_final(&ctx, pPipelineKey->key);
   pPipelineKey->keySize = BLAKE3_KEY_LEN;
}

/*
 * vkGetPipelineKeyKHR: Computes the unique cache key for a pipeline create info.
 * This key is used by applications to check whether a pipeline binary already
 * exists in their disk/memory cache before attempting pipeline creation.
 */
VKAPI_ATTR VkResult VKAPI_CALL
tu_GetPipelineKeyKHR(VkDevice _device,
                     const VkPipelineCreateInfoKHR *pPipelineCreateInfo,
                     VkPipelineBinaryKeyKHR *pPipelineKey)
{
   VK_FROM_HANDLE(tu_device, device, _device);

   memset(pPipelineKey->key, 0, sizeof(pPipelineKey->key));

   /* If no create info struct is chained, return the global device/compiler key */
   if (!pPipelineCreateInfo || !pPipelineCreateInfo->pNext) {
      tu_get_global_pipeline_key(device, pPipelineKey);
      return VK_SUCCESS;
   }

   const VkGraphicsPipelineCreateInfo *gfx_info =
      vk_find_struct_const(pPipelineCreateInfo->pNext, GRAPHICS_PIPELINE_CREATE_INFO);
   const VkComputePipelineCreateInfo *comp_info =
      vk_find_struct_const(pPipelineCreateInfo->pNext, COMPUTE_PIPELINE_CREATE_INFO);

   VkResult result = VK_SUCCESS;

   /* Generate deterministic BLAKE3 key based on pipeline type */
   if (gfx_info) {
      result = tu_generate_graphics_pipeline_key(device, gfx_info,
                                                 pPipelineKey->key, NULL);
   } else if (comp_info) {
      result = tu_generate_compute_pipeline_key(device, comp_info, pPipelineKey->key);
   } else {
      tu_get_global_pipeline_key(device, pPipelineKey);
      return VK_SUCCESS;
   }

   if (result == VK_SUCCESS)
      pPipelineKey->keySize = BLAKE3_KEY_LEN;

   return result;
}

/*
 * Allocates and initializes a tu_pipeline_binary object. Copies the key and
 * stores ownership of the binary payload data buffer.
 */
static VkResult
tu_create_pipeline_binary(struct tu_device *device,
                          const VkAllocationCallbacks *pAllocator,
                          const void *key, size_t key_size,
                          const void *data, size_t data_size,
                          bool is_nir,
                          struct tu_pipeline_binary **pipeline_binary_out)
{
   struct tu_pipeline_binary *pipeline_binary = (struct tu_pipeline_binary *)
      vk_object_zalloc(&device->vk, pAllocator, sizeof(*pipeline_binary),
                       VK_OBJECT_TYPE_PIPELINE_BINARY_KHR);
   if (pipeline_binary == NULL)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   pipeline_binary->data = (void *)data;
   pipeline_binary->size = data_size;
   pipeline_binary->key_size = MIN2(key_size, sizeof(pipeline_binary->key));
   memcpy(pipeline_binary->key, key, pipeline_binary->key_size);
   pipeline_binary->is_nir = is_nir;

   *pipeline_binary_out = pipeline_binary;
   return VK_SUCCESS;
}

/*
 * Creates a tu_pipeline_binary from application-provided raw data blobs
 * (VkPipelineBinaryKeysAndDataKHR). Inspects the embedded 8-byte header
 * (TUSB vs TUNB) to identify whether this is compiled shader code or NIR.
 */
static VkResult
tu_create_pipeline_binary_from_data(struct tu_device *device,
                                    const VkAllocationCallbacks *pAllocator,
                                    const VkPipelineBinaryDataKHR *pData,
                                    const VkPipelineBinaryKeyKHR *pKey,
                                    struct util_dynarray *pipeline_binaries,
                                    uint32_t *num_binaries)
{
   if (!pipeline_binaries) {
      (*num_binaries)++;
      return VK_SUCCESS;
   }

   if (!pData || !pData->pData ||
       pData->dataSize < sizeof(struct tu_pipeline_binary_header))
      return VK_ERROR_INITIALIZATION_FAILED;

   /* Inspect header to determine binary type */
   struct tu_pipeline_binary_header hdr;
   memcpy(&hdr, pData->pData, sizeof(hdr));
   if (hdr.magic != TU_PIPELINE_BINARY_MAGIC_SHADER &&
       hdr.magic != TU_PIPELINE_BINARY_MAGIC_NIR)
      return VK_ERROR_INITIALIZATION_FAILED;

   bool is_nir = (hdr.magic == TU_PIPELINE_BINARY_MAGIC_NIR);

   void *data = vk_alloc2(&device->vk.alloc, pAllocator, pData->dataSize,
                          VK_PIPELINE_CACHE_BLOB_ALIGN,
                          VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!data)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   memcpy(data, pData->pData, pData->dataSize);

   struct tu_pipeline_binary *pipeline_binary = NULL;
   VkResult result =
      tu_create_pipeline_binary(device, pAllocator, pKey->key, pKey->keySize,
                                data, pData->dataSize, is_nir,
                                &pipeline_binary);
   if (result != VK_SUCCESS) {
      vk_free2(&device->vk.alloc, pAllocator, data);
      return result;
   }

   util_dynarray_append(pipeline_binaries, pipeline_binary);
   return result;
}

/*
 * Serializes any vk_pipeline_cache_object (compiled tu_shader or tu_nir_shaders)
 * into an 8-byte aligned payload prefixed by tu_pipeline_binary_header.
 * Keeping the trailing payload identical to vk_pipeline_cache's serialized blob
 * format allows direct insertion into both in-memory and on-disk caches via
 * vk_pipeline_cache_create_and_insert_object().
 */
static VkResult
tu_create_pipeline_binary_from_cache_object(
   struct tu_device *device,
   const VkAllocationCallbacks *pAllocator,
   struct vk_pipeline_cache_object *object,
   uint32_t magic,
   bool is_nir,
   struct util_dynarray *pipeline_binaries,
   uint32_t *num_binaries)
{
   if (!object || !object->ops || !object->ops->serialize)
      return VK_SUCCESS;

   if (!pipeline_binaries) {
      (*num_binaries)++;
      return VK_SUCCESS;
   }

   struct blob blob;
   blob_init(&blob);
   if (!object->ops->serialize(object, &blob) || blob.out_of_memory) {
      blob_finish(&blob);
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   size_t total_size = sizeof(struct tu_pipeline_binary_header) + blob.size;
   void *data = vk_alloc2(&device->vk.alloc, pAllocator, total_size,
                          VK_PIPELINE_CACHE_BLOB_ALIGN,
                          VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!data) {
      blob_finish(&blob);
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   }

   struct tu_pipeline_binary_header hdr = {
      .magic = magic,
      .reserved = 0,
   };
   memcpy(data, &hdr, sizeof(hdr));
   memcpy((uint8_t *)data + sizeof(hdr), blob.data, blob.size);
   blob_finish(&blob);

   unsigned char binary_key[BLAKE3_KEY_LEN];
   _mesa_blake3_compute(data, total_size, binary_key);

   struct tu_pipeline_binary *pipeline_binary = NULL;
   VkResult result =
      tu_create_pipeline_binary(device, pAllocator,
                                binary_key, sizeof(binary_key),
                                data, total_size, is_nir, &pipeline_binary);
   if (result != VK_SUCCESS) {
      vk_free2(&device->vk.alloc, pAllocator, data);
      return result;
   }

   util_dynarray_append(pipeline_binaries, pipeline_binary);
   return result;
}

/*
 * Serializes a compiled tu_shader into a blob prefixed by TU_PIPELINE_BINARY_MAGIC_SHADER.
 */
static VkResult
tu_create_pipeline_binary_from_shader(struct tu_device *device,
                                      const VkAllocationCallbacks *pAllocator,
                                      struct tu_shader *shader,
                                      struct util_dynarray *pipeline_binaries,
                                      uint32_t *num_binaries)
{
   if (!shader || !shader->variant)
      return VK_SUCCESS;

   return tu_create_pipeline_binary_from_cache_object(
      device, pAllocator, &shader->base, TU_PIPELINE_BINARY_MAGIC_SHADER,
      false, pipeline_binaries, num_binaries);
}

/*
 * Serializes NIR representations (used in pipeline libraries) into a blob
 * prefixed by TU_PIPELINE_BINARY_MAGIC_NIR.
 */
static VkResult
tu_create_pipeline_binary_from_nir_shaders(struct tu_device *device,
                                           const VkAllocationCallbacks *pAllocator,
                                           struct tu_nir_shaders *shaders,
                                           struct util_dynarray *pipeline_binaries,
                                           uint32_t *num_binaries)
{
   if (!shaders)
      return VK_SUCCESS;

   return tu_create_pipeline_binary_from_cache_object(
      device, pAllocator, &shaders->base, TU_PIPELINE_BINARY_MAGIC_NIR,
      true, pipeline_binaries, num_binaries);
}

/*
 * Deserializes precompiled pipeline binaries provided in VkPipelineBinaryInfoKHR
 * through vk_pipeline_cache. Looks up existing objects in the cache first and
 * otherwise deserializes and inserts them via vk_pipeline_cache_create_and_insert_object(),
 * which also populates the on-disk shader cache when enabled.
 */
bool
tu_pipeline_binary_deserialize(struct vk_pipeline_cache *cache,
                               const VkPipelineBinaryInfoKHR *bin_info,
                               struct tu_shader *shaders[MESA_SHADER_STAGES],
                               struct tu_nir_shaders **nir_shaders_out)
{
   if (!bin_info || !bin_info->pPipelineBinaries || bin_info->binaryCount == 0)
      return false;

   bool success = true;
   for (uint32_t i = 0; i < bin_info->binaryCount; i++) {
      VK_FROM_HANDLE(tu_pipeline_binary, bin, bin_info->pPipelineBinaries[i]);
      if (!bin || !bin->data ||
          bin->size < sizeof(struct tu_pipeline_binary_header)) {
         success = false;
         continue;
      }

      const struct vk_pipeline_cache_object_ops *ops =
         bin->is_nir ? &tu_nir_shaders_ops : &tu_shader_ops;

      bool cache_hit = false;
      struct vk_pipeline_cache_object *obj =
         vk_pipeline_cache_lookup_object(cache, bin->key, bin->key_size,
                                         ops, &cache_hit);
      if (!obj) {
         const uint8_t *payload =
            (const uint8_t *)bin->data + sizeof(struct tu_pipeline_binary_header);
         size_t payload_size =
            bin->size - sizeof(struct tu_pipeline_binary_header);
         obj = vk_pipeline_cache_create_and_insert_object(
            cache, bin->key, bin->key_size, payload, payload_size, ops);
      }

      if (!obj) {
         success = false;
         continue;
      }

      if (bin->is_nir) {
         if (nir_shaders_out) {
            if (*nir_shaders_out)
               vk_pipeline_cache_object_unref(cache->base.device,
                                              &(*nir_shaders_out)->base);
            *nir_shaders_out = container_of(obj, struct tu_nir_shaders, base);
         } else {
            vk_pipeline_cache_object_unref(cache->base.device, obj);
         }
      } else {
         struct tu_shader *shader = container_of(obj, struct tu_shader, base);
         if (!shader->variant ||
             shader->variant->type < 0 ||
             shader->variant->type >= MESA_SHADER_STAGES) {
            vk_pipeline_cache_object_unref(cache->base.device, obj);
            success = false;
            continue;
         }
         mesa_shader_stage stage = shader->variant->type;
         if (shaders[stage])
            vk_pipeline_cache_object_unref(cache->base.device,
                                           &shaders[stage]->base);
         shaders[stage] = shader;
      }
   }

   return success;
}

/*
 * Extracts pipeline binaries from an already-compiled live VkPipeline.
 * Iterates across all active shader stages and serializes their compiled variants.
 */
static VkResult
tu_create_pipeline_binary_from_pipeline(struct tu_device *device,
                                        const VkAllocationCallbacks *pAllocator,
                                        struct tu_pipeline *pipeline,
                                        struct util_dynarray *pipeline_binaries,
                                        uint32_t *num_binaries)
{
   VkResult result = VK_SUCCESS;

   for (uint32_t i = 0; i < MESA_SHADER_STAGES; i++) {
      /* Unused stages hold the device's placeholder shaders. */
      if (!pipeline->shaders[i] ||
          !(pipeline->active_stages &
            mesa_to_vk_shader_stage((mesa_shader_stage) i)))
         continue;

      result = tu_create_pipeline_binary_from_shader(device, pAllocator,
                                                     pipeline->shaders[i],
                                                     pipeline_binaries,
                                                     num_binaries);
      if (result != VK_SUCCESS)
         return result;
   }

   if (pipeline->type == TU_PIPELINE_GRAPHICS_LIB) {
      struct tu_graphics_lib_pipeline *lib =
         tu_pipeline_to_graphics_lib(pipeline);
      if (lib->nir_shaders) {
         result = tu_create_pipeline_binary_from_nir_shaders(
            device, pAllocator, lib->nir_shaders, pipeline_binaries,
            num_binaries);
         if (result != VK_SUCCESS)
            return result;
      }
   }

   return result;
}

/*
 * Looks up compiled shaders from the driver's pipeline/disk cache using
 * the pipeline create info's computed stage hashes. Returns VK_PIPELINE_BINARY_MISSING_KHR
 * if any required shader stage is missing from the cache. Only stages that belong to the
 * pipeline's (library) state are looked up, since only those are compiled; library parts
 * without shader stages succeed with zero binaries.
 */
static VkResult
tu_create_pipeline_binary_from_cache(struct tu_device *device,
                                     const VkAllocationCallbacks *pAllocator,
                                     const VkPipelineCreateInfoKHR *pPipelineCreateInfo,
                                     struct util_dynarray *pipeline_binaries,
                                     uint32_t *num_binaries)
{
   if (!pPipelineCreateInfo || !pPipelineCreateInfo->pNext)
      return VK_PIPELINE_BINARY_MISSING_KHR;

   const VkGraphicsPipelineCreateInfo *gfx_info =
      vk_find_struct_const(pPipelineCreateInfo->pNext, GRAPHICS_PIPELINE_CREATE_INFO);
   const VkComputePipelineCreateInfo *comp_info =
      vk_find_struct_const(pPipelineCreateInfo->pNext, COMPUTE_PIPELINE_CREATE_INFO);

   unsigned char pipeline_blake3[BLAKE3_KEY_LEN];
   VkResult result = VK_SUCCESS;
   struct vk_pipeline_cache *cache = device->mem_cache;
   bool complete = true;

   if (gfx_info) {
      /* The shaders of a pipeline linked from libraries come from those
       * libraries (or are recompiled at link time under a different key), so
       * the internal cache cannot provide a complete binary set for it.
       */
      const VkPipelineLibraryCreateInfoKHR *library_info =
         vk_find_struct_const(gfx_info->pNext, PIPELINE_LIBRARY_CREATE_INFO_KHR);
      if (library_info && library_info->libraryCount > 0)
         return VK_PIPELINE_BINARY_MISSING_KHR;

      VkShaderStageFlags active_stages = 0;
      result = tu_generate_graphics_pipeline_key(device, gfx_info,
                                                 pipeline_blake3,
                                                 &active_stages);
      if (result != VK_SUCCESS)
         return result;

      unsigned char shader_blake3[BLAKE3_KEY_LEN];

      for (uint32_t i = 0; i < gfx_info->stageCount; i++) {
         /* Stages outside this pipeline's library state are ignored when the
          * pipeline is compiled, so they are never in the cache.
          */
         if (!(gfx_info->pStages[i].stage & active_stages))
            continue;

         mesa_shader_stage stage =
            vk_to_mesa_shader_stage(gfx_info->pStages[i].stage);
         tu_pipeline_stage_key(pipeline_blake3, stage, shader_blake3);

         bool application_cache_hit = false;
         struct tu_shader *shader =
            tu_pipeline_cache_lookup(cache, shader_blake3,
                                     sizeof(shader_blake3),
                                     &application_cache_hit);
         if (!shader) {
            complete = false;
            break;
         }

         result = tu_create_pipeline_binary_from_shader(
            device, pAllocator, shader, pipeline_binaries, num_binaries);
         vk_pipeline_cache_object_unref(&device->vk, &shader->base);
         if (result != VK_SUCCESS)
            return result;
      }

      /* Retained LTO NIR is only stored when shaders are compiled, so library
       * parts without shader stages (vertex input or fragment output
       * interface) never have it.
       */
      if (complete && active_stages &&
          (vk_graphics_pipeline_create_flags(gfx_info) &
           VK_PIPELINE_CREATE_2_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT)) {
         unsigned char nir_blake3[BLAKE3_KEY_LEN];
         tu_pipeline_nir_key(pipeline_blake3, nir_blake3);

         bool nir_cache_hit = false;
         struct tu_nir_shaders *nir_shaders =
            tu_nir_cache_lookup(cache, nir_blake3, sizeof(nir_blake3),
                                &nir_cache_hit);
         if (!nir_shaders) {
            complete = false;
         } else {
            result = tu_create_pipeline_binary_from_nir_shaders(
               device, pAllocator, nir_shaders, pipeline_binaries, num_binaries);
            vk_pipeline_cache_object_unref(&device->vk, &nir_shaders->base);
            if (result != VK_SUCCESS)
               return result;
         }
      }
   } else if (comp_info) {
      result =
         tu_generate_compute_pipeline_key(device, comp_info, pipeline_blake3);
      if (result != VK_SUCCESS)
         return result;

      bool application_cache_hit = false;
      struct tu_shader *shader =
         tu_pipeline_cache_lookup(cache, pipeline_blake3,
                                  sizeof(pipeline_blake3),
                                  &application_cache_hit);
      if (!shader) {
         complete = false;
      } else {
         result = tu_create_pipeline_binary_from_shader(
            device, pAllocator, shader, pipeline_binaries, num_binaries);
         vk_pipeline_cache_object_unref(&device->vk, &shader->base);
         if (result != VK_SUCCESS)
            return result;
      }
   } else {
      return VK_PIPELINE_BINARY_MISSING_KHR;
   }

   return complete ? VK_SUCCESS : VK_PIPELINE_BINARY_MISSING_KHR;
}

/*
 * Dispatches binary creation based on the source specified in VkPipelineBinaryCreateInfoKHR:
 * 1. pKeysAndDataInfo: Creating binaries from existing client memory buffers.
 * 2. pipeline: Creating binaries by capturing compiled state from a live pipeline.
 * 3. pPipelineCreateInfo: Creating binaries by looking up precompiled stages from internal cache.
 */
static VkResult
tu_create_pipeline_binaries(struct tu_device *device,
                            const VkPipelineBinaryCreateInfoKHR *pCreateInfo,
                            const VkAllocationCallbacks *pAllocator,
                            struct util_dynarray *pipeline_binaries,
                            uint32_t *num_binaries)
{
   VkResult result = VK_SUCCESS;

   if (pCreateInfo->pKeysAndDataInfo) {
      const VkPipelineBinaryKeysAndDataKHR *pKeysAndDataInfo =
         pCreateInfo->pKeysAndDataInfo;

      for (uint32_t i = 0; i < pKeysAndDataInfo->binaryCount; i++) {
         const VkPipelineBinaryDataKHR *pData =
            &pKeysAndDataInfo->pPipelineBinaryData[i];
         const VkPipelineBinaryKeyKHR *pKey =
            &pKeysAndDataInfo->pPipelineBinaryKeys[i];

         result = tu_create_pipeline_binary_from_data(
            device, pAllocator, pData, pKey, pipeline_binaries, num_binaries);
         if (result != VK_SUCCESS)
            return result;
      }
   } else if (pCreateInfo->pipeline) {
      VK_FROM_HANDLE(tu_pipeline, pipeline, pCreateInfo->pipeline);
      result = tu_create_pipeline_binary_from_pipeline(
         device, pAllocator, pipeline, pipeline_binaries, num_binaries);
   } else {
      result = tu_create_pipeline_binary_from_cache(
         device, pAllocator, pCreateInfo->pPipelineCreateInfo,
         pipeline_binaries, num_binaries);
   }

   return result;
}

/*
 * Destroys a pipeline binary object and frees its underlying payload buffer.
 */
static void
tu_destroy_pipeline_binary(struct tu_device *device,
                           const VkAllocationCallbacks *pAllocator,
                           struct tu_pipeline_binary *pipeline_binary)
{
   if (!pipeline_binary)
      return;

   vk_free2(&device->vk.alloc, pAllocator, pipeline_binary->data);
   vk_object_free(&device->vk, pAllocator, pipeline_binary);
}

/*
 * vkCreatePipelineBinariesKHR: Main entry point for the extension. Handles both
 * sizing queries (when pBinaries->pPipelineBinaries is NULL) and handle creation.
 * Returns VK_INCOMPLETE if the application-provided binary array is smaller than
 * the required number of binaries.
 */
VKAPI_ATTR VkResult VKAPI_CALL
tu_CreatePipelineBinariesKHR(VkDevice _device,
                             const VkPipelineBinaryCreateInfoKHR *pCreateInfo,
                             const VkAllocationCallbacks *pAllocator,
                             VkPipelineBinaryHandlesInfoKHR *pBinaries)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   struct util_dynarray pipeline_binaries;
   VkResult result;

   if (!pBinaries->pPipelineBinaries) {
      pBinaries->pipelineBinaryCount = 0;
      result = tu_create_pipeline_binaries(
         device, pCreateInfo, pAllocator, NULL, &pBinaries->pipelineBinaryCount);
      return result;
   }

   for (uint32_t i = 0; i < pBinaries->pipelineBinaryCount; i++)
      pBinaries->pPipelineBinaries[i] = VK_NULL_HANDLE;

   pipeline_binaries = UTIL_DYNARRAY_INIT;

   result = tu_create_pipeline_binaries(device, pCreateInfo, pAllocator,
                                        &pipeline_binaries, NULL);
   if (result != VK_SUCCESS) {
      util_dynarray_foreach (&pipeline_binaries, struct tu_pipeline_binary *, bin)
         tu_destroy_pipeline_binary(device, pAllocator, *bin);
      util_dynarray_fini(&pipeline_binaries);
      return result;
   }

   const uint32_t num_binaries =
      util_dynarray_num_elements(&pipeline_binaries, struct tu_pipeline_binary *);

   for (uint32_t i = 0; i < num_binaries; i++) {
      struct tu_pipeline_binary **pipeline_binary =
         util_dynarray_element(&pipeline_binaries, struct tu_pipeline_binary *, i);

      if (i < pBinaries->pipelineBinaryCount) {
         pBinaries->pPipelineBinaries[i] =
            tu_pipeline_binary_to_handle(*pipeline_binary);
      } else {
         tu_destroy_pipeline_binary(device, pAllocator, *pipeline_binary);
      }
   }

   result =
      (pBinaries->pipelineBinaryCount < num_binaries) ? VK_INCOMPLETE : result;
   pBinaries->pipelineBinaryCount = MIN2(num_binaries, pBinaries->pipelineBinaryCount);

   util_dynarray_fini(&pipeline_binaries);
   return result;
}

/*
 * vkDestroyPipelineBinaryKHR: Destroys the pipeline binary handle.
 */
VKAPI_ATTR void VKAPI_CALL
tu_DestroyPipelineBinaryKHR(VkDevice _device,
                            VkPipelineBinaryKHR pipelineBinary,
                            const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   VK_FROM_HANDLE(tu_pipeline_binary, pipeline_binary, pipelineBinary);

   tu_destroy_pipeline_binary(device, pAllocator, pipeline_binary);
}

/*
 * vkGetPipelineBinaryDataKHR: Retrieves the serialized data and key from a
 * pipeline binary object. Supports two-call idiom for buffer sizing.
 */
VKAPI_ATTR VkResult VKAPI_CALL
tu_GetPipelineBinaryDataKHR(VkDevice _device,
                            const VkPipelineBinaryDataInfoKHR *pInfo,
                            VkPipelineBinaryKeyKHR *pPipelineBinaryKey,
                            size_t *pPipelineBinaryDataSize,
                            void *pPipelineBinaryData)
{
   VK_FROM_HANDLE(tu_pipeline_binary, pipeline_binary, pInfo->pipelineBinary);
   const size_t size = pipeline_binary->size;

   if (pPipelineBinaryKey) {
      pPipelineBinaryKey->keySize =
         MIN2(pipeline_binary->key_size, sizeof(pPipelineBinaryKey->key));
      memcpy(pPipelineBinaryKey->key, pipeline_binary->key,
             pPipelineBinaryKey->keySize);
   }

   if (!pPipelineBinaryData) {
      *pPipelineBinaryDataSize = size;
      return VK_SUCCESS;
   }

   if (*pPipelineBinaryDataSize < size) {
      *pPipelineBinaryDataSize = size;
      return VK_ERROR_NOT_ENOUGH_SPACE_KHR;
   }

   memcpy(pPipelineBinaryData, pipeline_binary->data, size);
   *pPipelineBinaryDataSize = size;

   return VK_SUCCESS;
}

/*
 * vkReleaseCapturedPipelineDataKHR: Turnip keeps a pipeline's compiled shaders
 * for the pipeline's whole lifetime anyway, so there is no extra captured data
 * to release.
 */
VKAPI_ATTR VkResult VKAPI_CALL
tu_ReleaseCapturedPipelineDataKHR(
   VkDevice _device,
   const VkReleaseCapturedPipelineDataInfoKHR *pInfo,
   const VkAllocationCallbacks *pAllocator)
{
   return VK_SUCCESS;
}
