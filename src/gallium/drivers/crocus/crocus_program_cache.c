/*
 * Copyright © 2017 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/**
 * @file crocus_program_cache.c
 *
 * The in-memory program cache.  This is basically a hash table mapping
 * API-specified shaders and a state key to a compiled variant.  It also
 * takes care of uploading shader assembly into a BO for use on the GPU.
 */

#include <stdio.h>
#include <errno.h>
#include "pipe/p_defines.h"
#include "pipe/p_state.h"
#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "util/u_atomic.h"
#include "util/hash_table.h"
#include "util/set.h"
#include "util/u_upload_mgr.h"
#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"
#include "intel/compiler/elk/elk_compiler.h"
#include "intel/compiler/elk/elk_disasm.h"
#include "intel/compiler/elk/elk_nir.h"
#include "crocus_context.h"
#include "crocus_resource.h"
#include "crocus_program_cache_size.h"

struct keybox {
   uint16_t size;
   enum crocus_program_cache_id cache_id;
   uint8_t data[0];
};

static struct keybox *
make_keybox(void *mem_ctx, enum crocus_program_cache_id cache_id,
            const void *key, uint32_t key_size)
{
   struct keybox *keybox =
      ralloc_size(mem_ctx, sizeof(struct keybox) + key_size);

   keybox->cache_id = cache_id;
   keybox->size = key_size;
   memcpy(keybox->data, key, key_size);

   return keybox;
}

static uint32_t
keybox_hash(const void *void_key)
{
   const struct keybox *key = void_key;
   return _mesa_hash_data(&key->cache_id, key->size + sizeof(key->cache_id));
}

static bool
keybox_equals(const void *void_a, const void *void_b)
{
   const struct keybox *a = void_a, *b = void_b;
   if (a->size != b->size)
      return false;

   return memcmp(a->data, b->data, a->size) == 0;
}

struct crocus_compiled_shader *
crocus_find_cached_shader(struct crocus_context *ice,
                          enum crocus_program_cache_id cache_id,
                          uint32_t key_size, const void *key)
{
   struct keybox *keybox = make_keybox(NULL, cache_id, key, key_size);
   struct hash_entry *entry =
      _mesa_hash_table_search(ice->shaders.cache, keybox);

   ralloc_free(keybox);

   return entry ? entry->data : NULL;
}

const void *
crocus_find_previous_compile(const struct crocus_context *ice,
                             enum crocus_program_cache_id cache_id,
                             unsigned program_string_id)
{
   hash_table_foreach(ice->shaders.cache, entry) {
      const struct keybox *keybox = entry->key;
      const struct elk_base_prog_key *key = (const void *)keybox->data;
      if (keybox->cache_id == cache_id &&
          key->program_string_id == program_string_id) {
         return keybox->data;
      }
   }

   return NULL;
}

static uint32_t
slot_hash(const void *key)
{
   const struct crocus_shader_slot *slot = key;
   return slot->hash;
}

static bool
slot_equals(const void *a, const void *b)
{
   const struct crocus_shader_slot *x = a, *y = b;
   return x->size == y->size && memcmp(x->data, y->data, x->size) == 0;
}

/**
 * Copy the live slots into a new BO of \p new_size: at their offsets
 * (\p keep_offsets, an upload growing a full BO) or packed from offset 0
 * (a compaction, which moves every offset).  The old BO is released here;
 * batches that used it hold their own reference until they retire, so
 * assembly the GPU may still read is never overwritten.  When the new BO
 * cannot be allocated or mapped, nothing changes and false is returned.
 */
