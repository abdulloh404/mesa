/* Copyright © 2025 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "anv_private.h"

/* The spec requires that we expose a host-visible, coherent memory type, but
 * Atom GPUs don't share LLC. Thus we offer two memory types to give the
 * application a choice between cached, but not coherent and coherent but
 * uncached (WC though).
 */
static const struct anv_memory_types anv_memory_types_uma_no_llc = {
   .types = {
      /* main types */
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED,
      },
      /* descriptor buffers */
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 5,
   .need_flush   = true,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1),
   .host_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1),
   .descriptors  = BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .protected    = BITFIELD_BIT(4),
};

/* Big core GPUs share LLC with the CPU and thus one memory type can be both
 * cached and coherent at the same time.
 *
 * But some game engines can't handle single type well
 * https://gitlab.freedesktop.org/mesa/mesa/-/issues/7360#note_1719438
 *
 * The second memory type w/out HOST_CACHED_BIT will get write-combining. See
 * anv_AllocateMemory()).
 *
 * The Intel Vulkan driver for Windows also advertises these memory types.
 */
static const struct anv_memory_types anv_memory_types_uma_llc = {
   .types = {
      /* main types */
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT,
      },
      /* descriptor buffers */
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 6,
   .need_flush   = false,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .host_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .descriptors  = BITFIELD_BIT(3) | BITFIELD_BIT(4),
   .protected    = BITFIELD_BIT(5),
};

/* Some games (e.g., Total War: WARHAMMER III) sometimes seem to expect to
 * find memory types both with and without
 * VK_MEMORY_TYPE_PROPERTY_DEVICE_LOCAL_BIT. So here we duplicate all our
 * memory types just to make these games happy. This behavior is not
 * spec-compliant as we still only have one heap that is now inconsistent with
 * some of the memory types, but the game doesn't seem to care about it.
 */
static const struct anv_memory_types anv_memory_types_uma_no_llc_fake_vram = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED,
      },
      /* descriptor buffers */
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [6] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 7,
   .need_flush   = true,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .host_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .descriptors  = BITFIELD_BIT(3) | BITFIELD_BIT(4) | BITFIELD_BIT(5),
   .protected    = BITFIELD_BIT(6),
};

static const struct anv_memory_types anv_memory_types_uma_llc_fake_vram = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT,
      },
      /* descriptor buffers */
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 6,
   .need_flush   = false,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .host_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .descriptors  = BITFIELD_BIT(3) | BITFIELD_BIT(4),
   .protected    = BITFIELD_BIT(5),
};

/*
 */
static const struct anv_memory_types anv_memory_types_discrete_rebar = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_LOCAL_MEM_CPU_VISIBLE,
      },
      /* descriptor buffers */
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_NO_LOCAL_MEM |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [6] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 7,
   .need_flush   = false,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .host_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .descriptors  = BITFIELD_BIT(3) | BITFIELD_BIT(4) | BITFIELD_BIT(5),
   .protected    = BITFIELD_BIT(6),
};

/*
 */
static const struct anv_memory_types anv_memory_types_discrete_norebar = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_LOCAL_MEM_CPU_VISIBLE |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 2,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT |
                        ANV_BO_ALLOC_LOCAL_MEM_CPU_VISIBLE,
      },
      /* descriptor buffers */
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_LOCAL_MEM_CPU_VISIBLE |
                        ANV_BO_ALLOC_NO_LOCAL_MEM |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 2,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED_COHERENT |
                        ANV_BO_ALLOC_LOCAL_MEM_CPU_VISIBLE |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [6] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count        = 7,
   .need_flush   = false,
   .images       = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .host_images  =                   BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .buffers      = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2),
   .descriptors  = BITFIELD_BIT(3) | BITFIELD_BIT(4) | BITFIELD_BIT(5),
   .protected    = BITFIELD_BIT(6),
};

/*
 */
