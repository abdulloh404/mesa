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

#include "vk_dxgi.h"

#include <windows.h>
#include <dxgi1_4.h>

#include "util/log.h"

#include <string.h>

static_assert(sizeof(LUID) == VK_LUID_SIZE);

static HMODULE
load_system_dll(const WCHAR *name)
{
   WCHAR path[MAX_PATH];
   UINT len = GetSystemDirectoryW(path, ARRAYSIZE(path));
   if (len == 0 || len >= ARRAYSIZE(path) ||
       wcslen(name) + 2 > ARRAYSIZE(path) - len)
      return NULL;
   path[len] = L'\\';
   wcscpy(path + len + 1, name);
   return LoadLibraryExW(path, NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
}


IDXGIFactory4 *
vk_dxgi_get_factory(bool debug)
{
   static HMODULE dxgi_mod = load_system_dll(L"dxgi.dll");
   if (!dxgi_mod)
      return NULL;

   typedef HRESULT(WINAPI *PFN_CREATE_DXGI_FACTORY2)(UINT flags, REFIID riid, void **ppFactory);
   PFN_CREATE_DXGI_FACTORY2 CreateDXGIFactory2;

   CreateDXGIFactory2 = (PFN_CREATE_DXGI_FACTORY2)GetProcAddress(dxgi_mod, "CreateDXGIFactory2");
   if (!CreateDXGIFactory2)
      return NULL;

   UINT flags = 0;
   if (debug)
      flags |= DXGI_CREATE_FACTORY_DEBUG;

   IDXGIFactory4 *factory;
   HRESULT hr = CreateDXGIFactory2(flags, IID_PPV_ARGS(&factory));
   if (FAILED(hr))
      return NULL;

   return factory;
}


static VkResult
visit_dxgi_adapter(IDXGIAdapter1 *adapter, vk_dx_adapter_cb func,
                   void *user_data)
{
   DXGI_ADAPTER_DESC1 dxgi_desc;
   if (FAILED(adapter->GetDesc1(&dxgi_desc))) {
      mesa_loge("Failed to retrieve DXGI adapter properties\n");
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   struct vk_dx_adapter_info info = {};
   memcpy(info.adapter_luid, &dxgi_desc.AdapterLuid, sizeof(info.adapter_luid));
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

   return func(&info, (void *)adapter, user_data);
}

VkResult
vk_dxgi_find_adapter(const uint8_t adapter_luid[VK_LUID_SIZE], vk_dx_adapter_cb func,
                     void *user_data)
{
   IDXGIFactory4 *factory = vk_dxgi_get_factory(false);
   if (!factory)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   LUID luid;
   memcpy(&luid, adapter_luid, sizeof(luid));
   IDXGIAdapter1 *adapter;
   HRESULT hr = factory->EnumAdapterByLuid(luid, IID_PPV_ARGS(&adapter));
   factory->Release();
   if (hr == DXGI_ERROR_NOT_FOUND)
      return VK_SUCCESS;
   if (FAILED(hr)) {
      mesa_loge("Failed to get DXGI adapter by LUID: %#x\n", (unsigned)hr);
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   VkResult result = visit_dxgi_adapter(adapter, func, user_data);
   adapter->Release();
   return result;
}

VkResult
vk_dxgi_adapter_foreach(vk_dx_adapter_cb func, void *user_data)
{
   IDXGIFactory4 *factory = vk_dxgi_get_factory(false);
   if (!factory)
      return VK_ERROR_INCOMPATIBLE_DRIVER;

   VkResult result = VK_SUCCESS;
   for (UINT i = 0;; ++i) {
      IDXGIAdapter1 *adapter = NULL;
      HRESULT hr = factory->EnumAdapters1(i, &adapter);
      if (hr == DXGI_ERROR_NOT_FOUND)
         break;
      if (FAILED(hr)) {
         mesa_loge("Failed to enumerate DXGI adapter: %#x\n", (unsigned)hr);
         result = VK_ERROR_INITIALIZATION_FAILED;
         break;
      }
      result = visit_dxgi_adapter(adapter, func, user_data);
      adapter->Release();

      if (result != VK_SUCCESS)
         break;
   }

   factory->Release();
   return result;
}