static bool
crocus_program_cache_new_bo(struct crocus_context *ice, uint32_t new_size,
                            bool keep_offsets)
{
   struct crocus_screen *screen = (struct crocus_screen *)ice->ctx.screen;
   struct crocus_bo *bo =
      crocus_bo_alloc(screen->bufmgr, "program cache", new_size);
   if (!bo)
      return false;
   void *map = crocus_bo_map(NULL, bo, MAP_READ | MAP_WRITE |
                             MAP_ASYNC | MAP_PERSISTENT);
   if (!map) {
      crocus_bo_unreference(bo);
      return false;
   }

   uint32_t offset = 0;
   set_foreach(ice->shaders.slots, entry) {
      struct crocus_shader_slot *slot = (void *)entry->key;
      if (!keep_offsets) {
         slot->offset = offset;
         offset += align(slot->size, 64);
      }
      memcpy(map + slot->offset, slot->data, slot->size);
   }
   if (keep_offsets)
      offset = ice->shaders.cache_next_offset;

   crocus_bo_unmap(ice->shaders.cache_bo);
   crocus_bo_unreference(ice->shaders.cache_bo);
   ice->shaders.cache_bo = bo;
   ice->shaders.cache_bo_map = map;
   ice->shaders.cache_next_offset = offset;

   if (keep_offsets) {
      /* As the BO only moved: re-emit what carries its address. */
      if (screen->devinfo.ver <= 5) {
         ice->state.dirty |= CROCUS_DIRTY_CLIP | CROCUS_DIRTY_RASTER |
            CROCUS_DIRTY_WM;
         ice->state.stage_dirty |= CROCUS_STAGE_DIRTY_VS;
      }
   } else {
      /* Every shader offset changed.  Not the streamout buffers and SVBI:
       * re-emitting them would reset the write offsets of an active
       * transform feedback (see DEBUG_REEMIT in crocus_draw.c).
       */
      ice->state.dirty |= ~(CROCUS_DIRTY_GEN7_SO_BUFFERS |
                            CROCUS_DIRTY_GEN6_SVBI);
      ice->state.stage_dirty = ~0ull;
   }
   ice->batches[CROCUS_BATCH_RENDER].state_base_address_emitted = false;
   ice->batches[CROCUS_BATCH_COMPUTE].state_base_address_emitted = false;
   return true;
}

/**
 * At a safe point - the start of a draw or a dispatch, before any shader
 * is looked up and while nothing holds an offset - move the live slots
 * into a BO sized for them when it would shrink or over half of it is
 * dead.  The only place offsets change.
 */
void
crocus_program_cache_compact(struct crocus_context *ice)
{
   const uint32_t size = ice->shaders.cache_bo->size;
   const uint32_t live = ice->shaders.slots_live;

   if (!crocus_program_cache_should_compact(size, live,
                                            ice->shaders.cache_next_offset))
      return;

   const uint32_t new_size = crocus_program_cache_next_size(size, live, 0);
   if (!crocus_program_cache_new_bo(ice, new_size, false)) {
      /* Keep the old BO: correct, only less compact */
      perf_debug(&ice->dbg, "crocus: program cache compaction failed\n");
      return;
   }
   perf_debug(&ice->dbg,
              "crocus: program cache compaction: live %u B, size %u -> %u B\n",
              live, size, new_size);
}

/**
 * The slot holding \p assembly: an existing one with the same bytes (as
 * programs generated at runtime often compile to the same thing), or a new
 * one appended to the BO, growing it when full.  Never moves an offset
 * (see crocus_program_cache_compact).  Takes a reference.  NULL when the
 * BO is full and a bigger one cannot be allocated.
 */
struct crocus_shader_slot *
crocus_shader_slot_upload(struct crocus_context *ice, const void *assembly,
                          uint32_t size)
{
   const uint32_t hash = _mesa_hash_data(assembly, size);
   struct crocus_shader_slot probe = {
      .size = size, .hash = hash, .data = (void *)assembly,
   };
   struct set_entry *entry =
      _mesa_set_search_pre_hashed(ice->shaders.slots, hash, &probe);
   if (entry) {
      struct crocus_shader_slot *slot = (void *)entry->key;
      slot->refcount++;
      return slot;
   }

   const uint32_t need = align(size, 64);
   const uint32_t used = ice->shaders.cache_next_offset;
   if (used + need > ice->shaders.cache_bo->size &&
       !crocus_program_cache_new_bo(ice,
          crocus_program_cache_grow_size(ice->shaders.cache_bo->size, used,
                                         need), true))
      return NULL;   /* no room and no bigger BO: the caller fails */

   struct crocus_shader_slot *slot =
      rzalloc(ice->shaders.slots, struct crocus_shader_slot);
   slot->offset = ice->shaders.cache_next_offset;
   slot->size = size;
   slot->refcount = 1;
   slot->hash = hash;
   slot->data = ralloc_memdup(slot, assembly, size);
   memcpy(ice->shaders.cache_bo_map + slot->offset, assembly, size);

   ice->shaders.cache_next_offset += need;
   ice->shaders.slots_live += need;
   _mesa_set_add_pre_hashed(ice->shaders.slots, hash, slot);
   return slot;
}

