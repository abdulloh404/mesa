/*
 * Copyright 2026 anonymix007
 * SPDX-License-Identifier: MIT
 */

#ifdef _WIN32
#define WIN32_NO_STATUS
#include <windows.h>
#include <winnt.h>
#include <winternl.h>
#undef WIN32_NO_STATUS
#include <ntstatus.h>
#else
#include <wsl/winadapter.h>
/* The stub's one-argument static_assert needs C23. */
#undef C_ASSERT
#define C_ASSERT(e) _Static_assert(e, #e)
#endif

#include <winddk_compat.h>
#include <d3dkmthk.h>
#include <d3dukmdt.h>

#ifndef STATUS_PENDING
#define STATUS_PENDING ((NTSTATUS)0x00000103L)
#endif

#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <wchar.h>
#endif

#include "util/compiler.h"
#include "util/log.h"
#include "util/macros.h"
#include "util/u_dl.h"
#include "util/sparse_array.h"
#include "util/u_math.h"
#include "util/u_string.h"

#include "wddm.h"

static_assert(sizeof(D3DKMT_HANDLE) == sizeof(uint32_t), "kmt handle size");

#define D3DKMT_FUNCTIONS                                                                                                   \
   X(ENUMADAPTERS3,                       enum_adapters3,                           "EnumAdapters3")                       \
   X(QUERYADAPTERINFO,                    query_adapter_info,                       "QueryAdapterInfo")                    \
   X(ESCAPE,                              escape,                                   "Escape")                              \
   X(RENDER,                              render,                                   "Render")                              \
   X(SUBMITCOMMAND,                       submit_command,                           "SubmitCommand")                       \
   X(MAKERESIDENT,                        make_resident,                            "MakeResident")                        \
   X(MAPGPUVIRTUALADDRESS,                map_gpu_virtual_address,                  "MapGpuVirtualAddress")                \
   X(CREATESYNCHRONIZATIONOBJECT2,        create_synchronization_object2,           "CreateSynchronizationObject2")        \
   X(SIGNALSYNCHRONIZATIONOBJECT2,        signal_synchronization_object2,           "SignalSynchronizationObject2")        \
   X(DESTROYSYNCHRONIZATIONOBJECT,        destroy_synchronization_object2,          "DestroySynchronizationObject")        \
   X(OPENSYNCOBJECTFROMNTHANDLE2,         open_sync_object_from_nt_handle2,         "OpenSyncObjectFromNtHandle2")         \
   X(WAITFORSYNCHRONIZATIONOBJECTFROMGPU, wait_for_synchronization_object_from_gpu, "WaitForSynchronizationObjectFromGpu") \
   X(SIGNALSYNCHRONIZATIONOBJECTFROMGPU2, signal_synchronization_object_from_gpu2,  "SignalSynchronizationObjectFromGpu2") \
   X(WAITFORSYNCHRONIZATIONOBJECTFROMCPU, wait_for_synchronization_object_from_cpu, "WaitForSynchronizationObjectFromCpu") \
   X(SIGNALSYNCHRONIZATIONOBJECTFROMCPU,  signal_synchronization_object_from_cpu,   "SignalSynchronizationObjectFromCpu")  \
   X(CREATEPAGINGQUEUE,                   create_paging_queue,                      "CreatePagingQueue")                   \
   X(DESTROYPAGINGQUEUE,                  destroy_paging_queue,                     "DestroyPagingQueue")                  \
   X(CREATECONTEXTVIRTUAL,                create_context_virtual,                   "CreateContextVirtual")                \
   X(DESTROYCONTEXT,                      destroy_context,                          "DestroyContext")                      \
   X(CREATEHWQUEUE,                       create_hw_queue,                          "CreateHwQueue")                       \
   X(DESTROYHWQUEUE,                      destroy_hw_queue,                         "DestroyHwQueue")                      \
   X(SUBMITCOMMANDTOHWQUEUE,              submit_command_to_hw_queue,               "SubmitCommandToHwQueue")              \
   X(SUBMITSIGNALSYNCOBJECTSTOHWQUEUE,    submit_signal_sync_objects_to_hw_queue,   "SubmitSignalSyncObjectsToHwQueue")    \
   X(SUBMITWAITFORSYNCOBJECTSTOHWQUEUE,   submit_wait_for_sync_objects_to_hw_queue, "SubmitWaitForSyncObjectsToHwQueue")   \
   X(SUBMITPRESENTTOHWQUEUE,              submit_present_to_hw_queue,               "SubmitPresentToHwQueue")              \
   X(CREATEALLOCATION2,                   create_allocation2,                       "CreateAllocation2")                   \
   X(DESTROYALLOCATION2,                  destroy_allocation2,                      "DestroyAllocation2")                  \
   X(LOCK2,                               lock2,                                    "Lock2")                               \
   X(UNLOCK2,                             unlock2,                                  "Unlock2")                             \
   X(QUERYRESOURCEINFO,                   query_resource_info,                      "QueryResourceInfo")                   \
   X(QUERYRESOURCEINFOFROMNTHANDLE,       query_resource_info_from_nt_handle,       "QueryResourceInfoFromNtHandle")       \
   X(ACQUIREKEYEDMUTEX2,                  acquire_keyed_mutex2,                     "AcquireKeyedMutex2")                  \
   X(RELEASEKEYEDMUTEX2,                  release_keyed_mutex2,                     "ReleaseKeyedMutex2")                  \
   X(OPENRESOURCE,                        open_resource,                            "OpenResource")                        \
   X(OPENRESOURCEFROMNTHANDLE,            open_resource_from_nt_handle,             "OpenResourceFromNtHandle")            \
   X(SHAREOBJECTS,                        share_objects,                            "ShareObjects")                        \
   X(CREATEDEVICE,                        create_device,                            "CreateDevice")                        \
   X(GETDEVICESTATE,                      get_device_state,                         "GetDeviceState")                      \
   X(DESTROYDEVICE,                       destroy_device,                           "DestroyDevice")                       \
   X(OPENADAPTERFROMLUID,                 open_adapter_from_luid,                   "OpenAdapterFromLuid")                 \
   X(RESERVEGPUVIRTUALADDRESS,            reserve_gpu_virtual_address,              "ReserveGpuVirtualAddress")            \
   X(FREEGPUVIRTUALADDRESS,               free_gpu_virtual_address,                 "FreeGpuVirtualAddress")               \
   X(UPDATEGPUVIRTUALADDRESS,             update_gpu_virtual_address,               "UpdateGpuVirtualAddress")             \
   X(EVICT,                               evict,                                    "Evict")                               \
   X(QUERYSTATISTICS,                     query_statistics,                         "QueryStatistics")                     \
   X(QUERYVIDEOMEMORYINFO,                query_video_memory_info,                  "QueryVideoMemoryInfo")                \
   X(OPENSYNCOBJECTNTHANDLEFROMNAME,      open_sync_object_nt_handle_from_name,     "OpenSyncObjectNtHandleFromName")      \
   X(CLOSEADAPTER,                        close_adapter,                            "CloseAdapter")

struct wddm_adapter {
   D3DKMT_HANDLE handle;
   LUID luid;
   struct util_dl_library *lib;
   struct {
#define X(type, name, fun) PFND3DKMT_##type name;
      D3DKMT_FUNCTIONS
#undef X
   } cb;
};

struct wddm_device {
   struct wddm_adapter *adapter;
   bool owns_adapter;
   D3DKMT_HANDLE handle;
   struct util_sparse_array sync_array;
};

#ifdef _WIN32
#define D3DKMT_LIBRARY "gdi32"
#else
#define D3DKMT_LIBRARY "dxcore"
#endif

