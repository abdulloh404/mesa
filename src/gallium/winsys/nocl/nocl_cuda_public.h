/*
 * Copyright © 2025 Karol Herbst
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef __NOCL_DRM_PUBLIC_H__
#define __NOCL_DRM_PUBLIC_H__

#include <cudaTypedefs.h>

#include "pipe-loader/pipe_loader.h"

struct cuda_pipe_loader_device {
   struct pipe_loader_device base;
   CUdevice dev;
   int cuda_version;
};

extern struct cuda_symbol_table {
   PFN_cuArray3DCreate_v3020 cuArray3DCreate_v2;
   PFN_cuArrayDestroy_v2000 cuArrayDestroy;
   PFN_cuCtxCreate_v3020 cuCtxCreate_v2;
   PFN_cuCtxDestroy_v4000 cuCtxDestroy_v2;
   PFN_cuCtxSetCurrent_v4000 cuCtxSetCurrent;
   PFN_cuDeviceGet_v2000 cuDeviceGet;
   PFN_cuDeviceGetAttribute_v2000 cuDeviceGetAttribute;
   PFN_cuDeviceGetCount_v2000 cuDeviceGetCount;
   PFN_cuDeviceGetName_v2000 cuDeviceGetName;
   PFN_cuDeviceTotalMem_v3020 cuDeviceTotalMem_v2;
   PFN_cuDriverGetVersion_v2020 cuDriverGetVersion;
   PFN_cuEventCreate_v2000 cuEventCreate;
   PFN_cuEventDestroy_v4000 cuEventDestroy_v2;
   PFN_cuEventElapsedTime_v2000 cuEventElapsedTime_v1;
   PFN_cuEventRecord_v2000 cuEventRecord;
   PFN_cuEventSynchronize_v2000 cuEventSynchronize;
   PFN_cuFuncGetAttribute_v2020 cuFuncGetAttribute;
   PFN_cuGetErrorString_v6000 cuGetErrorString;
   PFN_cuGetProcAddress_v12000 cuGetProcAddress_v2;
   PFN_cuInit_v2000 cuInit;
   PFN_cuLaunchKernel_v4000 cuLaunchKernel;
   PFN_cuLinkAddData_v6050 cuLinkAddData_v2;
   PFN_cuLinkComplete_v5050 cuLinkComplete;
   PFN_cuLinkCreate_v6050 cuLinkCreate_v2;
   PFN_cuLinkDestroy_v5050 cuLinkDestroy;
   PFN_cuMemAlloc_v3020 cuMemAlloc_v2;
   PFN_cuMemAllocHost_v3020 cuMemAllocHost_v2;
   PFN_cuMemcpy_v4000 cuMemcpy;
   PFN_cuMemcpy3D_v3020 cuMemcpy3D_v2;
   PFN_cuMemcpy3DAsync_v3020 cuMemcpy3DAsync_v2;
   PFN_cuMemcpyAsync_v4000 cuMemcpyAsync;
   PFN_cuMemcpyDtoHAsync_v3020 cuMemcpyDtoHAsync_v2;
   PFN_cuMemcpyHtoD_v3020 cuMemcpyHtoD_v2;
   PFN_cuMemFree_v3020 cuMemFree_v2;
   PFN_cuMemFreeHost_v2000 cuMemFreeHost;
   PFN_cuMemsetD8Async_v3020 cuMemsetD8Async;
   PFN_cuMemsetD16Async_v3020 cuMemsetD16Async;
   PFN_cuMemsetD32Async_v3020 cuMemsetD32Async;
   PFN_cuModuleGetFunction_v2000 cuModuleGetFunction;
   PFN_cuModuleGetTexRef_v2000 cuModuleGetTexRef;
   PFN_cuModuleGetSurfRef_v3000 cuModuleGetSurfRef;
   PFN_cuModuleLoadDataEx_v2010 cuModuleLoadDataEx;
   PFN_cuModuleUnload_v2000 cuModuleUnload;
   PFN_cuStreamDestroy_v4000 cuStreamDestroy_v2;
   PFN_cuStreamSynchronize_v2000 cuStreamSynchronize;
   PFN_cuSurfRefSetArray_v3000 cuSurfRefSetArray;
   PFN_cuTexRefSetAddress_v3020 cuTexRefSetAddress_v2;
   PFN_cuTexRefSetArray_v2000 cuTexRefSetArray;
   PFN_cuTexRefSetFormat_v2000 cuTexRefSetFormat;
#if CUDA_VERSION >= 11040
   PFN_cuDeviceGetUuid_v11040 cuDeviceGetUuid_v2;
#endif
#if CUDA_VERSION >= 12090
   PFN_cuLogsRegisterCallback_v12090 cuLogsRegisterCallback;
   PFN_cuLogsUnregisterCallback_v12090 cuLogsUnregisterCallback;
#endif
   bool all_required_available;
} nocl_dispatch;

typedef int CUdevice;
struct pipe_screen *nocl_create_screen(struct cuda_pipe_loader_device *dev);

#endif /* __NOCL_DRM_PUBLIC_H__ */
