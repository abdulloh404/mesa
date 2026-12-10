/*
 * Copyright © Microsoft Corporation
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#ifndef VK_DX_ADAPTER_H
#define VK_DX_ADAPTER_H

#include <vulkan/vulkan_core.h>

#include <wsl/winadapter.h>

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct vk_dx_adapter_info {
   uint32_t vendor_id;
   uint32_t device_id;
   uint32_t subsys_id;
   uint32_t revision;
   uint64_t shared_system_memory;
   uint64_t dedicated_system_memory;
   uint64_t dedicated_video_memory;
   LUID adapter_luid;
   bool is_warp;
   char description[128];
};

typedef VkResult (*vk_dx_adapter_cb)(const struct vk_dx_adapter_info *info,
                                     IUnknown *adapter, void *user_data);

/* Calls func for each DXCore or DXGI adapter, skipping those for which it
 * returns VK_ERROR_INCOMPATIBLE_DRIVER and returning any other error.
 * Returns VK_ERROR_INCOMPATIBLE_DRIVER if DXCore or DXGI is unavailable.
 */
VkResult vk_dxcore_adapter_foreach(vk_dx_adapter_cb func, void *user_data);

#ifdef _WIN32
VkResult vk_dxgi_adapter_foreach(vk_dx_adapter_cb func, void *user_data);
#endif

#ifdef __cplusplus
}
#endif

#endif /* VK_DX_ADAPTER_H */