static bool
load_d3dkmt(struct wddm_adapter *adapter)
{
   adapter->lib = util_dl_open(UTIL_DL_PREFIX D3DKMT_LIBRARY UTIL_DL_EXT);
   if (!adapter->lib)
      return false;

#define X(type, name, fun)                                                       \
   adapter->cb.name =                                                            \
      (PFND3DKMT_##type)util_dl_get_proc_address(adapter->lib, "D3DKMT" fun);

   D3DKMT_FUNCTIONS
#undef X

   /* TODO: allow some functions to be optional */
#define X(type, name, fun)                   \
   if (adapter->cb.name == NULL) {           \
      mesa_logd("D3DKMT" fun " is missing"); \
      util_dl_close(adapter->lib);           \
      return false;                          \
   }

   D3DKMT_FUNCTIONS
#undef X

   return true;
}

static struct wddm_adapter *
wddm_adapter_alloc(void)
{
   struct wddm_adapter *adapter = calloc(1, sizeof(*adapter));
   if (!adapter)
      return NULL;

   if (!load_d3dkmt(adapter)) {
      free(adapter);
      return NULL;
   }

   return adapter;
}

struct wddm_adapter *
wddm_open_adapter_by_luid(const struct wddm_luid *luid)
{
   struct wddm_adapter *adapter = wddm_adapter_alloc();
   if (!adapter)
      return NULL;

   D3DKMT_OPENADAPTERFROMLUID open_adapter = {
      .AdapterLuid = {
         .LowPart = luid->low,
         .HighPart = luid->high,
      },
   };
   NTSTATUS status = adapter->cb.open_adapter_from_luid(&open_adapter);
   if (!NT_SUCCESS(status)) {
      wddm_close_adapter(adapter);
      return NULL;
   }

   adapter->handle = open_adapter.hAdapter;
   adapter->luid = open_adapter.AdapterLuid;
   return adapter;
}

struct wddm_adapter *
wddm_open_adapter_by_pci_id(uint16_t vendor_id, uint16_t device_id)
{
   struct wddm_adapter *adapter = wddm_adapter_alloc();
   if (!adapter)
      return NULL;

   D3DKMT_ENUMADAPTERS3 adapters = {};
   NTSTATUS status = adapter->cb.enum_adapters3(&adapters);
   if (!NT_SUCCESS(status)) {
      wddm_close_adapter(adapter);
      return NULL;
   }
   adapters.pAdapters = calloc(adapters.NumAdapters, sizeof(*adapters.pAdapters));
   if (!adapters.pAdapters) {
      wddm_close_adapter(adapter);
      return NULL;
   }
   status = adapter->cb.enum_adapters3(&adapters);
   if (!NT_SUCCESS(status)) {
      free(adapters.pAdapters);
      wddm_close_adapter(adapter);
      return NULL;
   }

   /* Keep the first match and close every other enumerated adapter. */
   for (size_t i = 0; i < adapters.NumAdapters; i++) {
      D3DKMT_QUERY_DEVICE_IDS ids = {};
      D3DKMT_QUERYADAPTERINFO query = {
         .hAdapter = adapters.pAdapters[i].hAdapter,
         .Type = KMTQAITYPE_PHYSICALADAPTERDEVICEIDS,
         .pPrivateDriverData = &ids,
         .PrivateDriverDataSize = sizeof(ids),
      };
      status = adapter->cb.query_adapter_info(&query);

      if (!adapter->handle && NT_SUCCESS(status) &&
          ids.DeviceIds.VendorID == vendor_id &&
          ids.DeviceIds.DeviceID == device_id) {
         adapter->handle = adapters.pAdapters[i].hAdapter;
         adapter->luid = adapters.pAdapters[i].AdapterLuid;
         continue;
      }

      D3DKMT_CLOSEADAPTER close = {
         .hAdapter = adapters.pAdapters[i].hAdapter,
      };
      adapter->cb.close_adapter(&close);
   }
   free(adapters.pAdapters);

   if (!adapter->handle) {
      wddm_close_adapter(adapter);
      return NULL;
   }

   return adapter;
}

void
wddm_close_adapter(struct wddm_adapter *adapter)
{
   if (!adapter)
      return;

   if (adapter->handle) {
      D3DKMT_CLOSEADAPTER close_adapter = {
         .hAdapter = adapter->handle,
      };
      NTSTATUS status = adapter->cb.close_adapter(&close_adapter);
      if (!NT_SUCCESS(status))
         mesa_loge("failed to close adapter: 0x%08x", (unsigned)status);
   }
   util_dl_close(adapter->lib);

   free(adapter);
}

uintptr_t
wddm_adapter_get_handle(const struct wddm_adapter *adapter)
{
   return (uintptr_t)adapter->handle;
}

struct wddm_luid
wddm_adapter_get_luid(const struct wddm_adapter *adapter)
{
   return (struct wddm_luid) {
      .low = adapter->luid.LowPart,
      .high = adapter->luid.HighPart,
   };
}

struct wddm_device *
wddm_create_device(struct wddm_adapter *adapter)
{
   struct wddm_device *device = calloc(1, sizeof(*device));
   if (!device)
      return NULL;

   D3DKMT_CREATEDEVICE create_device = {
      .hAdapter = adapter->handle,
   };
   NTSTATUS status = adapter->cb.create_device(&create_device);
   if (!NT_SUCCESS(status)) {
      free(device);
      return NULL;
   }

   device->adapter = adapter;
   device->handle = create_device.hDevice;
   util_sparse_array_init(&device->sync_array, sizeof(struct wddm_sync), 1024);

   return device;
}

static struct wddm_device *
wddm_open_device(struct wddm_adapter *adapter)
{
   if (!adapter)
      return NULL;

   struct wddm_device *device = wddm_create_device(adapter);
   if (!device) {
      wddm_close_adapter(adapter);
      return NULL;
   }

   device->owns_adapter = true;
   return device;
}

struct wddm_device *
wddm_open_device_by_luid(const struct wddm_luid *luid)
{
   return wddm_open_device(wddm_open_adapter_by_luid(luid));
}

struct wddm_device *
wddm_open_device_by_pci_id(uint16_t vendor_id, uint16_t device_id)
{
   return wddm_open_device(wddm_open_adapter_by_pci_id(vendor_id, device_id));
}

void
wddm_close_device(struct wddm_device *device)
{
   if (!device)
      return;

   D3DKMT_DESTROYDEVICE destroy_device = {
      .hDevice = device->handle,
   };
   NTSTATUS status = device->adapter->cb.destroy_device(&destroy_device);
   if (!NT_SUCCESS(status))
      mesa_loge("failed to destroy device: 0x%08x", (unsigned)status);

   if (device->owns_adapter)
      wddm_close_adapter(device->adapter);

   util_sparse_array_finish(&device->sync_array);

   free(device);
}

const struct wddm_adapter *
wddm_device_get_adapter(const struct wddm_device *device)
{
   return device->adapter;
}

uintptr_t
wddm_device_get_device_handle(const struct wddm_device *device)
{
   return (uintptr_t)device->handle;
}

uint32_t
wddm_query_adapter_info(const struct wddm_adapter *adapter,
                        void *priv, uint32_t priv_size)
{
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_UMDRIVERPRIVATE,
      .pPrivateDriverData = priv,
      .PrivateDriverDataSize = priv_size,
   };
   return adapter->cb.query_adapter_info(&query);
}

uint32_t
wddm_query_adapter_address(const struct wddm_adapter *adapter,
                           struct wddm_pci_address *addr)
{
   memset(addr, 0, sizeof(*addr));

