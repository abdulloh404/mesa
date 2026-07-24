/*
 * Copyright © 2019 Raspberry Pi Ltd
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

#include "v3dv_device.h"
#include "vk_pipeline_cache.h"
#include "util/blob.h"

/* The NIR and pipeline tiers share one vk_pipeline_cache, so their keys must
 * not collide: NIR keys are vk_pipeline_hash_shader_stage() outputs, while
 * pipeline keys hash the layout, every stage key and the pipeline key struct.
 */
static bool
shader_variant_write_to_blob(const struct v3dv_shader_variant *variant,
                             struct blob *blob)
{
   blob_write_uint32(blob, variant->stage);

   blob_write_uint32(blob, variant->prog_data_size);
   blob_write_bytes(blob, variant->prog_data.base, variant->prog_data_size);

   struct v3d_uniform_list *ulist = &variant->prog_data.base->uniforms;
   blob_write_uint32(blob, ulist->count);
   blob_write_bytes(blob, ulist->contents, sizeof(enum quniform_contents) * ulist->count);
   blob_write_bytes(blob, ulist->data, sizeof(uint32_t) * ulist->count);

   blob_write_uint32(blob, variant->assembly_offset);
   blob_write_uint32(blob, variant->qpu_insts_size);

   return !blob->out_of_memory;
}

static bool
v3dv_pipeline_shared_data_serialize(struct vk_pipeline_cache_object *object,
                                    struct blob *blob)
{
   struct v3dv_pipeline_shared_data *cache_entry =
      container_of(object, struct v3dv_pipeline_shared_data, base);

   uint8_t descriptor_maps_count = 0;
   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      if (broadcom_shader_stage_is_binning(stage))
         continue;
      if (cache_entry->maps[stage] == NULL)
         continue;
      descriptor_maps_count++;
   }

   /* Compute pipelines only have one descriptor map,
    * graphics pipelines may have 2 (VS+FS) or 3 (VS+GS+FS), since the binning
    * stages take the descriptor map from the render stage.
    */
   assert((descriptor_maps_count >= 2 && descriptor_maps_count <= 3) ||
          (descriptor_maps_count == 1 && cache_entry->variants[BROADCOM_SHADER_COMPUTE]));
   blob_write_uint8(blob, descriptor_maps_count);

   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      if (cache_entry->maps[stage] == NULL)
         continue;
      if (broadcom_shader_stage_is_binning(stage))
         continue;

      blob_write_uint8(blob, stage);
      blob_write_bytes(blob, cache_entry->maps[stage],
                       sizeof(struct v3dv_descriptor_maps));
   }

   uint8_t variant_count = 0;
   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      if (cache_entry->variants[stage] == NULL)
         continue;
      variant_count++;
   }

   /* Graphics pipelines with VS+FS have 3 variants, VS+GS+FS will have 5 and
    * compute pipelines only have 1.
    */
   assert((variant_count == 5  || variant_count == 3) ||
          (variant_count == 1 && cache_entry->variants[BROADCOM_SHADER_COMPUTE]));
   blob_write_uint8(blob, variant_count);

   uint32_t total_assembly_size = 0;
   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      if (cache_entry->variants[stage] == NULL)
         continue;

      blob_write_uint8(blob, stage);
      if (!shader_variant_write_to_blob(cache_entry->variants[stage], blob))
         return false;

      total_assembly_size += cache_entry->variants[stage]->qpu_insts_size;
   }
   blob_write_uint32(blob, total_assembly_size);

   assert(cache_entry->assembly_bo->map);
   assert(cache_entry->assembly_bo->size >= total_assembly_size);
   blob_write_bytes(blob, cache_entry->assembly_bo->map, total_assembly_size);

   return !blob->out_of_memory;
}

static struct v3dv_shader_variant *
shader_variant_create_from_blob(struct v3dv_device *device,
                                struct blob_reader *blob)
{
   VkResult result;

   uint32_t stage = blob_read_uint32(blob);
   if (stage >= BROADCOM_SHADER_STAGES)
      return NULL;

   uint32_t prog_data_size = blob_read_uint32(blob);
   if (prog_data_size != v3d_prog_data_size(broadcom_shader_stage_to_gl(stage)))
      return NULL;

