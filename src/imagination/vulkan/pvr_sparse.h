/*
 * Copyright © 2026 Gyeyoung Baek <gye976@gmail.com>
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SPARSE_H
#define PVR_SPARSE_H

#include <stdbool.h>
#include <vulkan/vulkan.h>

#include "pvr_types.h"

struct pvr_device;
struct pvr_physical_device;
struct pvr_winsys_vma;
struct vk_queue;
struct vk_queue_submit;

bool pvr_sparse_image_format_supported(
   const struct pvr_physical_device *pdevice,
   const VkPhysicalDeviceImageFormatInfo2 *info);

VkResult pvr_sparse_vma_reserve(struct pvr_device *device,
                                VkDeviceSize size,
                                VkDeviceSize alignment,
                                bool residency,
                                struct pvr_winsys_vma **const vma_out,
                                pvr_dev_addr_t *const dev_addr_out);
void pvr_sparse_vma_free(struct pvr_device *device,
                         struct pvr_winsys_vma *vma);

VkResult pvr_sparse_queue_bind(struct vk_queue *vk_queue,
                               struct vk_queue_submit *submit);

#endif /* PVR_SPARSE_H */
