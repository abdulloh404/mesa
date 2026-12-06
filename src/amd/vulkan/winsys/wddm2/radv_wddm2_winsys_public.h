/*
 * Copyright © 2020 Valve Corporation
 *
 * based on amdgpu winsys.
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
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

#ifndef RADV_WDDM2_WINSYS_PUBLIC_H
#define RADV_WDDM2_WINSYS_PUBLIC_H

#include <stdbool.h>
#include <vulkan/vulkan_core.h>

struct radeon_info;
struct radeon_winsys;
struct vk_dx_adapter_info;
struct wsi_device;

struct radv_wddm2_winsys_options {
   /* Debugging */
   bool debug_all_bos;
   bool debug_log_bos;
   bool dump_ibs;
   bool dump_bo_history;
};

/* Queries the GPU info of a WDDM2 adapter without creating a winsys. Returns
 * VK_ERROR_INCOMPATIBLE_DRIVER for adapters RADV can't drive, and with verbose, prints why.
 */
VkResult radv_wddm2_winsys_query_info(const struct vk_dx_adapter_info *adapter_info, bool cache_compat, bool verbose,
                                      struct radeon_info *info);

/* Creates the winsys from the GPU info radv_wddm2_winsys_query_info() returned. */
VkResult radv_wddm2_winsys_create(const struct vk_dx_adapter_info *adapter_info, const struct radeon_info *info,
                                  const struct radv_wddm2_winsys_options *options, struct radeon_winsys **winsys);

/* Installs the Win32 WSI callbacks (D3D12 device/queue for DXGI swapchains). */
void radv_wddm2_wsi_init(struct wsi_device *wsi);

/* What VK_EXT_memory_budget is computed from: the memory RADV allocated on the adapter in this
 * process, and the process' usage and budget the OS reports for video memory (local) and system
 * memory (non-local).
 */
struct radv_wddm2_heap_info {
   uint64_t allocated_vram;
   uint64_t allocated_vram_vis;
   uint64_t allocated_gtt;
   uint64_t local_usage;
   uint64_t local_budget;
   uint64_t non_local_usage;
   uint64_t non_local_budget;
};

VkResult radv_wddm2_winsys_query_heap_info(const struct vk_dx_adapter_info *adapter_info,
                                           struct radv_wddm2_heap_info *heap_info);

#endif /* RADV_WDDM2_WINSYS_PUBLIC_H */
