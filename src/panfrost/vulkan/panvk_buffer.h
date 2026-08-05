/*
 * Copyright © 2021 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#ifndef PANVK_BUFFER_H
#define PANVK_BUFFER_H

#include <stdint.h>

#include "vk_buffer.h"
#include "panvk_device_memory.h"

struct panvk_priv_bo;

struct panvk_buffer {
   struct vk_buffer vk;

   /* Memory binding info, saved for CPU-side access to buffer contents
    * (e.g. reading index buffer for XFB primitive restart handling).
    */
   struct panvk_device_memory *mem;
   VkDeviceSize mem_offset;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(panvk_buffer, vk.base, VkBuffer,
                               VK_OBJECT_TYPE_BUFFER)

/* Get a CPU pointer to buffer contents at the given offset.
 * Returns NULL if the buffer is not host-visible/mapped.
 */
static inline void *
panvk_buffer_host_ptr(const struct panvk_buffer *buffer, uint64_t offset)
{
   if (!buffer->mem || !buffer->mem->addr.host)
      return NULL;

   return (uint8_t *)buffer->mem->addr.host + buffer->mem_offset + offset;
}

static inline uint64_t
panvk_buffer_gpu_ptr(const struct panvk_buffer *buffer, uint64_t offset)
{
   if (!buffer->vk.device_address)
      return 0;

   return vk_buffer_address(&buffer->vk, offset);
}

static inline uint64_t
panvk_buffer_range(const struct panvk_buffer *buffer, uint64_t offset,
                   uint64_t range)
{
   if (!buffer->vk.device_address)
      return 0;

   return vk_buffer_range(&buffer->vk, offset, range);
}

#endif