   D3DKMT_ADAPTERADDRESS address = {};
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_ADAPTERADDRESS,
      .pPrivateDriverData = &address,
      .PrivateDriverDataSize = sizeof(address),
   };
   NTSTATUS status = adapter->cb.query_adapter_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   addr->bus = address.BusNumber;
   addr->dev = address.DeviceNumber;
   addr->func = address.FunctionNumber;
   return STATUS_SUCCESS;
}

uint32_t
wddm_query_adapter_id(const struct wddm_adapter *adapter,
                      struct wddm_pci_ids *ids)
{
   memset(ids, 0, sizeof(*ids));

   D3DKMT_QUERY_DEVICE_IDS raw = {};
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_PHYSICALADAPTERDEVICEIDS,
      .pPrivateDriverData = &raw,
      .PrivateDriverDataSize = sizeof(raw),
   };
   NTSTATUS status = adapter->cb.query_adapter_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   ids->vendor_id = raw.DeviceIds.VendorID;
   ids->device_id = raw.DeviceIds.DeviceID;
   ids->subsys_id = raw.DeviceIds.SubSystemID;
   ids->revision_id = raw.DeviceIds.RevisionID;
   return STATUS_SUCCESS;
}

static uint32_t
wddm_query_node_count(const struct wddm_adapter *adapter, uint32_t *node_count)
{
   *node_count = 0;

   D3DKMT_QUERYSTATISTICS stats = {
      .Type = D3DKMT_QUERYSTATISTICS_ADAPTER,
      .AdapterLuid = adapter->luid,
   };
   NTSTATUS status = adapter->cb.query_statistics(&stats);
   if (!NT_SUCCESS(status))
      return status;

   *node_count = stats.QueryResult.AdapterInformation.NodeCount;
   return STATUS_SUCCESS;
}

static uint32_t
wddm_query_node_info(const struct wddm_adapter *adapter, uint32_t ordinal,
                     struct wddm_node_info *info)
{
   STATIC_ASSERT(WDDM_ENGINE_TYPE_OTHER == (enum wddm_engine_type)DXGK_ENGINE_TYPE_OTHER);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_3D == (enum wddm_engine_type)DXGK_ENGINE_TYPE_3D);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_VIDEO_DECODE == (enum wddm_engine_type)DXGK_ENGINE_TYPE_VIDEO_DECODE);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_VIDEO_ENCODE == (enum wddm_engine_type)DXGK_ENGINE_TYPE_VIDEO_ENCODE);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_VIDEO_PROCESSING == (enum wddm_engine_type)DXGK_ENGINE_TYPE_VIDEO_PROCESSING);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_SCENE_ASSEMBLY == (enum wddm_engine_type)DXGK_ENGINE_TYPE_SCENE_ASSEMBLY);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_COPY == (enum wddm_engine_type)DXGK_ENGINE_TYPE_COPY);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_OVERLAY == (enum wddm_engine_type)DXGK_ENGINE_TYPE_OVERLAY);
   STATIC_ASSERT(WDDM_ENGINE_TYPE_CRYPTO == (enum wddm_engine_type)DXGK_ENGINE_TYPE_CRYPTO);
   STATIC_ASSERT(sizeof(info->name) >=
                 (DXGK_MAX_METADATA_NAME_LENGTH - 1) * UTF8_MAX_PER_WCHAR + 1);

   memset(info, 0, sizeof(*info));

   /* Only physical adapter 0 is supported */
   assert(ordinal <= 0xffff);

   D3DKMT_NODEMETADATA metadata = {
      .NodeOrdinalAndAdapterIndex = ordinal,
   };
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_NODEMETADATA,
      .pPrivateDriverData = &metadata,
      .PrivateDriverDataSize = sizeof(metadata),
   };
   NTSTATUS status = adapter->cb.query_adapter_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   info->ordinal = ordinal;
   info->engine_type = (enum wddm_engine_type)metadata.NodeData.EngineType;

   metadata.NodeData.FriendlyName[DXGK_MAX_METADATA_NAME_LENGTH - 1] = 0;
   wstr_to_utf8(metadata.NodeData.FriendlyName, info->name, sizeof(info->name));
   return STATUS_SUCCESS;
}

uint32_t
wddm_query_nodes(const struct wddm_adapter *adapter,
                 uint32_t *count, struct wddm_node_info *nodes)
{
   uint32_t node_count;
   NTSTATUS status = wddm_query_node_count(adapter, &node_count);
   if (!NT_SUCCESS(status)) {
      *count = 0;
      return status;
   }

   if (!nodes) {
      *count = node_count;
      return STATUS_SUCCESS;
   }

   const uint32_t n = MIN2(*count, node_count);
   for (uint32_t i = 0; i < n; i++) {
      status = wddm_query_node_info(adapter, i, &nodes[i]);
      if (!NT_SUCCESS(status)) {
         *count = i;
         return status;
      }
   }
   *count = n;
   return STATUS_SUCCESS;
}

uint32_t
wddm_query_segment_sizes(const struct wddm_adapter *adapter,
                         struct wddm_segment_sizes *sizes)
{
   memset(sizes, 0, sizeof(*sizes));

   D3DKMT_SEGMENTSIZEINFO segment = {};
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_GETSEGMENTSIZE,
      .pPrivateDriverData = &segment,
      .PrivateDriverDataSize = sizeof(segment),
   };
   NTSTATUS status = adapter->cb.query_adapter_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   sizes->dedicated_video = segment.DedicatedVideoMemorySize;
   sizes->dedicated_system = segment.DedicatedSystemMemorySize;
   sizes->shared_system = segment.SharedSystemMemorySize;
   return STATUS_SUCCESS;
}

uint32_t
wddm_query_adapter_name(const struct wddm_adapter *adapter, char *name, size_t size)
{
   if (size)
      name[0] = '\0';

   D3DKMT_ADAPTERREGISTRYINFO registry = {};
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = adapter->handle,
      .Type = KMTQAITYPE_ADAPTERREGISTRYINFO_RENDER,
      .pPrivateDriverData = &registry,
      .PrivateDriverDataSize = sizeof(registry),
   };
   NTSTATUS status = adapter->cb.query_adapter_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   /* AdapterString is not guaranteed to be terminated. */
   registry.AdapterString[ARRAY_SIZE(registry.AdapterString) - 1] = 0;
   return wstr_to_utf8(registry.AdapterString, name, size);
}

uint32_t
wddm_query_video_memory_info(const struct wddm_adapter *adapter,
                             enum wddm_memory_segment_group group,
                             struct wddm_video_memory_info *info)
{
   memset(info, 0, sizeof(*info));

   D3DKMT_QUERYVIDEOMEMORYINFO query = {
      .hAdapter = adapter->handle,
      .MemorySegmentGroup = group == WDDM_MEMORY_SEGMENT_GROUP_NON_LOCAL ?
                            D3DKMT_MEMORY_SEGMENT_GROUP_NON_LOCAL :
                            D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL,
      .PhysicalAdapterIndex = 0,
   };
   NTSTATUS status = adapter->cb.query_video_memory_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   info->budget = query.Budget;
   info->current_usage = query.CurrentUsage;
   info->current_reservation = query.CurrentReservation;
   info->available_for_reservation = query.AvailableForReservation;
   return STATUS_SUCCESS;
}

uint32_t
wddm_escape(struct wddm_device *device,
            const struct wddm_exec_context_virtual *ctx,
            void *priv, uint32_t priv_size)
{
   D3DKMT_ESCAPE escape = {
      .hAdapter = device->adapter->handle,
      .hDevice = device->handle,
      .hContext = ctx ? ctx->kmt : 0,
      .Type = D3DKMT_ESCAPE_DRIVERPRIVATE,
      .pPrivateDriverData = priv,
      .PrivateDriverDataSize = priv_size,
   };
   return device->adapter->cb.escape(&escape);
}

