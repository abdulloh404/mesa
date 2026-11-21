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
#include "util/u_string.h"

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

VkResult
vk_dxgi_adapter_foreach(vk_dx_adapter_cb func, void *user_data)
{
   IDXGIFactory4 *factory = vk_dxgi_get_factory(false);
   if (!factory)
      return VK_ERROR_INITIALIZATION_FAILED;

   IDXGIAdapter1 *adapter = NULL;
   VkResult result = VK_SUCCESS;

   for (UINT i = 0; SUCCEEDED(factory->EnumAdapters1(i, &adapter)); ++i) {
      DXGI_ADAPTER_DESC1 dxgi_desc;
      if (FAILED(adapter->GetDesc1(&dxgi_desc))) {
         adapter->Release();
         mesa_loge("Failed to retrieve DXGI adapter properties for adapter %u\n", i);
         result = VK_ERROR_INITIALIZATION_FAILED;
         break;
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

      char *utf8 = strdup_wstr_utf8(dxgi_desc.Description);
      if (utf8) {
         size_t copy_len = util_utf8_truncate_length(utf8, sizeof(info.description) - 1);
         memcpy(info.description, utf8, copy_len);
         info.description[copy_len] = '\0';
         free(utf8);
      } else {
         snprintf(info.description, sizeof(info.description) - 1, "DXGI Adapter %i", i);
      }

      result = func(&info, (void *)adapter, user_data);
      adapter->Release();

      if (result != VK_SUCCESS)
         break;
   }

   factory->Release();
   return result;
}