static void
crocus_delete_shader_variant(struct crocus_context *ice,
                             struct crocus_compiled_shader *shader)
{
   crocus_shader_slot_unref(ice, shader->slot);
   crocus_shader_binary_unref(shader->binary);
   ralloc_free(shader);
}

/** Point *dst at src, taking and dropping references; frees at zero. */
void
crocus_shader_variant_reference(struct crocus_context *ice,
                                struct crocus_compiled_shader **dst,
                                struct crocus_compiled_shader *src)
{
   struct crocus_compiled_shader *old = *dst;

   if (pipe_reference(old ? &old->ref : NULL, src ? &src->ref : NULL))
      crocus_delete_shader_variant(ice, old);
   *dst = src;
}

/**
 * Bind \p variant (may be NULL) at \p binding.  The reference of the
 * variant bound before is dropped only by crocus_release_pending_variants(),
 * at the end of the shader update: until then the update may still read its
 * prog_data (old URB sizes, the old VUE map).
 */
void
crocus_bind_variant(struct crocus_context *ice,
                    struct crocus_compiled_shader **binding,
                    struct crocus_compiled_shader *variant)
{
   if (*binding == variant)
      return;
   if (variant)
      pipe_reference(NULL, &variant->ref);
   if (*binding) {
      util_dynarray_append(&ice->shaders.pending_release, *binding);
   }
   *binding = variant;
}

void
crocus_release_pending_variants(struct crocus_context *ice)
{
   util_dynarray_foreach(&ice->shaders.pending_release,
                         struct crocus_compiled_shader *, shader) {
      struct crocus_compiled_shader *variant = *shader;
      crocus_shader_variant_reference(ice, &variant, NULL);
   }
   util_dynarray_clear(&ice->shaders.pending_release);
}

/**
 * Drop the cache table's reference to every variant of the API shader
 * \p program_id: a bound variant lives on until it is unbound.
 */
void
crocus_remove_program_variants(struct crocus_context *ice, unsigned program_id)
{
   hash_table_foreach(ice->shaders.cache, entry) {
      const struct keybox *keybox = entry->key;
      if (keybox->cache_id > CROCUS_CACHE_CS)
         continue;   /* blorp, clip, sf, ff_gs: not from an API shader */

      const struct elk_base_prog_key *key = (const void *)keybox->data;
      if (key->program_string_id != program_id)
         continue;

      struct crocus_compiled_shader *shader = entry->data;
      _mesa_hash_table_remove(ice->shaders.cache, entry);
      crocus_shader_variant_reference(ice, &shader, NULL);
   }
}

/**
 * A shader was deleted (in any context's driver thread): queue its
 * program_id to every context that has variants of it.  Each context
 * drops them itself, in crocus_drain_deleted_programs().
 */
void
crocus_notify_program_deleted(struct crocus_screen *screen,
                              unsigned program_id)
{
   const void *key = (const void *)(uintptr_t)program_id;

   simple_mtx_lock(&screen->contexts_lock);
   list_for_each_entry(struct crocus_context, ice, &screen->contexts,
                       shaders.screen_link) {
      simple_mtx_lock(&ice->shaders.deleted_lock);
      struct set_entry *entry = _mesa_set_search(ice->shaders.program_ids, key);
      if (entry) {
         _mesa_set_remove(ice->shaders.program_ids, entry);
         util_dynarray_append(&ice->shaders.deleted_program_ids, program_id);
         p_atomic_inc(&ice->shaders.deleted_pending);
      }
      simple_mtx_unlock(&ice->shaders.deleted_lock);
   }
   simple_mtx_unlock(&screen->contexts_lock);
}

/**
 * Drop this context's variants of deleted shaders.  Called by the
 * context's own thread at the start of a draw or a dispatch.
 */