uint32_t
wddm_create_context_virtual(const struct wddm_device *device,
                            const struct wddm_context_create_info *info,
                            struct wddm_exec_context_virtual *ctx)
{
   D3DKMT_CREATECONTEXTVIRTUAL create = {
      .hDevice = device->handle,
      .NodeOrdinal = info->node->ordinal,
      /* Bitmask of physical adapters in a linked adapter; only adapter 0 is supported */
      .EngineAffinity = 1,
      .ClientHint = D3DKMT_CLIENTHINT_VULKAN,
      .Flags = {
         .HwQueueSupported = info->hw_queue,
         .SynchronizationOnly = info->sync_only,
         .DisableGpuTimeout = info->disable_gpu_timeout,
      },
      .pPrivateDriverData = info->priv,
      .PrivateDriverDataSize = info->priv_size,
   };
   NTSTATUS status = device->adapter->cb.create_context_virtual(&create);
   if (NT_SUCCESS(status))
      ctx->kmt = create.hContext;
   return status;
}

uint32_t
wddm_destroy_context_virtual(const struct wddm_device *device,
                             struct wddm_exec_context_virtual *ctx)
{
   D3DKMT_DESTROYCONTEXT destroy = {
      .hContext = ctx->kmt,
   };
   NTSTATUS status = device->adapter->cb.destroy_context(&destroy);
   memset(ctx, 0, sizeof(*ctx));
   return status;
}

uint32_t
wddm_create_hw_queue(const struct wddm_device *device,
                     const struct wddm_exec_context_virtual *ctx,
                     const struct wddm_hw_queue_create_info *info,
                     struct wddm_hw_queue *hw_queue)
{
   D3DKMT_CREATEHWQUEUE create = {
      .hHwContext = ctx->kmt,
      .Flags = {
         .DisableGpuTimeout = info->disable_gpu_timeout,
      },
      .pPrivateDriverData = info->priv,
      .PrivateDriverDataSize = info->priv_size,
   };
   NTSTATUS status = device->adapter->cb.create_hw_queue(&create);
   if (!NT_SUCCESS(status))
      return status;

   hw_queue->kmt = create.hHwQueue;
   hw_queue->progress_fence.handle = create.hHwQueueProgressFence;
   hw_queue->progress_fence.value_map = create.HwQueueProgressFenceCPUVirtualAddress;
   return STATUS_SUCCESS;
}

uint32_t
wddm_destroy_hw_queue(const struct wddm_device *device,
                      const struct wddm_exec_context_virtual *ctx,
                      struct wddm_hw_queue *hw_queue)
{
   (void)ctx;

   D3DKMT_DESTROYHWQUEUE destroy = {
      .hHwQueue = hw_queue->kmt,
   };
   NTSTATUS status = device->adapter->cb.destroy_hw_queue(&destroy);
   memset(hw_queue, 0, sizeof(*hw_queue));
   return status;
}

uint32_t
wddm_create_paging_queue(const struct wddm_device *device,
                         struct wddm_paging_queue *queue)
{
   D3DKMT_CREATEPAGINGQUEUE create = {
      .hDevice = device->handle,
      .Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL,
      .PhysicalAdapterIndex = 0,
   };
   NTSTATUS status = device->adapter->cb.create_paging_queue(&create);
   if (!NT_SUCCESS(status))
      return status;

   queue->handle = create.hPagingQueue;
   queue->paging_fence.handle = create.hSyncObject;
   queue->paging_fence.value_map = create.FenceValueCPUVirtualAddress;
   return STATUS_SUCCESS;
}

uint32_t
wddm_destroy_paging_queue(const struct wddm_device *device,
                          struct wddm_paging_queue *queue)
{
   D3DDDI_DESTROYPAGINGQUEUE destroy = {
      .hPagingQueue = queue->handle,
   };
   NTSTATUS status = device->adapter->cb.destroy_paging_queue(&destroy);
   memset(queue, 0, sizeof(*queue));
   return status;
}

uint32_t
wddm_create_sync(const struct wddm_device *device,
                 const struct wddm_sync_create_info *create_info,
                 struct wddm_sync *sync)
{
   D3DDDI_SYNCHRONIZATIONOBJECTINFO2 info = {
      .Type = D3DDDI_MONITORED_FENCE,
      .Flags = {
         .Shared = create_info->shared,
         .NtSecuritySharing = create_info->shared,
         .NoGPUAccess = !create_info->gpu_access,
      },
      .MonitoredFence = {
         .InitialFenceValue = create_info->initial_value,
         /* Physical adapters the fence is mapped on; only adapter 0 is supported */
         .EngineAffinity = 1,
      },
   };

   D3DKMT_CREATESYNCHRONIZATIONOBJECT2 create = {
      .hDevice = device->handle,
      .Info = info,
   };
   NTSTATUS status = device->adapter->cb.create_synchronization_object2(&create);
   if (!NT_SUCCESS(status))
      return status;

   sync->handle = create.hSyncObject;
   sync->value_map = create.Info.MonitoredFence.FenceValueCPUVirtualAddress;
   return STATUS_SUCCESS;
}

struct wddm_sync *
wddm_lookup_sync(const struct wddm_device *device, uint32_t handle)
{
   return util_sparse_array_get(&device->sync_array, handle);
}

uint32_t
wddm_open_sync_from_nt_handle(const struct wddm_device *device,
                              uintptr_t nt_handle,
                              bool shared, bool gpu_access,
                              struct wddm_sync *sync)
{
   D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 open = {
      .hNtHandle = (HANDLE) nt_handle,
      .hDevice = device->handle,
      .Flags = {
         .Shared = shared,
         .NtSecuritySharing = shared,
         .NoGPUAccess = !gpu_access,
      },
   };
   NTSTATUS status = device->adapter->cb.open_sync_object_from_nt_handle2(&open);
   if (!NT_SUCCESS(status))
      return status;

   sync->handle = open.hSyncObject;
   sync->value_map = open.MonitoredFence.FenceValueCPUVirtualAddress;
   return STATUS_SUCCESS;
}

#ifdef _WIN32
/* Initializes attr for a named object. name may be NULL for an unnamed
 * object; object_name is storage for the UNICODE_STRING and must outlive attr.
 */
static uint32_t
wddm_init_object_attributes(const wchar_t *name, ULONG attributes,
                            void *security_descriptor,
                            UNICODE_STRING *object_name,
                            OBJECT_ATTRIBUTES *attr)
{
   UNICODE_STRING *pname = NULL;
   if (name) {
      /* UNICODE_STRING lengths are USHORT byte counts, terminator excluded. */
      const size_t len = wcslen(name);
      if (len == 0 || len > (USHRT_MAX / sizeof(WCHAR)) - 1)
         return STATUS_OBJECT_NAME_INVALID;

      *object_name = (UNICODE_STRING) {
         .Length = (USHORT)(len * sizeof(WCHAR)),
         .MaximumLength = (USHORT)((len + 1) * sizeof(WCHAR)),
         .Buffer = (PWSTR)name,
      };
      pname = object_name;
   }

   InitializeObjectAttributes(attr, pname, attributes, NULL, security_descriptor);
   return STATUS_SUCCESS;
}