   const void *prog_data = blob_read_bytes(blob, prog_data_size);
   if (blob->overrun)
      return NULL;

   uint32_t ulist_count = blob_read_uint32(blob);
   if (ulist_count > (blob->end - blob->current) / sizeof(enum quniform_contents))
      return NULL;

   uint32_t contents_size = sizeof(enum quniform_contents) * ulist_count;
   const void *contents_data = blob_read_bytes(blob, contents_size);
   if (blob->overrun)
      return NULL;

   size_t ulist_data_size = sizeof(uint32_t) * ulist_count;
   const void *ulist_data_data = blob_read_bytes(blob, ulist_data_size);
   if (blob->overrun)
      return NULL;

   uint32_t assembly_offset = blob_read_uint32(blob);
   uint32_t qpu_insts_size = blob_read_uint32(blob);

   /* shader_variant_create expects a newly created prog_data for their own,
    * as it is what the v3d compiler returns. So we are also allocating one
    * (including the uniform list) and filled it up with the data that we read
    * from the blob
    */
   struct v3d_prog_data *new_prog_data = rzalloc_size(NULL, prog_data_size);
   if (new_prog_data == NULL)
      return NULL;

   memcpy(new_prog_data, prog_data, prog_data_size);
   struct v3d_uniform_list *ulist = &new_prog_data->uniforms;
   ulist->count = ulist_count;
   ulist->contents = ralloc_array(new_prog_data, enum quniform_contents, ulist->count);
   ulist->data = ralloc_array(new_prog_data, uint32_t, ulist->count);
   if (ulist->contents == NULL || ulist->data == NULL) {
      ralloc_free(new_prog_data);
      return NULL;
   }
   memcpy(ulist->contents, contents_data, contents_size);
   memcpy(ulist->data, ulist_data_data, ulist_data_size);

   struct v3dv_shader_variant *variant =
      v3dv_shader_variant_create(device, stage,
                                 new_prog_data, prog_data_size,
                                 assembly_offset,
                                 NULL, qpu_insts_size,
                                 &result);
   if (variant == NULL)
      ralloc_free(new_prog_data);

   return variant;
}

static struct v3dv_pipeline_shared_data *
v3dv_pipeline_shared_data_new(struct v3dv_device *device,
                              const unsigned char blake3_key[BLAKE3_KEY_LEN],
                              struct v3dv_descriptor_maps **maps,
                              struct v3dv_shader_variant **variants,
                              const uint64_t *total_assembly,
                              const uint32_t total_assembly_size)
{
   size_t size = sizeof(struct v3dv_pipeline_shared_data);
   /* We create new_entry using the device alloc. Right now shared_data is ref
    * and unref by both the pipeline and the pipeline cache, so we can't
    * ensure that the cache or pipeline alloc will be available on the last
    * unref.
    */
   struct v3dv_pipeline_shared_data *new_entry =
      vk_zalloc2(&device->vk.alloc, NULL, size, 8,
                 VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

   if (new_entry == NULL)
      return NULL;

   memcpy(new_entry->blake3_key, blake3_key, BLAKE3_KEY_LEN);
   vk_pipeline_cache_object_init(&device->vk, &new_entry->base,
                                 &v3dv_pipeline_shared_data_ops,
                                 new_entry->blake3_key, BLAKE3_KEY_LEN);

   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      new_entry->maps[stage] = maps[stage];
      new_entry->variants[stage] = variants[stage];
   }

   struct v3dv_bo *bo = v3dv_bo_alloc(device, total_assembly_size,
                                      "pipeline shader assembly", true);
   if (!bo) {
      mesa_loge("failed to allocate memory for shaders assembly\n");
      goto fail;
   }
   new_entry->assembly_bo = bo;

   bool ok = v3dv_bo_map(device, bo, total_assembly_size);
   if (!ok) {
      mesa_loge("failed to map source shader buffer\n");
      goto fail;
   }

   memcpy(bo->map, total_assembly, total_assembly_size);

   return new_entry;

fail:
   /* The caller keeps ownership of the maps and variants arrays on
    * failure: detach them so the unref below only destroys what this
    * function created.
    */
   memset(new_entry->maps, 0, sizeof(new_entry->maps));
   memset(new_entry->variants, 0, sizeof(new_entry->variants));
   v3dv_pipeline_shared_data_unref(device, new_entry);
   return NULL;
}

