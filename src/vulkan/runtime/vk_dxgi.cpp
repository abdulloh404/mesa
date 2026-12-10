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

#include "vk_dx_adapter.h"

#include <windows.h>
#include <dxgi1_4.h>

#include "util/u_dl.h"

VkResult
vk_dxgi_adapter_foreach(vk_dx_adapter_cb func, void *user_data)
{
   IDXGIFactory4 *factory;
   IDXGIAdapter1 *adapter;
   VkResult result = VK_SUCCESS;

   util_dl_library *dxgi = util_dl_open(UTIL_DL_PREFIX "dxgi" UTIL_DL_EXT);
   if (!dxgi)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   auto create_func = (decltype(&CreateDXGIFactory2))
      util_dl_get_proc_address(dxgi, "CreateDXGIFactory2");
   if (!create_func || FAILED(create_func(0, IID_PPV_ARGS(&factory)))) {
      util_dl_close(dxgi);
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, &adapter)); ++i) {
      DXGI_ADAPTER_DESC1 dxgi_desc;
      adapter->GetDesc1(&dxgi_desc);

      struct vk_dx_adapter_info info = {};
      info.adapter_luid = dxgi_desc.AdapterLuid;
      info.vendor_id = dxgi_desc.VendorId;
      info.device_id = dxgi_desc.DeviceId;
      info.subsys_id = dxgi_desc.SubSysId;
      info.revision = dxgi_desc.Revision;
      info.shared_system_memory = dxgi_desc.SharedSystemMemory;
      info.dedicated_system_memory = dxgi_desc.DedicatedSystemMemory;
      info.dedicated_video_memory = dxgi_desc.DedicatedVideoMemory;
      info.is_warp = (dxgi_desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
      WideCharToMultiByte(CP_ACP, 0, dxgi_desc.Description,
                          ARRAYSIZE(dxgi_desc.Description),
                          info.description, sizeof(info.description), NULL, NULL);

      result = func(&info, adapter, user_data);
      adapter->Release();

      if (result == VK_ERROR_INCOMPATIBLE_DRIVER)
         result = VK_SUCCESS;
      if (result != VK_SUCCESS)
         break;
   }

   factory->Release();
   return result;
}