static const struct anv_memory_types anv_memory_types_discrete_xe2_rebar = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_COMPRESSED,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT,
      },
      /* descriptor buffers */
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_NO_LOCAL_MEM |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [6] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT,
      },
      /* protected */
      [7] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count              = 8,
   .need_flush         = false,
   .compressed_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .images             = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .host_images        = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .compressed_buffers = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .buffers            = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .descriptors        = BITFIELD_BIT(4) | BITFIELD_BIT(5) | BITFIELD_BIT(6),
   .protected          = BITFIELD_BIT(7),
};

static const struct anv_memory_types anv_memory_types_discrete_xe2_norebar = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_COMPRESSED,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 2,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      /* descriptor buffers */
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [5] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_NO_LOCAL_MEM |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      [6] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 2,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_NO_LOCAL_MEM |
                        ANV_BO_ALLOC_DYNAMIC_VISIBLE_POOL,
      },
      /* protected */
      [7] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count              = 8,
   .need_flush         = false,
   .compressed_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .images             = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .host_images        = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .compressed_buffers = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .buffers            = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .descriptors        = BITFIELD_BIT(4) | BITFIELD_BIT(5) | BITFIELD_BIT(6),
   .protected          = BITFIELD_BIT(7),
};

static const struct anv_memory_types anv_memory_types_efficient64bit = {
   .types = {
      [0] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_COMPRESSED,
      },
      [1] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
         .heapIndex = 0,
         .alloc_flags = 0,
      },
      [2] = {
         .propertyFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 1,
         .alloc_flags = ANV_BO_ALLOC_HOST_COHERENT |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      [3] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                          VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_HOST_CACHED_BIT,
         .heapIndex = 2,
         .alloc_flags = ANV_BO_ALLOC_HOST_CACHED |
                        ANV_BO_ALLOC_NO_LOCAL_MEM,
      },
      /* protected */
      [4] = {
         .propertyFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT |
                          VK_MEMORY_PROPERTY_PROTECTED_BIT,
         .heapIndex = 0,
         .alloc_flags = ANV_BO_ALLOC_PROTECTED,
      },
   },
   .count              = 8,
   .need_flush         = false,
   .compressed_images  = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .images             = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .host_images        = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .compressed_buffers = BITFIELD_BIT(0) | BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .buffers            = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .descriptors        = BITFIELD_BIT(1) | BITFIELD_BIT(2) | BITFIELD_BIT(3),
   .protected          = BITFIELD_BIT(4),
};

void
anv_physical_device_init_memory_types(struct anv_physical_device *device)
{
   struct anv_memory_types types = {};

   if (device->uses_efficient_64bit) {
      types = anv_memory_types_efficient64bit;
   } else if (anv_physical_device_has_vram(device)) {
      if (device->vram_non_mappable.size > 0) {
         types = device->info.ver >= 20 ?
            anv_memory_types_discrete_xe2_norebar :
            anv_memory_types_discrete_norebar;
      } else {
         types = device->info.ver >= 20 ?
            anv_memory_types_discrete_xe2_rebar :
            anv_memory_types_discrete_rebar;
      }
   } else if (device->info.has_llc) {
      if (device->drirc.debug.fake_nonlocal_mem)
         types = anv_memory_types_uma_llc_fake_vram;
      else
         types = anv_memory_types_uma_llc;
   } else {
      if (device->drirc.debug.fake_nonlocal_mem)
         types = anv_memory_types_uma_no_llc_fake_vram;
      else
         types = anv_memory_types_uma_no_llc;
   }

   if (!device->has_protected_contexts) {
      types.protected = 0;
      types.count--;
   }

   device->memory_types = types;

   UNUSED const uint32_t all_memory_types =
      BITFIELD_MASK(device->memory_types.count);
   assert((device->memory_types.compressed_images & all_memory_types) ==
          device->memory_types.compressed_images);
   assert((device->memory_types.images & all_memory_types) ==
          device->memory_types.images);
   assert((device->memory_types.buffers & all_memory_types) ==
          device->memory_types.buffers);
   assert((device->memory_types.descriptors & all_memory_types) ==
          device->memory_types.descriptors);
   assert((device->memory_types.protected & all_memory_types) ==
          device->memory_types.protected);
}
