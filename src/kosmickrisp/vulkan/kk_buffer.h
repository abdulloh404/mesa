/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_BUFFER_H
#define KK_BUFFER_H 1

#include "kk_device_memory.h"
#include "kk_private.h"

#include "kosmickrisp/bridge/mtl_types.h"

#include "util/rb_tree.h"

#include "vk_buffer.h"

struct kk_buffer {
   struct vk_buffer vk;
   mtl_buffer *mtl_handle;
   /* Offset of vk.device_address inside mtl_handle. Zero for buffers bound to
    * device memory, non-zero when mtl_handle is a pool buffer the VkBuffer is
    * only a sub-allocation of (vk_meta bind-map buffers). */
   uint64_t mtl_handle_offset;
   struct u64interval_node interval_node; // BDA -> kk_buffer

   /* Set once an acceleration structure has been serialized into this buffer.
    * Those map entries are keyed on a device address this buffer owns, so
    * they have to be dropped before the address can be handed to a different
    * allocation. */
   bool holds_serialized_as;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(kk_buffer, vk.base, VkBuffer,
                               VK_OBJECT_TYPE_BUFFER)

static inline struct kk_addr_range
kk_buffer_addr_range(const struct kk_buffer *buffer, uint64_t offset,
                     uint64_t range)
{
   if (buffer == NULL)
      return (struct kk_addr_range){.range = 0};

   return (struct kk_addr_range){
      .addr = vk_buffer_address(&buffer->vk, offset),
      .range = vk_buffer_range(&buffer->vk, offset, range),
   };
}

static inline mtl_resource *
kk_buffer_to_mtl_resource(const struct kk_buffer *buffer)
{
   if (buffer != NULL) {
      return (mtl_resource *)buffer->mtl_handle;
   }
   return NULL;
}

struct kk_buffer *
kk_buffer_get_buffer_from_device_address_no_lock(struct kk_device *dev,
                                                 VkDeviceAddress address);

void kk_buffer_add_to_addr_tree(struct kk_device *dev,
                                struct kk_buffer *buffer);

#endif // KK_BUFFER_H