uint32_t
wddm_open_sync_nt_handle_from_name(const struct wddm_device *device,
                                   const wchar_t *name, uint32_t access,
                                   uintptr_t *nt_handle)
{
   if (!name)
      return STATUS_OBJECT_NAME_INVALID;

   UNICODE_STRING object_name;
   OBJECT_ATTRIBUTES attr;
   NTSTATUS status = wddm_init_object_attributes(name, 0, NULL, &object_name, &attr);
   if (!NT_SUCCESS(status))
      return status;

   D3DKMT_OPENSYNCOBJECTNTHANDLEFROMNAME open = {
      .dwDesiredAccess = access,
      .pObjAttrib = &attr,
   };
   status = device->adapter->cb.open_sync_object_nt_handle_from_name(&open);
   if (NT_SUCCESS(status))
      *nt_handle = (uintptr_t)open.hNtHandle;
   return status;
}
#endif

uint32_t
wddm_destroy_sync(const struct wddm_device *device,
                  struct wddm_sync *sync)
{
   D3DKMT_DESTROYSYNCHRONIZATIONOBJECT destroy = {
      .hSyncObject = sync->handle,
   };
   NTSTATUS status = device->adapter->cb.destroy_synchronization_object2(&destroy);
   memset(sync, 0, sizeof(*sync));
   return status;
}

uint32_t
wddm_signal_syncs_from_cpu(const struct wddm_device *device,
                           uint32_t num_syncs,
                           const uint32_t *sync_handles,
                           const uint64_t *values,
                           bool allow_fence_rewind)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU signal = {
      .hDevice = device->handle,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *)sync_handles,
      .FenceValueArray = values,
      .Flags = {
         .AllowFenceRewind = allow_fence_rewind,
      },
   };
   return device->adapter->cb.signal_synchronization_object_from_cpu(&signal);
}

uint32_t
wddm_wait_syncs_from_cpu(const struct wddm_device *device,
                         uint32_t num_syncs,
                         const uint32_t *sync_handles,
                         const uint64_t *values,
                         bool wait_any, uintptr_t async_event)
{
   D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU wait = {
      .hDevice = device->handle,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *) sync_handles,
      .FenceValueArray = values,
      .hAsyncEvent = (HANDLE) async_event,
      .Flags = {
         .WaitAny = wait_any,
      },
   };
   return device->adapter->cb.wait_for_synchronization_object_from_cpu(&wait);
}

static_assert(WDDM_MAX_GPU_WAIT_SYNCS == D3DDDI_MAX_OBJECT_WAITED_ON, "GPU wait limit");
static_assert(WDDM_MAX_GPU_SIGNAL_SYNCS == D3DDDI_MAX_OBJECT_SIGNALED, "GPU signal limit");

uint32_t
wddm_signal_syncs_from_gpu(const struct wddm_device *device,
                           const struct wddm_exec_context_virtual *ctx,
                           uint32_t num_syncs,
                           const uint32_t *sync_handles,
                           const uint64_t *values,
                           bool allow_fence_rewind,
                           bool signal_at_submission)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 signal = {
      .BroadcastContextCount = 1,
      .BroadcastContextArray = &ctx->kmt,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *) sync_handles,
      .MonitoredFenceValueArray = values,
      .Flags = {
         .AllowFenceRewind = allow_fence_rewind,
         .SignalAtSubmission = signal_at_submission,
      },
   };
   return device->adapter->cb.signal_synchronization_object_from_gpu2(&signal);
}

uint32_t
wddm_wait_syncs_from_gpu(const struct wddm_device *device,
                         const struct wddm_exec_context_virtual *ctx,
                         uint32_t num_syncs,
                         const uint32_t *sync_handles,
                         const uint64_t *values)
{
   D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU wait = {
      .hContext = ctx->kmt,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *)sync_handles,
      .MonitoredFenceValueArray = values,
   };
   return device->adapter->cb.wait_for_synchronization_object_from_gpu(&wait);
}

uint32_t
wddm_submit_signal_syncs_to_hw_queue(const struct wddm_device *device,
                                     const struct wddm_hw_queue *hw_queue,
                                     uint32_t num_syncs,
                                     const uint32_t *sync_handles,
                                     const uint64_t *values,
                                     bool allow_fence_rewind,
                                     bool signal_at_submission)
{
   D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE signal = {
      .BroadcastHwQueueCount = 1,
      .BroadcastHwQueueArray = (D3DKMT_HANDLE *) &hw_queue->kmt,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *) sync_handles,
      .FenceValueArray = values,
      .Flags = {
         .AllowFenceRewind = allow_fence_rewind,
         .SignalAtSubmission = signal_at_submission,
      },
   };
   return device->adapter->cb.submit_signal_sync_objects_to_hw_queue(&signal);
}

uint32_t
wddm_submit_broadcast_signal_syncs_to_hw_queue(
   const struct wddm_device *device,
   uint32_t num_hw_queues,
   const uint32_t *hw_queue_handles,
   uint32_t num_syncs,
   const uint32_t *sync_handles,
   const uint64_t *values)
{
   D3DKMT_SUBMITSIGNALSYNCOBJECTSTOHWQUEUE signal = {
      .BroadcastHwQueueCount = num_hw_queues,
      .BroadcastHwQueueArray = (D3DKMT_HANDLE *) hw_queue_handles,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *) sync_handles,
      .FenceValueArray = values,
   };
   return device->adapter->cb.submit_signal_sync_objects_to_hw_queue(&signal);
}

uint32_t
wddm_submit_wait_syncs_to_hw_queue(const struct wddm_device *device,
                                   const struct wddm_hw_queue *hw_queue,
                                   uint32_t num_syncs,
                                   const uint32_t *sync_handles,
                                   const uint64_t *values)
{
   D3DKMT_SUBMITWAITFORSYNCOBJECTSTOHWQUEUE wait = {
      .hHwQueue = hw_queue->kmt,
      .ObjectCount = num_syncs,
      .ObjectHandleArray = (D3DKMT_HANDLE *)sync_handles,
      .FenceValueArray = values,
   };
   return device->adapter->cb.submit_wait_for_sync_objects_to_hw_queue(&wait);
}

uint32_t
wddm_acquire_keyed_mutex(const struct wddm_device *device,
                         struct wddm_bo *bo, uint64_t key,
                         uint32_t timeout_ms)
{
   LARGE_INTEGER timeout = {
      .QuadPart = (int64_t)timeout_ms * -10000ll,
   };

   D3DKMT_ACQUIREKEYEDMUTEX2 acquire = {
      .hKeyedMutex = bo->keyed_mutex,
      .Key = key,
      .pTimeout = timeout_ms != WDDM_TIMEOUT_INFINITE ? &timeout : NULL,
   };
   NTSTATUS status = device->adapter->cb.acquire_keyed_mutex2(&acquire);
   if (NT_SUCCESS(status))
      bo->fence_value = acquire.FenceValue;
   return status;
}

uint32_t
wddm_release_keyed_mutex(const struct wddm_device *device,
                         struct wddm_bo *bo,
                         uint64_t key)
{
   D3DKMT_RELEASEKEYEDMUTEX2 release = {
      .hKeyedMutex = bo->keyed_mutex,
      .Key = key,
      .FenceValue = ++bo->fence_value,
   };
   return device->adapter->cb.release_keyed_mutex2(&release);
}

uint32_t
wddm_submit_command_to_hw_queue(const struct wddm_device *device,
                                const struct wddm_hw_queue *hw_queue,
                                uint64_t progress_fence_value,
                                uint64_t cmd_buf, uint32_t cmd_length,
                                const void *priv, uint32_t priv_size,
                                uint32_t num_primaries,
                                uint32_t *written_primaries)
{
   D3DKMT_SUBMITCOMMANDTOHWQUEUE submit = {
      .hHwQueue = hw_queue->kmt,
      .HwQueueProgressFenceId = progress_fence_value,
      .CommandBuffer = cmd_buf,
      .CommandLength = cmd_length,
      .pPrivateDriverData = (void *)priv,
      .PrivateDriverDataSize = priv_size,
      .NumPrimaries = num_primaries,
      .WrittenPrimaries = (D3DKMT_HANDLE *) written_primaries,
   };
   return device->adapter->cb.submit_command_to_hw_queue(&submit);
}

