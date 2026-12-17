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

#include "vk_dxcore.h"
#ifndef _WIN32
#include <wsl/winadapter.h>
#endif

#include <directx/dxcore.h>
#include <dxguids/dxguids.h>

#include "util/u_dl.h"
#include "util/log.h"

#include <string.h>

static_assert(sizeof(LUID) == VK_LUID_SIZE);

static VkResult
visit_dxcore_adapter(IDXCoreAdapter *adapter, vk_dx_adapter_cb func,
                     void *user_data)
{
   struct vk_dx_adapter_info info = {};
   DXCoreHardwareID hardware_id;
   LUID adapter_luid;
   bool is_hardware;

   if (FAILED(adapter->GetProperty(DXCoreAdapterProperty::InstanceLuid, &adapter_luid)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::HardwareID, &hardware_id)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::DedicatedAdapterMemory, &info.dedicated_video_memory)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::SharedSystemMemory, &info.shared_system_memory)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::DedicatedSystemMemory, &info.dedicated_system_memory)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::IsHardware, &is_hardware)) ||
       FAILED(adapter->GetProperty(DXCoreAdapterProperty::DriverDescription, sizeof(info.description), info.description))) {
      mesa_loge("Failed to retrieve DXCore adapter properties\n");
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   memcpy(info.adapter_luid, &adapter_luid, sizeof(info.adapter_luid));
   info.vendor_id = hardware_id.vendorID;
   info.device_id = hardware_id.deviceID;
   info.subsys_id = hardware_id.subSysID;
   info.revision = hardware_id.revision;
   info.is_warp = !is_hardware;

   return func(&info, adapter, user_data);
}

static IDXCoreAdapterFactory *
vk_dxcore_get_factory(util_dl_library **dxcore)
{
   IDXCoreAdapterFactory *factory;

   if (!*dxcore)
      *dxcore = util_dl_open(UTIL_DL_PREFIX "dxcore" UTIL_DL_EXT);
   if (!*dxcore)
      return nullptr;

   using PFNDXCoreCreateAdapterFactory = HRESULT (APIENTRY*)(REFIID, void **);
   PFNDXCoreCreateAdapterFactory create_func = (PFNDXCoreCreateAdapterFactory)util_dl_get_proc_address(*dxcore, "DXCoreCreateAdapterFactory");
   if (!create_func) {
      mesa_loge("Failed to load DXCoreCreateAdapterFactory\n");
      return nullptr;
   }

   if (FAILED(create_func(IID_PPV_ARGS(&factory))))
      return nullptr;

   return factory;
}

VkResult
vk_dxcore_find_adapter(const uint8_t adapter_luid[VK_LUID_SIZE], vk_dx_adapter_cb func,
                       void *user_data, util_dl_library **dxcore)
{
   IDXCoreAdapterFactory *factory = vk_dxcore_get_factory(dxcore);
   if (!factory)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   LUID luid;
   memcpy(&luid, adapter_luid, sizeof(luid));
   IDXCoreAdapter *adapter;
   HRESULT hr = factory->GetAdapterByLuid(luid, IID_PPV_ARGS(&adapter));
   factory->Release();

   if (hr == E_INVALIDARG)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   if (FAILED(hr)) {
      mesa_loge("Failed to get DXCore adapter by LUID: %#x\n", (unsigned)hr);
      return hr == E_OUTOFMEMORY ? VK_ERROR_OUT_OF_HOST_MEMORY :
                                  VK_ERROR_INITIALIZATION_FAILED;
   }

   VkResult result = VK_SUCCESS;
   if (adapter->IsAttributeSupported(DXCORE_ADAPTER_ATTRIBUTE_D3D12_GRAPHICS))
      result = visit_dxcore_adapter(adapter, func, user_data);
   adapter->Release();
   return result;
}

VkResult
vk_dxcore_adapter_foreach(vk_dx_adapter_cb func, void *user_data,
                          util_dl_library **dxcore)
{
   IDXCoreAdapterFactory *factory = vk_dxcore_get_factory(dxcore);
   if (!factory)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   VkResult result = VK_SUCCESS;
   IDXCoreAdapterList *list;
   if (FAILED(factory->CreateAdapterList(1, &DXCORE_ADAPTER_ATTRIBUTE_D3D12_GRAPHICS, IID_PPV_ARGS(&list)))) {
      factory->Release();
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   uint32_t adapter_count = list->GetAdapterCount();
   for (uint32_t i = 0; i < adapter_count; ++i) {
      IDXCoreAdapter *adapter;

      if (FAILED(list->GetAdapter(i, IID_PPV_ARGS(&adapter)))) {
         mesa_loge("Failed to get DXCore adapter %i\n", i);
         result = VK_ERROR_INITIALIZATION_FAILED;
         break;
      }

      result = visit_dxcore_adapter(adapter, func, user_data);
      adapter->Release();

      if (result != VK_SUCCESS)
         break;
   }

   list->Release();
   factory->Release();

   return result;
}
