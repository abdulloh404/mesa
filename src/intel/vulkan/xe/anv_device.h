/*
 * Copyright © 2023 Intel Corporation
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

#pragma once

#include <stdbool.h>

#include "vulkan/vulkan_core.h"
#include "vk_device.h"

#include "common/intel_pagefault.h"

struct anv_device;
struct anv_physical_device;
struct anv_queue;
struct anv_cmd_buffer;

bool anv_xe_device_destroy_vm(struct anv_device *device);
VkResult anv_xe_device_setup_vm(struct anv_device *device);
VkResult anv_xe_device_check_status(struct vk_device *vk_device);
struct intel_pagefault_buffer *
anv_xe_device_alloc_get_vm_faults(struct anv_device *device);
VkResult
anv_xe_physical_device_get_parameters(struct anv_physical_device *device);
VkResult
anv_xe_physical_device_init_memory_types(struct anv_physical_device *device);

/**
 * Capture a snapshot of the BOs from a submission so they can
 * be decoded if the queue is later found to be banned by the KMD.
 * Called from xe_queue_exec_locked() after a successful exec ioctl.
 */
void
anv_xe_snapshot_submit(struct anv_queue *queue,
                       uint32_t cmd_buffer_count,
                       struct anv_cmd_buffer **cmd_buffers);

bool anv_xe_init_address_binding_tracker(struct anv_device *device);
void anv_xe_finish_address_binding_tracker(struct anv_device *device);