static struct vk_pipeline_cache_object *
v3dv_pipeline_shared_data_deserialize(struct vk_pipeline_cache *cache,
                                      const void *key_data,
                                      size_t key_size,
                                      struct blob_reader *blob)
{
   struct v3dv_device *device =
      container_of(cache->base.device, struct v3dv_device, vk);

   assert(key_size == BLAKE3_KEY_LEN);

   struct v3dv_descriptor_maps *maps[BROADCOM_SHADER_STAGES] = { 0 };
   struct v3dv_shader_variant *variants[BROADCOM_SHADER_STAGES] = { 0 };

   uint8_t descriptor_maps_count = blob_read_uint8(blob);
   for (uint8_t count = 0; count < descriptor_maps_count; count++) {
      uint8_t stage = blob_read_uint8(blob);
      if (stage >= BROADCOM_SHADER_STAGES ||
          broadcom_shader_stage_is_binning(stage) ||
          maps[stage] != NULL)
         goto fail;

      const struct v3dv_descriptor_maps *current_maps =
         blob_read_bytes(blob, sizeof(struct v3dv_descriptor_maps));

      if (blob->overrun)
         goto fail;

      maps[stage] = vk_zalloc2(&device->vk.alloc, NULL,
                               sizeof(struct v3dv_descriptor_maps), 8,
                               VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);

      if (maps[stage] == NULL)
         goto fail;

      memcpy(maps[stage], current_maps, sizeof(struct v3dv_descriptor_maps));
      if (broadcom_shader_stage_is_render_with_binning(stage)) {
         enum broadcom_shader_stage bin_stage =
            broadcom_binning_shader_stage_for_render_stage(stage);
            maps[bin_stage] = maps[stage];
      }
   }

   uint8_t variant_count = blob_read_uint8(blob);

   uint64_t variants_assembly_size = 0;
   for (uint8_t count = 0; count < variant_count; count++) {
      uint8_t stage = blob_read_uint8(blob);
      if (stage >= BROADCOM_SHADER_STAGES || variants[stage] != NULL)
         goto fail;

      variants[stage] = shader_variant_create_from_blob(device, blob);
      if (variants[stage] == NULL || variants[stage]->stage != stage)
         goto fail;

      variants_assembly_size += variants[stage]->qpu_insts_size;
   }

   uint32_t total_assembly_size = blob_read_uint32(blob);
   const uint64_t *total_assembly =
      blob_read_bytes(blob, total_assembly_size);

   if (blob->overrun)
      goto fail;

   /* Serializing reads the sum of the variants' qpu_insts_size back out of
    * the assembly BO, so it must not exceed what the BO will hold.
    */
   if (variants_assembly_size != total_assembly_size)
      goto fail;

   struct v3dv_pipeline_shared_data *data =
      v3dv_pipeline_shared_data_new(device, key_data, maps, variants,
                                    total_assembly, total_assembly_size);

   if (!data)
      goto fail;

   return &data->base;

fail:
   for (int i = 0; i < BROADCOM_SHADER_STAGES; i++) {
      if (maps[i] && !broadcom_shader_stage_is_binning(i))
         vk_free2(&device->vk.alloc, NULL, maps[i]);
      if (variants[i])
         v3dv_shader_variant_destroy(device, variants[i]);
   }
   return NULL;
}

static void
v3dv_pipeline_shared_data_destroy(struct vk_device *_device,
                                  struct vk_pipeline_cache_object *object)
{
   struct v3dv_device *device =
      container_of(_device, struct v3dv_device, vk);
   struct v3dv_pipeline_shared_data *shared_data =
      container_of(object, struct v3dv_pipeline_shared_data, base);

   for (uint8_t stage = 0; stage < BROADCOM_SHADER_STAGES; stage++) {
      if (shared_data->variants[stage] != NULL)
         v3dv_shader_variant_destroy(device, shared_data->variants[stage]);

      /* We don't free binning descriptor maps as we are sharing them
       * with the render shaders.
       */
      if (shared_data->maps[stage] != NULL &&
          !broadcom_shader_stage_is_binning(stage)) {
         vk_free(&device->vk.alloc, shared_data->maps[stage]);
      }
   }

   if (shared_data->assembly_bo)
      v3dv_bo_free(device, shared_data->assembly_bo);

