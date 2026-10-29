/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>

#include "radv_nvx.h"

#include "radv_buffer.h"
#include "radv_cmd_buffer.h"
#include "radv_device.h"
#include "radv_entrypoints.h"
#include "radv_physical_device.h"

#include "compiler/ptx/ptx.h"
#include "meta/radv_meta.h"
#include "nir/radv_nir.h"
#include "util/log.h"
#include "util/u_atomic.h"
#include "util/u_debug.h"
#include "util/u_math.h"
#include "nir_builder.h"
#include "vk_log.h"
#include "vk_shader_module.h"

#define CU_LAUNCH_PARAM_END            ((const void *)0x00)
#define CU_LAUNCH_PARAM_BUFFER_POINTER ((const void *)0x01)
#define CU_LAUNCH_PARAM_BUFFER_SIZE    ((const void *)0x02)

static void
dump_file(const char *dir, const char *name, const void *data, size_t size)
{
   char path[PATH_MAX];
   snprintf(path, sizeof(path), "%s/%s", dir, name);
   FILE *f = fopen(path, "wb");
   if (!f)
      return;
   fwrite(data, 1, size, f);
   fclose(f);
   mesa_logi("vkCreateCuModuleNVX: wrote %s", path);
}

static void
radv_nvx_dump_module(const void *data, size_t size, const char *text, size_t len)
{
   if (!(ptx_debug_flags() & PTX_DEBUG_DUMP))
      return;

   static uint32_t counter;
   uint32_t idx = p_atomic_inc_return(&counter) - 1;
   char dir[PATH_MAX];
   char name[64];

   snprintf(dir, sizeof(dir), "%s/ptx_dumps_%d", debug_get_option("HOME", "."), getpid());
   mkdir(dir, 0775);
   snprintf(name, sizeof(name), "cumodule_%03u.fatbin", idx);
   dump_file(dir, name, data, size);
   if (text) {
      snprintf(name, sizeof(name), "cumodule_%03u.ptx", idx);
      dump_file(dir, name, text, len);
   }
}

static uint32_t
radv_ptx_hw_features(const struct radv_physical_device *pdev)
{
   const struct radeon_info *info = &pdev->info;
   uint32_t features = 0;

   if (info->compiler_info.has_accelerated_dot_product)
      features |= PTX_HW_DOT4_8BIT | PTX_HW_DOT2_16BIT | PTX_HW_F16_DOT2;
   if (info->compiler_info.has_packed_math_16bit)
      features |= PTX_HW_PACKED_FP16;
   if (info->gfx_level >= GFX11)
      features |= PTX_HW_FLOAT_ATOMICS | PTX_HW_CMAT_F16;
   if (info->gfx_level >= GFX11_7)
      features |= PTX_HW_FP8 | PTX_HW_CMAT_FP8;
   if (info->gfx_level >= GFX12)
      features |= PTX_HW_FP8_DOT4;

   return features;
}

static nir_def *
radv_ptx_byte_perm(nir_builder *b, nir_def *hi, nir_def *lo, nir_def *sel)
{
   return nir_byte_perm_amd(b, hi, lo, sel);
}

static enum ptx_cmat_lane_layout
radv_ptx_cmat_lane_layout(const struct radv_physical_device *pdev)
{
   if (pdev->info.gfx_level >= GFX11_7)
      return PTX_CMAT_LANES_AMD_GFX12;
   if (pdev->info.gfx_level >= GFX11)
      return PTX_CMAT_LANES_AMD_GFX11;
   return PTX_CMAT_LANES_UNKNOWN;
}

static unsigned
radv_nvx_wave_size(const struct radv_physical_device *pdev)
{
   return pdev->info.gfx_level >= GFX10 ? 32 : pdev->cs_wave_size;
}

static void
nvx_shared_var_info(const struct glsl_type *type, unsigned *size, unsigned *align)
{
   uint32_t comp_size = glsl_type_is_boolean(type) ? 4 : glsl_get_bit_size(type) / 8;
   *size = comp_size * glsl_get_vector_elements(type);
   *align = comp_size;
}

