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

#include "util/u_dynarray.h"

#include "vk_device.h"
#include "vk_meta.h"
#include "vk_queue.h"

struct kk_bo;
struct kk_physical_device;
struct vk_pipeline_cache;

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
   enum mtl_sampler_reduction_mode reduction_mode;

   enum mtl_compare_function compare_func;
   float lod_bias;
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

   bool has_queue;
   struct kk_queue queue;

   struct vk_meta_device meta;

   /* Geomtry heap */
   struct kk_bo *heap;
   util_once_flag heap_init_once;

   bool gpu_capture_active;

   /* Indirect-count draws run from indirect command buffers (ICBs) that a
    * rasterizer-disabled vertex shader fills inside the render pass, see
    * kk_draw_icb() */
   struct {
      bool enabled;
      mtl_render_pipeline_state *gen_vs;

      /** Protects the members below */
      simple_mtx_t lock;

      /** mtl_indirect_command_buffer *, those no command buffer holds */
      struct util_dynarray free;

      /** Length of the start of the list that was not used lately */
      uint32_t num_unused;

      /** Command buffers reset or destroyed since the last release */
      uint32_t num_returns;
   } icb;
};

/* All ICBs have the same size, so any command buffer can reuse any of them.
 * Draws share them, and larger draws use several. A command takes about 750
 * bytes and 0.3 us to create on Apple M5 Pro, so this is 3 MB and 1.3 ms. */
#define KK_ICB_NUM_COMMANDS 4096u

/* Creating ICBs is slow, so free ones are kept. Those that stayed free while
 * this many command buffers were reset or destroyed are released. */
#define KK_ICB_RELEASE_INTERVAL 1024u

/* Arguments of the ICB generator, which fills the commands of one ICB for
 * num_draws draws starting at first_draw.  The layout must match
 * kk_icb_gen_args_msl in kk_device_lib.c, which nothing checks. */
struct kk_icb_gen_args {
   uint64_t icb_id;          /* MTLResourceID of the ICB */
   uint64_t count_addr;      /* draw count */
   uint64_t indirect_addr;   /* indirect draw commands */
   uint64_t range_addr;      /* MTLIndirectCommandBufferExecutionRange out */
   uint64_t index_addr;      /* index buffer, or 0 if not indexed */
   uint64_t root_addr;       /* root argument table */
   uint64_t sampler_addr;    /* sampler argument table */
   uint64_t per_draw_static; /* per-draw data if it doesn't vary by draw */
   uint64_t per_draw_out;    /* per-draw data array, one per draw */
   uint64_t per_draw_tmpl;   /* per-draw data the array is built from */
   uint64_t cond_addr;       /* conditional rendering predicate, or 0 */
   uint32_t max_draws;
   uint32_t in_stride_el;     /* indirect command stride in uint32s */
   uint32_t index_el_size_B;  /* 2, 4, or 0 if not indexed */
   uint32_t prim_type;        /* MTLPrimitiveType */
   uint32_t per_draw_size_el; /* per-draw data size in uint32s, or 0 */
   uint32_t cond_inverted;
   uint32_t first_draw;
   uint32_t num_draws;
   uint32_t first_command; /* ICB command of first_draw */
   uint32_t pad;
};

static_assert(sizeof(struct kk_icb_gen_args) == 128,
              "kk_icb_gen_args must match kk_icb_gen_args_msl");
static_assert(offsetof(struct kk_icb_gen_args, max_draws) == 88,
              "kk_icb_gen_args must match kk_icb_gen_args_msl");

VK_DEFINE_HANDLE_CASTS(kk_device, vk.base, VkDevice, VK_OBJECT_TYPE_DEVICE)

static inline struct kk_physical_device *
kk_device_physical(const struct kk_device *dev)
{
   return (struct kk_physical_device *)dev->vk.physical;
}

/* Returns a free ICB or a new one, or NULL if Metal can't create it */
mtl_indirect_command_buffer *kk_device_get_icb(struct kk_device *dev);

/* Takes back the ICBs of a command buffer that is reset or destroyed, and
 * clears the array. To be called for command buffers without ICBs too. */
void kk_device_return_icbs(struct kk_device *dev, struct util_dynarray *icbs);

void kk_device_release_free_icbs(struct kk_device *dev);

VkResult kk_device_init_meta(struct kk_device *dev);
void kk_device_finish_meta(struct kk_device *dev);
VkResult kk_device_init_lib(struct kk_device *dev);
void kk_device_finish_lib(struct kk_device *dev);
void kk_device_add_heap_to_residency_set(struct kk_device *dev, mtl_heap *heap);
void kk_device_remove_heap_from_residency_set(struct kk_device *dev,
                                              mtl_heap *heap);
void kk_device_add_buffer_to_residency_set(struct kk_device *dev,
                                           mtl_buffer *buffer);
void kk_device_remove_buffer_from_residency_set(struct kk_device *dev,
                                                mtl_buffer *buffer);
void kk_device_make_resources_resident(struct kk_device *dev);

enum mtl_stages kk_enabled_stages(struct kk_device *dev);

/* Required to create a sampler */
mtl_sampler *kk_sampler_create(struct kk_device *dev,
                               const struct mtl_sampler_packed *packed);
VkResult kk_sampler_heap_add(struct kk_device *dev,
                             struct mtl_sampler_packed desc,
                             struct kk_rc_sampler **out);
void kk_sampler_heap_remove(struct kk_device *dev, struct kk_rc_sampler *rc);

#endif // KK_DEVICE_H