uint32_t
wddm_submit_command(const struct wddm_device *device,
                    const struct wddm_exec_context_virtual *ctx,
                    uint64_t cmd_buf, uint32_t cmd_length,
                    const void *priv, uint32_t priv_size)
{
   D3DKMT_SUBMITCOMMAND submit = {
      .Commands = cmd_buf,
      .CommandLength = cmd_length,
      .BroadcastContextCount = 1,
      .BroadcastContext[0] = ctx->kmt,
      .pPrivateDriverData = (void *)priv,
      .PrivateDriverDataSize = priv_size,
   };
   return device->adapter->cb.submit_command(&submit);
}

uint32_t
wddm_allocate_bo(const struct wddm_device *device,
                 const struct wddm_bo_create_info *info,
                 struct wddm_bo *bo)
{
   /* TODO: consumed by the D3DDDI backend once it is wired up */
   (void)info->d3d_ext;

   memset(bo, 0, sizeof(*bo));

   D3DDDI_ALLOCATIONINFO2 alloc_info = {
      .pSystemMem = info->host_ptr,
      .pPrivateDriverData = info->alloc_priv,
      .PrivateDriverDataSize = info->alloc_priv_size,
      /* Primaries (display scanout) are not supported */
      .VidPnSourceId = D3DDDI_ID_UNINITIALIZED,
      .Flags = {
         .OverridePriority = info->priority != 0,
      },
      .Priority = info->priority,
   };

   D3DKMT_CREATEALLOCATION alloc = {
      .hDevice = device->handle,
      .pPrivateDriverData = info->res_priv,
      .PrivateDriverDataSize = info->res_priv_size,
      .NumAllocations = 1,
      .pAllocationInfo2 = &alloc_info,
      .Flags = {
         .CreateResource = 1,
         .CreateShared = info->shared,
         .NtSecuritySharing = info->shared && info->nt_shared,
         .NonSecure = info->non_secure,
         .ReadOnly = info->read_only,
      },
   };
   NTSTATUS status = device->adapter->cb.create_allocation2(&alloc);
   if (!NT_SUCCESS(status))
      return status;

   bo->resource.kmt.local = alloc.hResource;
   bo->resource.kmt.global = alloc.hGlobalShare;
   bo->allocation = alloc_info.hAllocation;
   bo->gpu_va = alloc_info.GpuVirtualAddress;
   return STATUS_SUCCESS;
}

uint32_t
wddm_destroy_bo(const struct wddm_device *device, struct wddm_bo *bo,
                bool assume_not_in_use, bool synchronous)
{
   D3DKMT_DESTROYALLOCATION2 destroy = {
      .hDevice = device->handle,
      .hResource = bo->resource.kmt.local,
      .AllocationCount = bo->resource.kmt.local == 0 ? 1 : 0,
      .phAllocationList = bo->resource.kmt.local == 0 ? &bo->allocation : NULL,
      .Flags = {
         .AssumeNotInUse = assume_not_in_use,
         .SynchronousDestroy = synchronous,
      },
   };
   NTSTATUS status = device->adapter->cb.destroy_allocation2(&destroy);
   memset(bo, 0, sizeof(*bo));
   return status;
}

uint32_t
wddm_map_gpu_va(const struct wddm_device *device,
                const struct wddm_paging_queue *queue,
                struct wddm_bo *bo, uint64_t size,
                uint64_t *paging_fence_value)
{
   if (size == 0)
      return STATUS_INVALID_PARAMETER;

   D3DDDI_MAPGPUVIRTUALADDRESS map = {
      .hPagingQueue = queue->handle,
      .hAllocation = bo->allocation,
      .SizeInPages = align64(size, 4096) / 4096,
      .Protection = {
         .Write = 1,
         .Execute = 1,
      },
   };

   NTSTATUS status = device->adapter->cb.map_gpu_virtual_address(&map);
   if (NT_SUCCESS(status)) {
      bo->gpu_va = map.VirtualAddress;
      *paging_fence_value = map.PagingFenceValue;
   }
   return status;
}

uint32_t
wddm_make_resident(const struct wddm_device *device,
                   const struct wddm_paging_queue *queue,
                   const struct wddm_bo *bo,
                   uint64_t *paging_fence_value)
{
   D3DKMT_HANDLE alloc = bo->allocation;
   UINT priority = 1;
   D3DDDI_MAKERESIDENT make_resident = {
      .hPagingQueue = queue->handle,
      .NumAllocations = 1,
      .AllocationList = &alloc,
      .PriorityList = &priority,
      .Flags = {
          .MustSucceed = 1,
      },
   };

   NTSTATUS status = device->adapter->cb.make_resident(&make_resident);
   if (status == STATUS_PENDING)
      *paging_fence_value = make_resident.PagingFenceValue;
   return status;
}

uint32_t
wddm_evict(const struct wddm_device *device,
           uint32_t num_allocations, const uint32_t *allocations)
{
   D3DKMT_EVICT evict = {
      .hDevice = device->handle,
      .NumAllocations = num_allocations,
      .AllocationList = (const D3DKMT_HANDLE *)allocations,
   };
   return device->adapter->cb.evict(&evict);
}

static D3DDDIGPUVIRTUALADDRESS_PROTECTION_TYPE
wddm_gpu_va_protection(uint32_t protection)
{
   return (D3DDDIGPUVIRTUALADDRESS_PROTECTION_TYPE) {
      .Write = !!(protection & WDDM_GPU_VA_PROTECTION_WRITE),
      .Execute = !!(protection & WDDM_GPU_VA_PROTECTION_EXECUTE),
      .Zero = !!(protection & WDDM_GPU_VA_PROTECTION_ZERO),
      .NoAccess = !!(protection & WDDM_GPU_VA_PROTECTION_NO_ACCESS),
   };
}

uint32_t
wddm_reserve_gpu_va(const struct wddm_device *device,
                    const struct wddm_paging_queue *queue,
                    const struct wddm_gpu_va_constraint *constraint,
                    uint64_t size, uint64_t *va)
{
   if (size == 0)
      return STATUS_INVALID_PARAMETER;

   D3DDDI_RESERVEGPUVIRTUALADDRESS reserve = {
      .hPagingQueue = queue->handle,
      .BaseAddress = constraint->address,
      .MinimumAddress = constraint->min_address,
      .MaximumAddress = constraint->max_address,
      .Size = size,
   };
   NTSTATUS status = device->adapter->cb.reserve_gpu_virtual_address(&reserve);
   if (NT_SUCCESS(status))
      *va = reserve.VirtualAddress;
   return status;
}

uint32_t
wddm_free_gpu_va(const struct wddm_device *device,
                 uint64_t base_address, uint64_t size)
{
   D3DKMT_FREEGPUVIRTUALADDRESS free_va = {
      .hAdapter = device->adapter->handle,
      .BaseAddress = base_address,
      .Size = size,
   };
   return device->adapter->cb.free_gpu_virtual_address(&free_va);
}