   vk_pipeline_cache_object_finish(&shared_data->base);
   vk_free(&device->vk.alloc, shared_data);
}

const struct vk_pipeline_cache_object_ops v3dv_pipeline_shared_data_ops = {
   .serialize = v3dv_pipeline_shared_data_serialize,
   .deserialize = v3dv_pipeline_shared_data_deserialize,
   .destroy = v3dv_pipeline_shared_data_destroy,
};

void
v3dv_pipeline_shared_data_unref(struct v3dv_device *device,
                                struct v3dv_pipeline_shared_data *shared_data)
{
   vk_pipeline_cache_object_unref(&device->vk, &shared_data->base);
}

/* Whether all caching is disabled, either globally or because no cache was
 * provided and the device-global default cache is disabled.
 */
static bool
v3dv_pipeline_cache_disabled(struct v3dv_device *device,
                             const struct vk_pipeline_cache *cache)
{
   if (!device->instance->pipeline_cache_enabled)
      return true;

   if (cache == NULL && device->default_pipeline_cache == NULL)
      return true;

   return false;
}

nir_shader *
v3dv_pipeline_cache_search_for_nir(struct v3dv_device *device,
                                   struct vk_pipeline_cache *cache,
                                   const nir_shader_compiler_options *nir_options,
                                   const unsigned char blake3_key[BLAKE3_KEY_LEN])
{
   if (v3dv_pipeline_cache_disabled(device, cache))
      return NULL;

   if (cache == NULL)
      cache = device->default_pipeline_cache;

   /* Pass a NULL mem_ctx so the returned NIR is standalone and the
    * p_stage keeps the reference to it, as we keep open the
    * possibility of compiling a shader variant after cache creation.
    */
   return vk_pipeline_cache_lookup_nir(cache, blake3_key, BLAKE3_KEY_LEN,
                                       nir_options, NULL, NULL);
}

void
v3dv_pipeline_cache_upload_nir(struct v3dv_device *device,
                               struct vk_pipeline_cache *cache,
                               const nir_shader *nir,
                               const unsigned char blake3_key[BLAKE3_KEY_LEN])
{
   if (v3dv_pipeline_cache_disabled(device, cache))
      return;

   if (cache == NULL)
      cache = device->default_pipeline_cache;

   vk_pipeline_cache_add_nir(cache, blake3_key, BLAKE3_KEY_LEN, nir);
}

/* Looks up pipeline data in the cache.
 *
 * Returns a referenced v3dv_pipeline_shared_data on a cache hit, or
 * NULL on a cache miss. The caller is responsible for unreffing the
 * returned object.
 */
struct v3dv_pipeline_shared_data *
v3dv_pipeline_cache_search_for_pipeline(struct v3dv_device *device,
                                        struct vk_pipeline_cache *cache,
                                        const unsigned char blake3_key[BLAKE3_KEY_LEN],
                                        bool *cache_hit)
{
   if (v3dv_pipeline_cache_disabled(device, cache))
      return NULL;

   if (cache == NULL)
      cache = device->default_pipeline_cache;

   struct vk_pipeline_cache_object *object =
      vk_pipeline_cache_lookup_object(cache, blake3_key, BLAKE3_KEY_LEN,
                                      &v3dv_pipeline_shared_data_ops,
                                      cache_hit);
   if (object == NULL)
      return NULL;

   return container_of(object, struct v3dv_pipeline_shared_data, base);
}

/* Uploads all the "cacheable" or shared data from the pipeline */
void
v3dv_pipeline_cache_upload_pipeline(struct v3dv_pipeline *pipeline,
                                    struct vk_pipeline_cache *cache)
{
   struct v3dv_device *device = pipeline->device;

   if (v3dv_pipeline_cache_disabled(device, cache))
      return;

   if (cache == NULL)
      cache = device->default_pipeline_cache;

   /* This consumes the reference owned by the pipeline and returns a
    * reference to the object in the cache, which may be a pre-existing
    * equivalent object if some other thread beat us to the insert.
    */
   struct vk_pipeline_cache_object *object =
      vk_pipeline_cache_add_object(cache, &pipeline->shared_data->base);

   pipeline->shared_data =
      container_of(object, struct v3dv_pipeline_shared_data, base);
}