void
crocus_drain_deleted_programs(struct crocus_context *ice)
{
   if (!p_atomic_read(&ice->shaders.deleted_pending))
      return;

   struct util_dynarray ids;
   util_dynarray_init(&ids, NULL);

   simple_mtx_lock(&ice->shaders.deleted_lock);
   util_dynarray_append_dynarray(&ids, &ice->shaders.deleted_program_ids);
   util_dynarray_clear(&ice->shaders.deleted_program_ids);
   p_atomic_set(&ice->shaders.deleted_pending, 0);
   simple_mtx_unlock(&ice->shaders.deleted_lock);

   util_dynarray_foreach(&ids, unsigned, id)
      crocus_remove_program_variants(ice, *id);
   util_dynarray_fini(&ids);
}

/** Drop a reference; at zero the slot's bytes are dead until a compaction. */
void
crocus_shader_slot_unref(struct crocus_context *ice,
                         struct crocus_shader_slot *slot)
{
   assert(slot->refcount > 0);
   if (--slot->refcount)
      return;

   _mesa_set_remove_key(ice->shaders.slots, slot);
   ice->shaders.slots_live -= align(slot->size, 64);
   ralloc_free(slot);
}

/**
 * A new variant in this context's cache table, its assembly in a slot.
 * The table holds the one reference it starts with.  NULL when there is
 * no room for the assembly.
 */
static struct crocus_compiled_shader *
crocus_new_variant(struct crocus_context *ice,
                   enum crocus_program_cache_id cache_id, uint32_t key_size,
                   const void *key, const void *assembly, uint32_t asm_size)
{
   struct crocus_shader_slot *slot =
      crocus_shader_slot_upload(ice, assembly, asm_size);
   if (!slot)
      return NULL;

   struct crocus_compiled_shader *shader =
      rzalloc_size(ice->shaders.cache, sizeof(struct crocus_compiled_shader));
   pipe_reference_init(&shader->ref, 1);   /* the cache table's */
   shader->slot = slot;

   const struct elk_base_prog_key *base = key;
   if (cache_id <= CROCUS_CACHE_CS && base->program_string_id) {
      /* A variant of an API shader: a deletion has to reach this context.
       * The passthrough TCS (id 0) has no API shader to delete; its
       * variants stay, bounded by its key space like blorp, clip and sf.
       */
      simple_mtx_lock(&ice->shaders.deleted_lock);
      _mesa_set_add(ice->shaders.program_ids,
                    (void *)(uintptr_t)base->program_string_id);
      simple_mtx_unlock(&ice->shaders.deleted_lock);
   }

   struct keybox *keybox = make_keybox(shader, cache_id, key, key_size);
   _mesa_hash_table_insert(ice->shaders.cache, keybox, shader);
   return shader;
}

/**
 * A variant owning its data (blorp, clip, sf, ff_gs: compiled on this
 * context's thread, never precompiled).
 */
struct crocus_compiled_shader *
crocus_upload_shader(struct crocus_context *ice,
                     enum crocus_program_cache_id cache_id, uint32_t key_size,
                     const void *key, const void *assembly, uint32_t asm_size,
                     struct elk_stage_prog_data *prog_data,
                     uint32_t prog_data_size, uint32_t *streamout,
                     enum elk_param_builtin *system_values,
                     unsigned num_system_values, unsigned num_cbufs,
                     const struct crocus_binding_table *bt)
{
   struct crocus_compiled_shader *shader =
      crocus_new_variant(ice, cache_id, key_size, key, assembly, asm_size);
   if (!shader) {
      if (prog_data_size > 16)
         ralloc_free(prog_data->param);
      ralloc_free(prog_data);
      ralloc_free(streamout);
      ralloc_free(system_values);
      return NULL;
   }

   shader->prog_data = prog_data;
   shader->prog_data_size = prog_data_size;
   shader->streamout = streamout;
   shader->system_values = system_values;
   shader->num_system_values = num_system_values;
   shader->num_cbufs = num_cbufs;
   shader->bt = *bt;

   ralloc_steal(shader, shader->prog_data);
   if (prog_data_size > 16)
      ralloc_steal(shader->prog_data, prog_data->param);
   ralloc_steal(shader, shader->streamout);
   ralloc_steal(shader, shader->system_values);

   return shader;
}

/**
 * Take over a compiled binary: the assembly is copied, prog_data,
 * streamout and system_values are stolen (ralloc) into the binary.
 * Thread-safe: touches no context.
 */