uint32_t
wddm_map_gpu_va_range(const struct wddm_device *device,
                      const struct wddm_paging_queue *queue,
                      const struct wddm_gpu_va_map *map,
                      uint64_t *va, uint64_t *paging_fence_value)
{
   if (map->size == 0 || map->offset % 4096)
      return STATUS_INVALID_PARAMETER;

   D3DDDI_MAPGPUVIRTUALADDRESS args = {
      .hPagingQueue = queue->handle,
      .BaseAddress = map->va.address,
      .MinimumAddress = map->va.min_address,
      .MaximumAddress = map->va.max_address,
      .hAllocation = map->allocation,
      .OffsetInPages = map->offset / 4096,
      .SizeInPages = align64(map->size, 4096) / 4096,
      .Protection = wddm_gpu_va_protection(map->protection),
      .DriverProtection = map->driver_protection,
   };

   NTSTATUS status = device->adapter->cb.map_gpu_virtual_address(&args);
   if (NT_SUCCESS(status)) {
      *va = args.VirtualAddress;
      *paging_fence_value = args.PagingFenceValue;
   }
   return status;
}

uint32_t
wddm_update_gpu_va(const struct wddm_device *device,
                   const struct wddm_exec_context_virtual *ctx,
                   uint32_t fence_handle, uint64_t fence_value,
                   uint32_t num_ops, const struct wddm_gpu_va_update_op *ops)
{
   if (num_ops == 0)
      return STATUS_INVALID_PARAMETER;

   D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION stack_ops[8];
   D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *d3d_ops = stack_ops;
   if (num_ops > ARRAY_SIZE(stack_ops)) {
      d3d_ops = calloc(num_ops, sizeof(*d3d_ops));
      if (!d3d_ops)
         return STATUS_NO_MEMORY;
   } else {
      memset(stack_ops, 0, sizeof(stack_ops));
   }

   NTSTATUS status = STATUS_SUCCESS;
   for (uint32_t i = 0; i < num_ops; i++) {
      const struct wddm_gpu_va_update_op *op = &ops[i];
      D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *d3d_op = &d3d_ops[i];

      switch (op->type) {
      case WDDM_GPU_VA_UPDATE_MAP:
         d3d_op->OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP;
         d3d_op->Map.BaseAddress = op->map.base_address;
         d3d_op->Map.SizeInBytes = op->map.size;
         d3d_op->Map.hAllocation = op->map.allocation;
         d3d_op->Map.AllocationOffsetInBytes = op->map.allocation_offset;
         d3d_op->Map.AllocationSizeInBytes = op->map.allocation_size;
         break;
      case WDDM_GPU_VA_UPDATE_UNMAP:
         d3d_op->OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_UNMAP;
         d3d_op->Unmap.BaseAddress = op->unmap.base_address;
         d3d_op->Unmap.SizeInBytes = op->unmap.size;
         d3d_op->Unmap.Protection = wddm_gpu_va_protection(op->unmap.protection);
         break;
      case WDDM_GPU_VA_UPDATE_COPY:
         d3d_op->OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_COPY;
         d3d_op->Copy.SourceAddress = op->copy.src_address;
         d3d_op->Copy.SizeInBytes = op->copy.size;
         d3d_op->Copy.DestAddress = op->copy.dst_address;
         break;
      case WDDM_GPU_VA_UPDATE_MAP_PROTECT:
         d3d_op->OperationType = D3DDDI_UPDATEGPUVIRTUALADDRESS_MAP_PROTECT;
         d3d_op->MapProtect.BaseAddress = op->map_protect.base_address;
         d3d_op->MapProtect.SizeInBytes = op->map_protect.size;
         d3d_op->MapProtect.hAllocation = op->map_protect.allocation;
         d3d_op->MapProtect.AllocationOffsetInBytes = op->map_protect.allocation_offset;
         d3d_op->MapProtect.AllocationSizeInBytes = op->map_protect.allocation_size;
         d3d_op->MapProtect.Protection = wddm_gpu_va_protection(op->map_protect.protection);
         d3d_op->MapProtect.DriverProtection = op->map_protect.driver_protection;
         break;
      default:
         status = STATUS_INVALID_PARAMETER;
         break;
      }
      if (!NT_SUCCESS(status))
         break;
   }

   if (NT_SUCCESS(status)) {
      D3DKMT_UPDATEGPUVIRTUALADDRESS update = {
         .hDevice = device->handle,
         .hContext = ctx->kmt,
         .hFenceObject = fence_handle,
         .NumOperations = num_ops,
         .Operations = d3d_ops,
         .FenceValue = fence_value,
      };
      status = device->adapter->cb.update_gpu_virtual_address(&update);
   }

   if (d3d_ops != stack_ops)
      free(d3d_ops);
   return status;
}

static struct wddm_bo_open_info *
wddm_bo_open_info_alloc(uint32_t runtime_size, uint32_t res_size, uint32_t alloc_size, uint32_t num_allocs)
{
   const size_t header_size = sizeof(struct wddm_bo_open_info);

   const size_t runtime_off    = align64(header_size, 8);
   const size_t res_off        = align64(runtime_off + runtime_size, 8);
   const size_t alloc_off      = align64(res_off + res_size, 8);
   const size_t alloc_list_off = align64(alloc_off + alloc_size, 8);
   static_assert(sizeof(D3DDDI_OPENALLOCATIONINFO2) >= sizeof(D3DDDI_OPENALLOCATIONINFO));
   const size_t total          = alloc_list_off + sizeof(D3DDDI_OPENALLOCATIONINFO2) * num_allocs;

   struct wddm_bo_open_info *info = calloc(1, total);
   if (!info)
      return NULL;

   uint8_t *p = (uint8_t *)info;
   info->runtime_priv = runtime_size ? p + runtime_off : NULL;
   info->runtime_priv_size = runtime_size;
   info->res_priv = res_size ? p + res_off : NULL;
   info->res_priv_size = res_size;
   info->alloc_priv = alloc_size ? p + alloc_off : NULL;
   info->alloc_priv_size = alloc_size;
   info->open_alloc_info = num_allocs ? p + alloc_list_off : NULL;
   info->num_allocs = num_allocs;

   return info;
}

uint32_t
wddm_bo_open(const struct wddm_device *device, uint32_t kmt_handle,
             struct wddm_bo_open_info **open_info)
{
   D3DKMT_QUERYRESOURCEINFO query = {
      .hDevice = device->handle,
      .hGlobalShare = kmt_handle,
   };
   NTSTATUS status = device->adapter->cb.query_resource_info(&query);
   if (!NT_SUCCESS(status))
      return status;

   if (query.NumAllocations != 1)
      return STATUS_NOT_SUPPORTED;

   struct wddm_bo_open_info *info =
      wddm_bo_open_info_alloc(query.PrivateRuntimeDataSize,
                              query.ResourcePrivateDriverDataSize,
                              query.TotalPrivateDriverDataSize,
                              query.NumAllocations);
   if (!info)
      return STATUS_NO_MEMORY;

   D3DDDI_OPENALLOCATIONINFO *alloc_list = info->open_alloc_info;
   const uint32_t priv_per_alloc = query.TotalPrivateDriverDataSize / query.NumAllocations;
   for (uint32_t i = 0; i < query.NumAllocations; i++) {
      alloc_list[i].pPrivateDriverData = (void *)((uint8_t *)info->alloc_priv + priv_per_alloc * i);
      alloc_list[i].PrivateDriverDataSize = priv_per_alloc;
   }

   D3DKMT_OPENRESOURCE open = {
      .hDevice = device->handle,
      .hGlobalShare = kmt_handle,
      .NumAllocations = query.NumAllocations,
      .pOpenAllocationInfo = info->open_alloc_info,
      .pResourcePrivateDriverData = info->res_priv,
      .ResourcePrivateDriverDataSize = info->res_priv_size,
      .pPrivateRuntimeData = info->runtime_priv,
      .PrivateRuntimeDataSize = info->runtime_priv_size,
      .pTotalPrivateDriverDataBuffer = info->alloc_priv,
      .TotalPrivateDriverDataBufferSize = info->alloc_priv_size,
   };