static void
dump_nir(nir_shader *nir, const char *after)
{
   if (!(ptx_debug_flags() & PTX_DEBUG_NIR))
      return;
   fprintf(stderr, "NIR after %s:\n", after);
   nir_print_shader(nir, stderr);
}

static nir_shader *
radv_cu_function_to_nir(struct radv_device *device, struct radv_cu_function *func, const uint32_t block_dim[3],
                        uint32_t shared_mem_bytes, bool probe)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct ptx_to_nir_options opts = {
      .hw_features = radv_ptx_hw_features(pdev),
      .subgroup_size = radv_nvx_wave_size(pdev),
      .block_threads = block_dim[0] * block_dim[1] * block_dim[2],
      .dynamic_shared_bytes = shared_mem_bytes,
      .probe = probe,
      .max_shared_bytes = pdev->info.compiler_info.lds_size_per_workgroup,
      .cmat_lane_layout = radv_ptx_cmat_lane_layout(pdev),
      .byte_perm = pdev->info.gfx_level >= GFX8 ? radv_ptx_byte_perm : NULL,
   };
   const char *name = ptx_module_entry_name(func->module->ptx, func->entry);
   nir_shader *nir =
      ptx_to_nir(func->module->ptx, name, &opts, &device->compiler_info.nir_options[MESA_SHADER_COMPUTE]);
   if (!nir) {
      mesa_logw("vkCreateCuFunctionNVX: cannot compile entry %s", name);
      return NULL;
   }
   if (probe)
      return nir;

   radv_nir_lower_ptx(nir, func->module->use_64bit_texturing);
   nir->info.stage = MESA_SHADER_COMPUTE;
   nir->num_uniforms = 0;
   nir_validate_shader(nir, "after radv_nir_lower_ptx");
   if (nir->info.cs.has_cooperative_matrix &&
       radv_nir_lower_cooperative_matrix(nir, pdev->info.gfx_level, radv_nvx_wave_size(pdev))) {
      nir_validate_shader(nir, "after radv_nir_lower_cooperative_matrix");
      NIR_PASS(_, nir, nir_opt_dce);
      NIR_PASS(_, nir, nir_lower_vars_to_ssa);
      NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_function_temp, NULL);
      dump_nir(nir, "radv_nir_lower_cooperative_matrix");
   }
   NIR_PASS(_, nir, nir_lower_vars_to_explicit_types, nir_var_mem_shared, nvx_shared_var_info);
   NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_shared, nir_address_format_32bit_offset);
   dump_nir(nir, "radv_nir_lower_ptx");
   return nir;
}

VKAPI_ATTR VkResult VKAPI_CALL
radv_CreateCuModuleNVX(VkDevice _device, const VkCuModuleCreateInfoNVX *pCreateInfo,
                       const VkAllocationCallbacks *pAllocator, VkCuModuleNVX *pModule)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VkResult result;

   struct radv_cu_module *module =
      vk_object_zalloc(&device->vk, pAllocator, sizeof(*module), VK_OBJECT_TYPE_CU_MODULE_NVX);
   if (!module)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   const VkCuModuleTexturingModeCreateInfoNVX *texturing =
      vk_find_struct_const(pCreateInfo->pNext, CU_MODULE_TEXTURING_MODE_CREATE_INFO_NVX);
   module->use_64bit_texturing = texturing && texturing->use64bitTexturing;

   char *text = NULL;
   size_t len = 0;
   uint32_t sm = 0;
   enum ptx_fatbin_status status = ptx_fatbin_extract(pCreateInfo->pData, pCreateInfo->dataSize, &text, &len, &sm);
   radv_nvx_dump_module(pCreateInfo->pData, pCreateInfo->dataSize, text, len);
   if (status != PTX_FATBIN_OK) {
      result =
         vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED, "vkCreateCuModuleNVX: %s", ptx_fatbin_status_string(status));
      goto fail;
   }

   module->ptx = ptx_module_parse(text, len);
   if (!module->ptx) {
      result = vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED, "vkCreateCuModuleNVX: failed to parse PTX");
      goto fail;
   }
   free(text);
   text = NULL;

   size_t data_size = ptx_module_data_size(module->ptx);
   if (data_size) {
      result = radv_bo_create(device, NULL, data_size, 4096, RADEON_DOMAIN_VRAM,
                              RADEON_FLAG_CPU_ACCESS | RADEON_FLAG_NO_INTERPROCESS_SHARING, RADV_BO_PRIORITY_SHADER, 0,
                              true, &module->data_bo);
      if (result != VK_SUCCESS)
         goto fail;
      void *map = radv_buffer_map(device->ws, module->data_bo);
      ptx_module_write_data(module->ptx, map);
      device->ws->buffer_unmap(device->ws, module->data_bo, false);
      module->data_va = radv_buffer_get_va(module->data_bo);
   }

   *pModule = radv_cu_module_to_handle(module);
   return VK_SUCCESS;