struct crocus_shader_binary *
crocus_shader_binary_create(const void *assembly,
                            struct elk_stage_prog_data *prog_data,
                            uint32_t prog_data_size, uint32_t *streamout,
                            enum elk_param_builtin *system_values,
                            unsigned num_system_values, unsigned num_cbufs,
                            const struct crocus_binding_table *bt)
{
   struct crocus_shader_binary *bin = rzalloc(NULL, struct crocus_shader_binary);
   pipe_reference_init(&bin->ref, 1);
   bin->asm_size = prog_data->program_size;
   bin->assembly = ralloc_memdup(bin, assembly, bin->asm_size);
   bin->prog_data = prog_data;
   bin->prog_data_size = prog_data_size;
   bin->streamout = streamout;
   bin->system_values = system_values;
   bin->num_system_values = num_system_values;
   bin->num_cbufs = num_cbufs;
   bin->bt = *bt;

   ralloc_steal(bin, prog_data);
   if (prog_data_size > 16)
      ralloc_steal(prog_data, prog_data->param);
   ralloc_steal(bin, streamout);
   ralloc_steal(bin, system_values);
   return bin;
}

void
crocus_shader_binary_unref(struct crocus_shader_binary *bin)
{
   if (bin && pipe_reference(&bin->ref, NULL))
      ralloc_free(bin);
}

/**
 * A variant of this context made from \p bin, taking over the caller's
 * reference to it.  Called on this context's thread.
 */
struct crocus_compiled_shader *
crocus_adopt_binary(struct crocus_context *ice,
                    enum crocus_program_cache_id cache_id, uint32_t key_size,
                    const void *key, struct crocus_shader_binary *bin)
{
   struct crocus_compiled_shader *shader =
      crocus_new_variant(ice, cache_id, key_size, key, bin->assembly,
                         bin->asm_size);
   if (!shader) {
      crocus_shader_binary_unref(bin);
      return NULL;
   }

   shader->binary = bin;
   shader->prog_data = bin->prog_data;
   shader->prog_data_size = bin->prog_data_size;
   shader->streamout = bin->streamout;
   shader->system_values = bin->system_values;
   shader->num_system_values = bin->num_system_values;
   shader->num_cbufs = bin->num_cbufs;
   shader->bt = bin->bt;
   return shader;
}

bool
crocus_blorp_lookup_shader(struct blorp_batch *blorp_batch, const void *key,
                           uint32_t key_size, uint64_t *kernel_out,
                           void *prog_data_out,
                           UNUSED const struct intel_shader_info **info_out)
{
   struct blorp_context *blorp = blorp_batch->blorp;
   struct crocus_context *ice = blorp->driver_ctx;
   struct crocus_compiled_shader *shader =
      crocus_find_cached_shader(ice, CROCUS_CACHE_BLORP, key_size, key);

   if (!shader)
      return false;

   *kernel_out = crocus_shader_offset(shader);
   *((void **)prog_data_out) = shader->prog_data;

   return true;
}

bool
crocus_blorp_upload_shader(struct blorp_batch *blorp_batch, uint32_t stage,
                           const void *key, uint32_t key_size,
                           const void *kernel, uint32_t kernel_size,
                           const void *prog_data_templ,
                           uint32_t prog_data_size,
                           UNUSED const struct intel_shader_bin *src_bin,
                           uint64_t *kernel_out,
                           void *prog_data_out,
                           UNUSED const struct intel_shader_info **info_out)
{
   struct blorp_context *blorp = blorp_batch->blorp;
   struct crocus_context *ice = blorp->driver_ctx;

   struct elk_stage_prog_data *prog_data = ralloc_size(NULL, prog_data_size);
   memcpy(prog_data, prog_data_templ, prog_data_size);

   struct crocus_binding_table bt;
   memset(&bt, 0, sizeof(bt));

   struct crocus_compiled_shader *shader = crocus_upload_shader(
      ice, CROCUS_CACHE_BLORP, key_size, key, kernel, kernel_size, prog_data,
      prog_data_size, NULL, NULL, 0, 0, &bt);
   if (!shader)
      return false;

   *kernel_out = crocus_shader_offset(shader);
   *((void **)prog_data_out) = shader->prog_data;

   return true;
}

