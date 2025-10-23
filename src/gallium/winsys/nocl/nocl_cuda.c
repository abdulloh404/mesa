/*
 * Copyright © 2025 Karol Herbst
 *
 * SPDX-License-Identifier: MIT
 */

#include "pipe-loader/pipe_loader.h"
#include "pipe-loader/pipe_loader_priv.h"
#include "target-helpers/inline_debug_helper.h"
#include "util/u_dl.h"
#include "util/u_memory.h"

#include "cuda.h"
#include "nocl_cuda_public.h"


#define cuda_err(err) if (err) {                  \
   const char *err_str;                           \
   nocl_dispatch.cuGetErrorString(err, &err_str); \
   printf("CUDA returned error: %s\n", err_str);  \
   return 0; \
}

static struct driOptionDescription nocl_dri_conf = {};
static struct util_dl_library *libcuda = NULL;
struct cuda_symbol_table nocl_dispatch = {};

static struct pipe_screen *
nocl_loader_create_screen(struct pipe_loader_device *dev,
                           const struct pipe_screen_config *config,
                           bool sw_vk)
{
   struct cuda_pipe_loader_device *cuda_dev = (struct cuda_pipe_loader_device *)dev;
   struct pipe_screen *pscreen = nocl_create_screen(cuda_dev);
   return pscreen ? debug_screen_wrap(pscreen) : NULL;
}

static const struct driOptionDescription *
nocl_get_driconf(struct pipe_loader_device *dev, unsigned *count)
{
   *count = 0;
   return &nocl_dri_conf;
}

static void
nocl_release(struct pipe_loader_device **dev)
{
   struct cuda_pipe_loader_device *cuda_dev = (struct cuda_pipe_loader_device *)*dev;
   FREE(cuda_dev);
}

static struct pipe_loader_ops cuda_loader_ops = {
   .create_screen = nocl_loader_create_screen,
   .release = nocl_release,
   .get_driconf = nocl_get_driconf,
};

static int32_t faked_version = 0;

static bool
nocl_load_pfn(const char *name, void **pfn, int version)
{
   if (version > faked_version) {
      *pfn = NULL;
      return false;
   }

   CUdriverProcAddressQueryResult proc_result;
   CUresult res = nocl_dispatch.cuGetProcAddress_v2(name, pfn, version, CU_GET_PROC_ADDRESS_LEGACY_STREAM, &proc_result);
   bool success = res == CUDA_SUCCESS && proc_result == CU_GET_PROC_ADDRESS_SUCCESS;
   /* Probably always NULL on errors but let's be sure */
   if (!success)
      *pfn = NULL;
   return success;
}