fail:
   free(text);
   ptx_module_destroy(module->ptx);
   vk_object_free(&device->vk, pAllocator, module);
   return result;
}

VKAPI_ATTR void VKAPI_CALL
radv_DestroyCuModuleNVX(VkDevice _device, VkCuModuleNVX _module, const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VK_FROM_HANDLE(radv_cu_module, module, _module);

   if (!module)
      return;

   if (module->data_bo)
      radv_bo_destroy(device, NULL, module->data_bo);
   ptx_module_destroy(module->ptx);
   vk_object_free(&device->vk, pAllocator, module);
}

VKAPI_ATTR VkResult VKAPI_CALL
radv_CreateCuFunctionNVX(VkDevice _device, const VkCuFunctionCreateInfoNVX *pCreateInfo,
                         const VkAllocationCallbacks *pAllocator, VkCuFunctionNVX *pFunction)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VK_FROM_HANDLE(radv_cu_module, module, pCreateInfo->module);

   int entry = ptx_module_find_entry(module->ptx, pCreateInfo->pName);
   if (entry < 0)
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED, "vkCreateCuFunctionNVX: no entry point named %s",
                       pCreateInfo->pName);

   struct radv_cu_function *func =
      vk_object_zalloc(&device->vk, pAllocator, sizeof(*func), VK_OBJECT_TYPE_CU_FUNCTION_NVX);
   if (!func)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   func->module = module;
   func->entry = entry;
   func->num_params = ptx_entry_num_params(module->ptx, entry);
   func->params_size = ptx_entry_params_size(module->ptx, entry);
   func->shared_size = ptx_entry_shared_size(module->ptx, entry);
   mtx_init(&func->lock, mtx_plain);
   util_dynarray_init(&func->pipelines, NULL);

   const uint32_t probe_block[3] = {32, 1, 1};
   nir_shader *nir = radv_cu_function_to_nir(device, func, probe_block, 0, true);
   if (!nir) {
      mtx_destroy(&func->lock);
      vk_object_free(&device->vk, pAllocator, func);
      return vk_errorf(device, VK_ERROR_INITIALIZATION_FAILED, "vkCreateCuFunctionNVX: unsupported PTX in %s",
                       pCreateInfo->pName);
   }
   ralloc_free(nir);

   *pFunction = radv_cu_function_to_handle(func);
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
radv_DestroyCuFunctionNVX(VkDevice _device, VkCuFunctionNVX _function, const VkAllocationCallbacks *pAllocator)
{
   VK_FROM_HANDLE(radv_device, device, _device);
   VK_FROM_HANDLE(radv_cu_function, func, _function);

   if (!func)
      return;

   util_dynarray_foreach (&func->pipelines, struct radv_cu_pipeline, p)
      device->vk.dispatch_table.DestroyPipeline(_device, p->pipeline, NULL);
   util_dynarray_fini(&func->pipelines);
   mtx_destroy(&func->lock);
   vk_object_free(&device->vk, pAllocator, func);
}

