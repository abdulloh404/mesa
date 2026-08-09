/*
 * Copyright © 2026 Gyeyoung Baek <gye976@gmail.com>
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_SPARSE_H
#define PVR_SPARSE_H

#include <vulkan/vulkan.h>

struct vk_queue;
struct vk_queue_submit;

VkResult pvr_sparse_queue_bind(struct vk_queue *vk_queue,
                               struct vk_queue_submit *submit);

#endif /* PVR_SPARSE_H */
