/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_NVX_H
#define RADV_NVX_H

#include "c11/threads.h"
#include "util/bitset.h"
#include "util/hash_table.h"
#include "util/u_dynarray.h"
#include "vk_object.h"

struct ptx_module;
struct radeon_winsys_bo;
struct radv_device;
struct radv_image_view;
struct radv_sampler;

#define RADV_NVX_POOL_SLOTS 4096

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

struct radv_nvx_slot_key {
   const struct radv_image_view *view;
   const struct radv_sampler *sampler;
   VkDescriptorType type;
   uint32_t image_slot, sampler_slot;
};

struct radv_nvx_handle_pool {
   struct radeon_winsys_bo *bo;
   struct radv_nvx_slot *map;
   uint64_t va;
   BITSET_DECLARE(used, RADV_NVX_POOL_SLOTS);
   struct radv_nvx_slot_key *keys[RADV_NVX_POOL_SLOTS];
   struct hash_table *by_key;
   mtx_t lock;
};

struct radv_nvx_state {
   VkPipelineLayout layout;
   struct radv_nvx_handle_pool pool;
};

void radv_nvx_release_view_slots(struct radv_device *device, struct radv_image_view *iview);

VK_DEFINE_NONDISP_HANDLE_CASTS(radv_cu_module, base, VkCuModuleNVX, VK_OBJECT_TYPE_CU_MODULE_NVX)
VK_DEFINE_NONDISP_HANDLE_CASTS(radv_cu_function, base, VkCuFunctionNVX, VK_OBJECT_TYPE_CU_FUNCTION_NVX)

VkResult radv_nvx_device_init(struct radv_device *device);
void radv_nvx_device_finish(struct radv_device *device);

#endif