static VkResult
radv_cu_function_get_pipeline_locked(struct radv_device *device, struct radv_cu_function *func,
                                     const uint32_t block_dim[3], uint32_t shared_mem_bytes, VkPipeline *out)
{
   util_dynarray_foreach (&func->pipelines, struct radv_cu_pipeline, p) {
      if (memcmp(p->block_dim, block_dim, sizeof(p->block_dim)) == 0 && p->shared_mem_bytes == shared_mem_bytes) {
         *out = p->pipeline;
         return VK_SUCCESS;
      }
   }

   nir_shader *nir = radv_cu_function_to_nir(device, func, block_dim, shared_mem_bytes, false);
   if (!nir)
      return VK_ERROR_INITIALIZATION_FAILED;

   for (unsigned i = 0; i < 3; i++)
      nir->info.workgroup_size[i] = block_dim[i];
   nir->info.workgroup_size_variable = false;

   const struct radv_physical_device *pdev = radv_device_physical(device);
   const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo subgroup_size = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
      .requiredSubgroupSize = radv_nvx_wave_size(pdev),
   };
   const VkComputePipelineCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage =
         {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = pdev->info.gfx_level >= GFX10 ? &subgroup_size : NULL,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = vk_shader_module_handle_from_nir(nir),
            .pName = "main",
         },
      .layout = device->nvx.layout,
   };

   VkPipeline pipeline;
   VkResult result = device->vk.dispatch_table.CreateComputePipelines(radv_device_to_handle(device), VK_NULL_HANDLE, 1,
                                                                      &info, NULL, &pipeline);
   ralloc_free(nir);
   if (result != VK_SUCCESS)
      return result;

   struct radv_cu_pipeline entry = {
      .block_dim = {block_dim[0], block_dim[1], block_dim[2]},
      .shared_mem_bytes = shared_mem_bytes,
      .pipeline = pipeline,
   };
   util_dynarray_append_typed(&func->pipelines, struct radv_cu_pipeline, entry);
   *out = pipeline;
   return VK_SUCCESS;
}

static VkResult
radv_cu_function_get_pipeline(struct radv_device *device, struct radv_cu_function *func, const uint32_t block_dim[3],
                              uint32_t shared_mem_bytes, VkPipeline *out)
{
   mtx_lock(&func->lock);
   VkResult result = radv_cu_function_get_pipeline_locked(device, func, block_dim, shared_mem_bytes, out);
   mtx_unlock(&func->lock);
   return result;
}

static bool
parse_extras(const VkCuLaunchInfoNVX *info, const void **buffer, size_t *buffer_size)
{
   *buffer = NULL;
   *buffer_size = 0;
   if (!info->extraCount || !info->pExtras)
      return false;

   const void *const *extra = info->pExtras;
   while (*extra != CU_LAUNCH_PARAM_END) {
      if (*extra == CU_LAUNCH_PARAM_BUFFER_POINTER) {
         extra++;
         *buffer = *extra;
      } else if (*extra == CU_LAUNCH_PARAM_BUFFER_SIZE) {
         extra++;
         *buffer_size = *(const size_t *)*extra;
      }
      extra++;
   }
   return *buffer != NULL && *buffer_size != 0;
}