   status = device->adapter->cb.open_resource(&open);
   if (!NT_SUCCESS(status)) {
      free(info);
      return status;
   }

   info->bo.resource.kmt.local = open.hResource;
   info->bo.resource.kmt.global = kmt_handle;
   info->bo.allocation = alloc_list[0].hAllocation;

   *open_info = info;
   return STATUS_SUCCESS;
}

uint32_t
wddm_bo_open_nt_handle(const struct wddm_device *device, uintptr_t nt_handle,
                       struct wddm_bo_open_info **open_info)
{
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE query = {
      .hDevice = device->handle,
      .hNtHandle = (HANDLE)nt_handle,
   };
   NTSTATUS status =
      device->adapter->cb.query_resource_info_from_nt_handle(&query);
   if (!NT_SUCCESS(status))
      return status;

   if (query.NumAllocations != 1)
      return STATUS_NOT_SUPPORTED;

   struct wddm_bo_open_info *info =
      wddm_bo_open_info_alloc(query.PrivateRuntimeDataSize,
                              query.ResourcePrivateDriverDataSize,
                              query.TotalPrivateDriverDataSize,
                              query.NumAllocations);
   if (!info)
      return STATUS_NO_MEMORY;

   D3DDDI_OPENALLOCATIONINFO2 *alloc_list = info->open_alloc_info;
   const uint32_t priv_per_alloc = query.TotalPrivateDriverDataSize / query.NumAllocations;
   for (uint32_t i = 0; i < query.NumAllocations; i++) {
      alloc_list[i].pPrivateDriverData = (void *)((uint8_t *)info->alloc_priv + priv_per_alloc * i);
      alloc_list[i].PrivateDriverDataSize = priv_per_alloc;
   }

   D3DKMT_OPENRESOURCEFROMNTHANDLE open = {
      .hDevice = device->handle,
      .hNtHandle = (HANDLE) nt_handle,
      .NumAllocations = query.NumAllocations,
      .pOpenAllocationInfo2 = info->open_alloc_info,
      .pResourcePrivateDriverData = info->res_priv,
      .ResourcePrivateDriverDataSize = info->res_priv_size,
      .pPrivateRuntimeData = info->runtime_priv,
      .PrivateRuntimeDataSize = info->runtime_priv_size,
      .pTotalPrivateDriverDataBuffer = info->alloc_priv,
      .TotalPrivateDriverDataBufferSize = info->alloc_priv_size,
   };

   status = device->adapter->cb.open_resource_from_nt_handle(&open);
   if (!NT_SUCCESS(status)) {
      free(info);
      return status;
   }

   info->bo.resource.kmt.local = open.hResource;
   info->bo.allocation = alloc_list[0].hAllocation;
   info->bo.keyed_mutex = open.hKeyedMutex;
   info->bo.legacy_fence = open.hSyncObject;

   *open_info = info;
   return STATUS_SUCCESS;
}

uint32_t
wddm_lock(struct wddm_device *device,
          const struct wddm_bo *bo, void **ptr)
{
   D3DKMT_LOCK2 lock = {
      .hDevice = device->handle,
      .hAllocation = bo->allocation,
   };
   NTSTATUS status = device->adapter->cb.lock2(&lock);
   if (!NT_SUCCESS(status))
      return status;
   *ptr = lock.pData;
   return STATUS_SUCCESS;
}

uint32_t
wddm_unlock(struct wddm_device *device,
            const struct wddm_bo *bo)
{
   D3DKMT_UNLOCK2 unlock = {
      .hDevice = device->handle,
      .hAllocation = bo->allocation,
   };
   return device->adapter->cb.unlock2(&unlock);
}

uint32_t
wddm_share_objects(const struct wddm_device *device,
                   const struct wddm_share_info *info,
                   uint32_t num_handles,
                   const uint32_t *handles,
                   uintptr_t *nt_handle)
{
#ifdef _WIN32
   UNICODE_STRING object_name;
   OBJECT_ATTRIBUTES attr;
   NTSTATUS status = wddm_init_object_attributes(info->name,
                                                 info->inherit_handle ? OBJ_INHERIT : 0,
                                                 info->security_descriptor,
                                                 &object_name, &attr);
   if (!NT_SUCCESS(status))
      return status;
   OBJECT_ATTRIBUTES *pattr = &attr;
#else
   /* WSL returns a file descriptor and ignores the attributes. */
   void *pattr = NULL;
   NTSTATUS status = STATUS_SUCCESS;
#endif
   HANDLE out = NULL;
   status = device->adapter->cb.share_objects(
      num_handles, (D3DKMT_HANDLE *) handles, pattr, info->access, &out);
   if (NT_SUCCESS(status))
      *nt_handle = (uintptr_t)out;
   return status;
}

uint32_t
wddm_get_device_state(const struct wddm_device *device)
{
   D3DKMT_GETDEVICESTATE state = {
      .hDevice = device->handle,
      .StateType = D3DKMT_DEVICESTATE_EXECUTION,
   };
   NTSTATUS status = device->adapter->cb.get_device_state(&state);
   if (!NT_SUCCESS(status))
      return status;
   if (state.ExecutionState != D3DKMT_DEVICEEXECUTION_ACTIVE)
      return STATUS_DEVICE_REMOVED;
   return status;
}

uint32_t
wddm_get_execution_state(const struct wddm_device *device,
                         enum wddm_execution_state *state)
{
   STATIC_ASSERT(WDDM_EXECUTION_STATE_ACTIVE == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_ACTIVE);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_RESET == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_RESET);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_HUNG == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_HUNG);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_STOPPED == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_STOPPED);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_ERROR_OUT_OF_MEMORY == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_ERROR_OUTOFMEMORY);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_ERROR_DMA_FAULT == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_ERROR_DMAFAULT);
   STATIC_ASSERT(WDDM_EXECUTION_STATE_ERROR_DMA_PAGE_FAULT == (enum wddm_execution_state)D3DKMT_DEVICEEXECUTION_ERROR_DMAPAGEFAULT);

   D3DKMT_GETDEVICESTATE args = {
      .hDevice = device->handle,
      .StateType = D3DKMT_DEVICESTATE_EXECUTION,
   };
   NTSTATUS status = device->adapter->cb.get_device_state(&args);
   if (NT_SUCCESS(status))
      *state = (enum wddm_execution_state)args.ExecutionState;
   return status;
}

uint32_t
wddm_get_page_fault_state(const struct wddm_device *device,
                          struct wddm_page_fault_state *fault)
{
   memset(fault, 0, sizeof(*fault));

   D3DKMT_GETDEVICESTATE args = {
      .hDevice = device->handle,
      .StateType = D3DKMT_DEVICESTATE_PAGE_FAULT,
   };
   NTSTATUS status = device->adapter->cb.get_device_state(&args);
   if (!NT_SUCCESS(status))
      return status;

   const D3DKMT_DEVICEPAGEFAULT_STATE *state = &args.PageFaultState;
   fault->address = state->FaultedVirtualAddress;
   fault->general_error_code = state->FaultErrorCode.GeneralErrorCode;
   fault->device_specific_code = state->FaultErrorCode.DeviceSpecificCode;
   fault->flags = (uint32_t)state->PageFaultFlags;
   fault->pipeline_stage = (uint32_t)state->FaultedPipelineStage;
   fault->bind_table_entry = state->FaultedBindTableEntry;
   fault->api_sequence_number = state->FaultedPrimitiveAPISequenceNumber;
   return status;
}
