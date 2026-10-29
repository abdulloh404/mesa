/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_NVX_H
#define RADV_NVX_H

#include "c11/threads.h"
#include "util/u_dynarray.h"
#include "vk_object.h"

struct ptx_module;
struct radeon_winsys_bo;
struct radv_device;

/* One image view handle: a 32-bit handle is the slot index, a 64-bit handle its address. */
struct radv_nvx_slot {
   uint32_t image_desc[8];
   uint32_t sampler_desc[4];
   uint32_t log2_bpp;
   uint32_t pad0[3];
   uint32_t raw_desc[8];
   uint32_t pad1[8];
};

struct radv_nvx_push {
   uint64_t kernarg_va;
   uint64_t pool_va;
   uint64_t module_data_va;
};

struct radv_cu_module {
   struct vk_object_base base;

   struct ptx_module *ptx;
   bool use_64bit_texturing;
   struct radeon_winsys_bo *data_bo;
   uint64_t data_va;
};

struct radv_cu_pipeline {
   uint32_t block_dim[3];
   uint32_t shared_mem_bytes;
   VkPipeline pipeline;
};

struct radv_cu_function {
   struct vk_object_base base;

   struct radv_cu_module *module;
   int entry;
   uint32_t num_params;
   uint32_t params_size;
   uint32_t shared_size;
   mtx_t lock;
   struct util_dynarray pipelines;
};

struct radv_nvx_state {
   VkPipelineLayout layout;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(radv_cu_module, base, VkCuModuleNVX, VK_OBJECT_TYPE_CU_MODULE_NVX)
VK_DEFINE_NONDISP_HANDLE_CASTS(radv_cu_function, base, VkCuFunctionNVX, VK_OBJECT_TYPE_CU_FUNCTION_NVX)

VkResult radv_nvx_device_init(struct radv_device *device);
void radv_nvx_device_finish(struct radv_device *device);

#endif