void
crocus_init_program_cache(struct crocus_context *ice)
{
   struct crocus_screen *screen = (struct crocus_screen *)ice->ctx.screen;
   ice->shaders.cache =
      _mesa_hash_table_create(ice, keybox_hash, keybox_equals);
   ice->shaders.slots = _mesa_set_create(ice, slot_hash, slot_equals);
   ice->shaders.slots_live = 0;
   util_dynarray_init(&ice->shaders.pending_release, ice);

   simple_mtx_init(&ice->shaders.deleted_lock, mtx_plain);
   ice->shaders.program_ids =
      _mesa_set_create(ice, _mesa_hash_pointer, _mesa_key_pointer_equal);
   util_dynarray_init(&ice->shaders.deleted_program_ids, ice);
   ice->shaders.deleted_pending = 0;

   simple_mtx_lock(&screen->contexts_lock);
   list_addtail(&ice->shaders.screen_link, &screen->contexts);
   simple_mtx_unlock(&screen->contexts_lock);

   ice->shaders.cache_bo =
      crocus_bo_alloc(screen->bufmgr, "program_cache",
                      CROCUS_PROGRAM_CACHE_MIN_SIZE);
   ice->shaders.cache_bo_map =
      crocus_bo_map(NULL, ice->shaders.cache_bo,
                    MAP_READ | MAP_WRITE | MAP_ASYNC | MAP_PERSISTENT);
}

void
crocus_destroy_program_cache(struct crocus_context *ice)
{
   struct crocus_screen *screen = (struct crocus_screen *)ice->ctx.screen;

   simple_mtx_lock(&screen->contexts_lock);
   list_del(&ice->shaders.screen_link);
   simple_mtx_unlock(&screen->contexts_lock);
   simple_mtx_destroy(&ice->shaders.deleted_lock);
   util_dynarray_fini(&ice->shaders.deleted_program_ids);
   ralloc_free(ice->shaders.program_ids);

   /* Drop every reference, so variants free their slots and binaries */
   for (int i = 0; i < MESA_SHADER_STAGES; i++)
      crocus_bind_variant(ice, &ice->shaders.prog[i], NULL);
   crocus_bind_variant(ice, &ice->shaders.clip_prog, NULL);
   crocus_bind_variant(ice, &ice->shaders.sf_prog, NULL);
   crocus_bind_variant(ice, &ice->shaders.ff_gs_prog, NULL);
   crocus_bind_variant(ice, &ice->shaders.last_vue_shader, NULL);
   crocus_release_pending_variants(ice);
   util_dynarray_fini(&ice->shaders.pending_release);

   hash_table_foreach(ice->shaders.cache, entry) {
      struct crocus_compiled_shader *shader = entry->data;
      _mesa_hash_table_remove(ice->shaders.cache, entry);
      crocus_shader_variant_reference(ice, &shader, NULL);
   }

   if (ice->shaders.cache_bo) {
      crocus_bo_unmap(ice->shaders.cache_bo);
      crocus_bo_unreference(ice->shaders.cache_bo);
      ice->shaders.cache_bo_map = NULL;
      ice->shaders.cache_bo = NULL;
   }

   ralloc_free(ice->shaders.cache);
   ralloc_free(ice->shaders.slots);
}

static const char *
cache_name(enum crocus_program_cache_id cache_id)
{
   if (cache_id == CROCUS_CACHE_BLORP)
      return "BLORP";

   if (cache_id == CROCUS_CACHE_SF)
      return "SF";

   if (cache_id == CROCUS_CACHE_CLIP)
      return "CLIP";

   if (cache_id == CROCUS_CACHE_FF_GS)
      return "FF_GS";

   return _mesa_shader_stage_to_string(cache_id);
}

void
crocus_print_program_cache(struct crocus_context *ice)
{
   struct crocus_screen *screen = (struct crocus_screen *)ice->ctx.screen;
   const struct elk_isa_info *isa = &screen->compiler->isa;

   hash_table_foreach(ice->shaders.cache, entry) {
      const struct keybox *keybox = entry->key;
      struct crocus_compiled_shader *shader = entry->data;
      fprintf(stderr, "%s:\n", cache_name(keybox->cache_id));
      elk_disassemble(isa, shader->slot->data, 0,
                      shader->prog_data->program_size, NULL, stderr);
   }
}
