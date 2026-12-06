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

#ifndef VK_DXGI_H
#define VK_DXGI_H

#include "vk_dx_adapter_info.h"

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef VkResult (*vk_dxgi_adapter_cb)(const struct vk_dx_adapter_info *info,
                                       IUnknown *adapter, void *user_data);

/* Calls func for each DXGI adapter.  Adapters for which func returns
 * VK_ERROR_INCOMPATIBLE_DRIVER are skipped, any other error stops the
 * enumeration and is returned.  Returns VK_ERROR_INCOMPATIBLE_DRIVER if DXGI
 * is unavailable.
 */
VkResult vk_dxgi_adapter_foreach(vk_dxgi_adapter_cb func, void *user_data);

/* Returns a new ID3D12Device for the adapter with the given LUID, or NULL. */
void *vk_dxgi_create_d3d12_device(LUID adapter_luid);

#ifdef __cplusplus
}
#endif

#endif /* VK_DXGI_H */