VKAPI_ATTR void VKAPI_CALL
radv_CmdCuLaunchKernelNVX(VkCommandBuffer commandBuffer, const VkCuLaunchInfoNVX *pLaunchInfo)
{
   VK_FROM_HANDLE(radv_cmd_buffer, cmd_buffer, commandBuffer);
   VK_FROM_HANDLE(radv_cu_function, func, pLaunchInfo->function);
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);

   const uint32_t block_dim[3] = {pLaunchInfo->blockDimX, pLaunchInfo->blockDimY, pLaunchInfo->blockDimZ};
   const uint64_t threads = (uint64_t)block_dim[0] * block_dim[1] * block_dim[2];
   if (!block_dim[0] || !block_dim[1] || !block_dim[2] || threads > 1024 || !pLaunchInfo->gridDimX ||
       !pLaunchInfo->gridDimY || !pLaunchInfo->gridDimZ) {
      mesa_loge("radv: vkCmdCuLaunchKernelNVX: invalid grid %ux%ux%u / block %ux%ux%u", pLaunchInfo->gridDimX,
                pLaunchInfo->gridDimY, pLaunchInfo->gridDimZ, block_dim[0], block_dim[1], block_dim[2]);
      return;
   }

   const struct radv_physical_device *pdev = radv_device_physical(device);
   const uint64_t shared_total = (uint64_t)func->shared_size + pLaunchInfo->sharedMemBytes;
   if (shared_total > pdev->vk.properties.maxComputeSharedMemorySize) {
      mesa_loge("radv: vkCmdCuLaunchKernelNVX: %" PRIu64 " bytes of shared memory exceed the limit of %u", shared_total,
                pdev->vk.properties.maxComputeSharedMemorySize);
      return;
   }

   const void *param_buffer;
   size_t param_buffer_size;
   bool use_buffer = parse_extras(pLaunchInfo, &param_buffer, &param_buffer_size);
   if (!use_buffer && pLaunchInfo->paramCount != func->num_params) {
      mesa_loge("radv: vkCmdCuLaunchKernelNVX: %zu parameters given, kernel expects %u", pLaunchInfo->paramCount,
                func->num_params);
      return;
   }

   VkPipeline pipeline;
   VkResult result = radv_cu_function_get_pipeline(device, func, block_dim, pLaunchInfo->sharedMemBytes, &pipeline);
   if (result != VK_SUCCESS) {
      mesa_loge("radv: vkCmdCuLaunchKernelNVX: failed to compile the kernel (%d)", result);
      return;
   }

   const unsigned kernarg_size = MAX2(func->params_size, 16);
   uint64_t kernarg_va;
   uint8_t *kernarg;
   if (!radv_cmd_buffer_upload_alloc(cmd_buffer, kernarg_size, 16, &kernarg_va, (void **)&kernarg))
      return;
   memset(kernarg, 0, kernarg_size);
   if (use_buffer) {
      memcpy(kernarg, param_buffer, MIN2(param_buffer_size, func->params_size));
   } else {
      for (uint32_t i = 0; i < func->num_params; i++) {
         const struct ptx_param_info *info = ptx_entry_param(func->module->ptx, func->entry, i);
         memcpy(kernarg + info->offset, pLaunchInfo->pParams[i], info->size);
      }
   }

   const struct radv_nvx_push push = {
      .kernarg_va = kernarg_va,
      .module_data_va = func->module->data_va,
   };
   if (func->module->data_bo)
      radv_cs_add_buffer(device->ws, cmd_buffer->cs->b, func->module->data_bo);

   const VkMemoryBarrier2 stream_barrier = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .dstAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_MEMORY_READ_BIT,
   };
   const VkDependencyInfo stream_dependency = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &stream_barrier,
   };
   radv_CmdPipelineBarrier2(commandBuffer, &stream_dependency);

   const struct vk_device_dispatch_table *disp = &device->vk.dispatch_table;
   const VkDebugUtilsLabelEXT label = {
      .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_LABEL_EXT,
      .pLabelName = ptx_module_entry_name(func->module->ptx, func->entry),
   };

   radv_meta_begin(cmd_buffer);
   radv_meta_save(cmd_buffer, RADV_META_SAVE_COMPUTE_PIPELINE | RADV_META_SAVE_CONSTANTS);
   disp->CmdBeginDebugUtilsLabelEXT(commandBuffer, &label);
   disp->CmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
   disp->CmdPushConstants(commandBuffer, device->nvx.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
   disp->CmdDispatch(commandBuffer, pLaunchInfo->gridDimX, pLaunchInfo->gridDimY, pLaunchInfo->gridDimZ);
   disp->CmdEndDebugUtilsLabelEXT(commandBuffer);
   radv_meta_end(cmd_buffer);
   radv_CmdPipelineBarrier2(commandBuffer, &stream_dependency);
}

VkResult
radv_nvx_device_init(struct radv_device *device)
{
   STATIC_ASSERT(sizeof(struct radv_nvx_slot) == 128);

   const VkPushConstantRange range = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .offset = 0,
      .size = sizeof(struct radv_nvx_push),
   };
   const VkPipelineLayoutCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .pushConstantRangeCount = 1,
      .pPushConstantRanges = &range,
   };
   VkResult result = radv_CreatePipelineLayout(radv_device_to_handle(device), &info, NULL, &device->nvx.layout);
   if (result != VK_SUCCESS)
      return result;

   return VK_SUCCESS;
}

void
radv_nvx_device_finish(struct radv_device *device)
{
   if (device->nvx.layout)
      radv_DestroyPipelineLayout(radv_device_to_handle(device), device->nvx.layout, NULL);
}
