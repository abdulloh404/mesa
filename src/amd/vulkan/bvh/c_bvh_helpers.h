/*
 * Copyright © 2022 Konstantin Seurer
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef BVH_BUILD_HELPERS_H
#define BVH_BUILD_HELPERS_H

#include "vk_bvh_helpers_c.h"

uint32_t
id_to_offset(uint32_t id)
{
   return (id & (~7u)) << 3;
}

uint32_t
id_to_type(uint32_t id)
{
   return id & 7u;
}

uint32_t
pack_node_id(uint32_t offset, uint32_t type)
{
   return (offset >> 3) | type;
}

uint32_t
align(uint32_t value, uint32_t alignment)
{
   return (value + alignment - 1) & ~(alignment - 1);
}

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_BVH8) != 0)
#define RADV_TEST_BUILD_FLAG_BVH8 ((spec_constants.build_flags & RADV_BUILD_FLAG_BVH8) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_UPDATE_IN_PLACE) != 0)
#define RADV_TEST_BUILD_FLAG_UPDATE_IN_PLACE ((spec_constants.build_flags & RADV_BUILD_FLAG_UPDATE_IN_PLACE) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_NO_INFS) != 0)
#define RADV_TEST_BUILD_FLAG_NO_INFS ((spec_constants.build_flags & RADV_BUILD_FLAG_NO_INFS) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_WRITE_LEAF_NODE_OFFSETS) != 0)
#define RADV_TEST_BUILD_FLAG_WRITE_LEAF_NODE_OFFSETS                                                                   \
   ((spec_constants.build_flags & RADV_BUILD_FLAG_WRITE_LEAF_NODE_OFFSETS) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY) != 0)
#define RADV_TEST_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY                                                                    \
   ((spec_constants.build_flags & RADV_BUILD_FLAG_UPDATE_SINGLE_GEOMETRY) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_PAIR_COMPRESS_TRIANGLES) != 0)
#define RADV_TEST_BUILD_FLAG_PAIR_COMPRESS_TRIANGLES                                                                   \
   ((spec_constants.build_flags & RADV_BUILD_FLAG_PAIR_COMPRESS_TRIANGLES) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES) != 0)
#define RADV_TEST_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES                                                                  \
   ((spec_constants.build_flags & RADV_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES_RETRY) != 0)
#define RADV_TEST_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES_RETRY                                                            \
   ((spec_constants.build_flags & RADV_BUILD_FLAG_BATCH_COMPRESS_TRIANGLES_RETRY) != 0)
#endif

#if ((VK_USED_BUILD_FLAGS & RADV_BUILD_FLAG_USE_BOX16) != 0)
#define RADV_TEST_BUILD_FLAG_USE_BOX16 ((spec_constants.build_flags & RADV_BUILD_FLAG_USE_BOX16) != 0)
#endif

#endif /* BUILD_HELPERS_H */