int
pipe_loader_cuda_probe(struct pipe_loader_device **devs, int ndev)
{
   if (!libcuda) {
      UNUSED void *func = NULL;
      faked_version = debug_get_num_option("NOCL_API_TARGET", INT32_MAX);
      libcuda = util_dl_open("libcuda.so");
      if (!libcuda)
         return 0;

      /* Needs 12.0 */
      nocl_dispatch.cuGetProcAddress_v2 = (void*)util_dl_get_proc_address(libcuda, "cuGetProcAddress_v2");
      if (!nocl_dispatch.cuGetProcAddress_v2) {
         return 0;
      }

      bool success = true;
      success &= nocl_load_pfn("cuArray3DCreate",           (void**)&nocl_dispatch.cuArray3DCreate_v2,         3020);
      success &= nocl_load_pfn("cuArrayDestroy",            (void**)&nocl_dispatch.cuArrayDestroy,             2000);
      success &= nocl_load_pfn("cuCtxCreate",               (void**)&nocl_dispatch.cuCtxCreate_v2,             3020);
      success &= nocl_load_pfn("cuCtxDestroy",              (void**)&nocl_dispatch.cuCtxDestroy_v2,            4000);
      success &= nocl_load_pfn("cuCtxSetCurrent",           (void**)&nocl_dispatch.cuCtxSetCurrent,            4000);
      success &= nocl_load_pfn("cuDeviceGet",               (void**)&nocl_dispatch.cuDeviceGet,                2000);
      success &= nocl_load_pfn("cuDeviceGetAttribute",      (void**)&nocl_dispatch.cuDeviceGetAttribute,       2000);
      success &= nocl_load_pfn("cuDeviceGetCount",          (void**)&nocl_dispatch.cuDeviceGetCount,           2000);
      success &= nocl_load_pfn("cuDeviceGetName",           (void**)&nocl_dispatch.cuDeviceGetName,            2000);
      success &= nocl_load_pfn("cuDeviceTotalMem",          (void**)&nocl_dispatch.cuDeviceTotalMem_v2,        3020);
      success &= nocl_load_pfn("cuDriverGetVersion",        (void**)&nocl_dispatch.cuDriverGetVersion,         2020);
      success &= nocl_load_pfn("cuEventCreate",             (void**)&nocl_dispatch.cuEventCreate,              2000);
      success &= nocl_load_pfn("cuEventDestroy",            (void**)&nocl_dispatch.cuEventDestroy_v2,          4000);
      success &= nocl_load_pfn("cuEventElapsedTime",        (void**)&nocl_dispatch.cuEventElapsedTime_v1,      2000);
      success &= nocl_load_pfn("cuEventRecord",             (void**)&nocl_dispatch.cuEventRecord,              2000);
      success &= nocl_load_pfn("cuEventSynchronize",        (void**)&nocl_dispatch.cuEventSynchronize,         2000);
      success &= nocl_load_pfn("cuFuncGetAttribute",        (void**)&nocl_dispatch.cuFuncGetAttribute,         2020);
      success &= nocl_load_pfn("cuGetErrorString",          (void**)&nocl_dispatch.cuGetErrorString,           6000);
      success &= nocl_load_pfn("cuInit",                    (void**)&nocl_dispatch.cuInit,                     2000);
      success &= nocl_load_pfn("cuLaunchKernel",            (void**)&nocl_dispatch.cuLaunchKernel,             4000);
      success &= nocl_load_pfn("cuLinkAddData",             (void**)&nocl_dispatch.cuLinkAddData_v2,           6050);
      success &= nocl_load_pfn("cuLinkComplete",            (void**)&nocl_dispatch.cuLinkComplete,             5050);
      success &= nocl_load_pfn("cuLinkCreate",              (void**)&nocl_dispatch.cuLinkCreate_v2,            6050);
      success &= nocl_load_pfn("cuLinkDestroy",             (void**)&nocl_dispatch.cuLinkDestroy,              5050);
      success &= nocl_load_pfn("cuMemAlloc",                (void**)&nocl_dispatch.cuMemAlloc_v2,              3020);
      success &= nocl_load_pfn("cuMemAllocHost",            (void**)&nocl_dispatch.cuMemAllocHost_v2,          3020);
      success &= nocl_load_pfn("cuMemcpy",                  (void**)&nocl_dispatch.cuMemcpy,                   4000);
      success &= nocl_load_pfn("cuMemcpy3D",                (void**)&nocl_dispatch.cuMemcpy3D_v2,              3020);
      success &= nocl_load_pfn("cuMemcpy3DAsync",           (void**)&nocl_dispatch.cuMemcpy3DAsync_v2,         3020);
      success &= nocl_load_pfn("cuMemcpyAsync",             (void**)&nocl_dispatch.cuMemcpyAsync,              4000);
      success &= nocl_load_pfn("cuMemcpyDtoHAsync",         (void**)&nocl_dispatch.cuMemcpyDtoHAsync_v2,       3020);
      success &= nocl_load_pfn("cuMemcpyHtoD",              (void**)&nocl_dispatch.cuMemcpyHtoD_v2,            3020);
      success &= nocl_load_pfn("cuMemFree",                 (void**)&nocl_dispatch.cuMemFree_v2,               3020);
      success &= nocl_load_pfn("cuMemFreeHost",             (void**)&nocl_dispatch.cuMemFreeHost,              2000);
      success &= nocl_load_pfn("cuMemsetD8Async",           (void**)&nocl_dispatch.cuMemsetD8Async,            3020);
      success &= nocl_load_pfn("cuMemsetD16Async",          (void**)&nocl_dispatch.cuMemsetD16Async,           3020);
      success &= nocl_load_pfn("cuMemsetD32Async",          (void**)&nocl_dispatch.cuMemsetD32Async,           3020);
      success &= nocl_load_pfn("cuModuleGetFunction",       (void**)&nocl_dispatch.cuModuleGetFunction,        2000);
      success &= nocl_load_pfn("cuModuleGetTexRef",         (void**)&nocl_dispatch.cuModuleGetTexRef,          2000);
      success &= nocl_load_pfn("cuModuleGetSurfRef",        (void**)&nocl_dispatch.cuModuleGetSurfRef,         3000);
      success &= nocl_load_pfn("cuModuleLoadDataEx",        (void**)&nocl_dispatch.cuModuleLoadDataEx,         2010);
      success &= nocl_load_pfn("cuModuleUnload",            (void**)&nocl_dispatch.cuModuleUnload,             2000);
      success &= nocl_load_pfn("cuStreamDestroy",           (void**)&nocl_dispatch.cuStreamDestroy_v2,         4000);
      success &= nocl_load_pfn("cuStreamSynchronize",       (void**)&nocl_dispatch.cuStreamSynchronize,        2000);
      success &= nocl_load_pfn("cuSurfRefSetArray",         (void**)&nocl_dispatch.cuSurfRefSetArray,          3000);
      success &= nocl_load_pfn("cuTexRefSetAddress",        (void**)&nocl_dispatch.cuTexRefSetAddress_v2,      3020);
      success &= nocl_load_pfn("cuTexRefSetArray",          (void**)&nocl_dispatch.cuTexRefSetArray,           2000);
      success &= nocl_load_pfn("cuTexRefSetFormat",         (void**)&nocl_dispatch.cuTexRefSetFormat,          2000);
      if (!success)
         return 0;

      /* Only documented difference appears to be that v2 won't return errors on previous async
       * commands, so just overwrite the previously fetched pointer */
      nocl_load_pfn("cuEventElapsedTime",                   &func,                                            12080);
      if (func)
         nocl_dispatch.cuEventElapsedTime_v1 = func;

      nocl_dispatch.all_required_available = true;
#if CUDA_VERSION >= 11040
      success &= nocl_load_pfn("cuDeviceGetUuid",           (void**)&nocl_dispatch.cuDeviceGetUuid_v2,        11040);
#endif
#if CUDA_VERSION >= 12090
      nocl_load_pfn("cuLogsRegisterCallback",               (void**)&nocl_dispatch.cuLogsRegisterCallback,    12090);
      nocl_load_pfn("cuLogsUnregisterCallback",             (void**)&nocl_dispatch.cuLogsUnregisterCallback,  12090);
#endif
   }

   if (!nocl_dispatch.all_required_available)
      return 0;

   int driver_version;
   CUresult res = nocl_dispatch.cuInit(0);
   cuda_err(res);

   res = nocl_dispatch.cuDriverGetVersion(&driver_version);
   /* Our highest version requirement across all required APIs */
   if (driver_version < 8000)
      return 0;

   if (!ndev) {
      res = nocl_dispatch.cuDeviceGetCount(&ndev);
      cuda_err(res);
      return ndev;
   }

   if (!devs)
      return 0;

   int cnt;
   res = nocl_dispatch.cuDeviceGetCount(&cnt);
   cuda_err(res);
   for (int i = 0; i < ndev; i++) {
      if (i >= cnt)
         return i;

      CUdevice cuda_dev;
      res = nocl_dispatch.cuDeviceGet(&cuda_dev, i);
      if (res)
        return i;

      int pci_device_id;
#if CUDA_VERSION >= 12080
      res = nocl_dispatch.cuDeviceGetAttribute(&pci_device_id, CU_DEVICE_ATTRIBUTE_GPU_PCI_DEVICE_ID, cuda_dev);
      cuda_err(res);
#else
      /* TODO: we might need to get the device id from somewhere, but so far
       * nothing needs it */
      pci_device_id = 0x10de;
#endif

      struct cuda_pipe_loader_device *dev = CALLOC_STRUCT(cuda_pipe_loader_device);
      *dev = (struct cuda_pipe_loader_device) {
         .base = {
            .driver_name = "nocl",
            .ops = &cuda_loader_ops,
            /* TODO: tegra */
            .type = PIPE_LOADER_DEVICE_PCI,
            .u.pci.chip_id = ((unsigned int)pci_device_id) >> 16,
            .u.pci.vendor_id = pci_device_id & 0xffff,
         },
         .dev = cuda_dev,
         .cuda_version = driver_version,
      };

      devs[i] = &dev->base;
   }

   return ndev;
}
