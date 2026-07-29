/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "kk_device.h"

#include "kk_shader.h"

#include "kosmickrisp/clc/kk_precompiled_shader.h"

#include "libkk_shaders.h"

#include "kosmickrisp/bridge/mtl_bridge.h"

#include "nir/nir.h"
#include "nir/nir_builder.h"

static VkResult
build_precompiled_shaders(struct kk_device *dev)
{
   uint32_t i = 0u;
   for (; i < LIBKK_NUM_PROGRAMS; ++i) {
      const uint32_t *bin = libkk_AppleSilicon[i];
      const struct kk_precompiled_info *info = (void *)bin;
      const char *msl = (const char *)bin + sizeof(*info);

      mtl_library *library =
         mtl_new_library(dev->mtl_compiler_handle, msl, MTL_MATH_MODE_FAST,
                         MTL_MATH_FLOATING_POINT_FUNCTIONS_FAST);
      if (library == NULL)
         goto fail;

      struct kk_precompiled_shader *shader = &dev->precompiled_cache.shaders[i];

      /* TODO_KOSMICKRISP Do not hardcode the entrypoint */
      mtl_function_descriptor *function =
         mtl_new_library_function_descriptor(library, "main_entrypoint");
      uint32_t local_size_threads = info->workgroup_size[0] *
                                    info->workgroup_size[1] *
                                    info->workgroup_size[2];
      shader->pipeline = mtl_new_compute_pipeline_state(
         dev->mtl_compiler_handle, function, local_size_threads, 0);
      mtl_release(function);
      mtl_release(library);

      if (!shader->pipeline)
         goto fail;

      memcpy(&shader->info, info, sizeof(*info));
   }

   return VK_SUCCESS;

fail:
   for (uint32_t j = 0u; j < i; ++j)
      mtl_release(dev->precompiled_cache.shaders[j].pipeline);
   return vk_error(dev, VK_ERROR_INVALID_SHADER_NV);
}

/* MSL shader for translating Vulkan instances to Metal instance descriptors */
#define FILL_ACC_STRUCT_INSTANCE_MSL                                                                           \
   "#include <metal_stdlib>\n"                                                                                 \
   "using namespace metal;\n"                                                                                  \
   "\n"                                                                                                        \
   "struct VkAccelerationStructureInstanceKHR {\n"                                                             \
   "    float3x4 transform;\n"                                                                                 \
   "    uint32_t instanceCustomIndex24mask8;\n"                                                                \
   "    uint32_t instanceShaderBindingTableRecordOffset24flags8;\n"                                            \
   "    uint64_t accelerationStructureReference;\n"                                                            \
   "};\n"                                                                                                      \
   "\n"                                                                                                        \
   "struct FillInstanceParams {\n"                                                                             \
   "    uint32_t instanceCount;\n"                                                                             \
   "    uint32_t blasLookupCount;\n"                                                                           \
   "    uint64_t sbtOffsetsAddress;\n"                                                                         \
   "    uint64_t geometryFlagsAddressesAddress;\n"                                                             \
   "    uint64_t instanceFlagsAddress;\n"                                                                      \
   "};\n"                                                                                                      \
   "struct BlasLookupEntry {\n"                                                                                \
   "    uint64_t address;\n"                                                                                   \
   "    uint64_t resourceID;\n"                                                                                \
   "};\n"                                                                                                      \
   "struct KKAccelerationStructureHeader {\n"                                                                  \
   "    uint64_t accelerationStructureResourceID;\n"                                                           \
   "    uint64_t addressOfInstanceContributions;\n"                                                            \
   "    uint64_t pad0[4];\n"                                                                                   \
   "    uint32_t dispatchThreadGroupsIndirectArguments[3];\n"                                                  \
   "    uint32_t paddingForAlignment;\n"                                                                       \
   "    uint64_t sbtOffsetsBufferAddress;\n"                                                                   \
   "    uint32_t instanceCount;\n"                                                                             \
   "    uint32_t geometryCount;\n"                                                                             \
   "    uint64_t geometryFlagsBufferAddress;\n"                                                                \
   "    uint64_t instanceGeometryFlagsBuffersAddress;\n"                                                       \
   "    uint64_t instanceFlagsAddress;\n"                                                                      \
   "};\n"                                                                                                      \
   "\n"                                                                                                        \
   "kernel void fillMTLInstanceDescriptors(\n"                                                                 \
   "    device const VkAccelerationStructureInstanceKHR* vkInstances [[buffer(0)]],\n"                         \
   "    device MTLIndirectAccelerationStructureInstanceDescriptor* mtlDescriptors [[buffer(1)]],\n"            \
   "    device const BlasLookupEntry* blasLookup [[buffer(2)]],\n"                                             \
   "    constant FillInstanceParams& params [[buffer(3)]],\n"                                                  \
   "    device uint32_t* sbtOffsets [[buffer(4)]],\n"                                                          \
   "    device uint64_t* geometryFlagsAddresses [[buffer(5)]],\n"                                              \
   "    device uint8_t* instanceFlags [[buffer(6)]],\n"                                                        \
   "    device uint64_t* blasHandles [[buffer(7)]],\n"                                                         \
   "    device KKAccelerationStructureHeader& tlasHeader [[buffer(8)]],\n"                                     \
   "    uint idx [[thread_position_in_grid]])\n"                                                               \
   "{\n"                                                                                                       \
   "    if (idx >= params.instanceCount) return;\n"                                                            \
   "\n"                                                                                                        \
   "    device const VkAccelerationStructureInstanceKHR& vkInst = vkInstances[idx];\n"                         \
   "\n"                                                                                                        \
   "    // Find the BLAS by device address. The host sorts the lookup table by\n"                              \
   "    // address so this stays logarithmic in the number of live BLASes.\n"                                  \
   "    uint64_t blasResourceID = 0;\n"                                                                        \
   "    uint64_t blasKey = vkInst.accelerationStructureReference;\n"                                           \
   "    uint32_t lo = 0;\n"                                                                                    \
   "    uint32_t hi = params.blasLookupCount;\n"                                                               \
   "    while (lo < hi) {\n"                                                                                   \
   "        uint32_t mid = lo + (hi - lo) / 2;\n"                                                              \
   "        uint64_t entryAddress = blasLookup[mid].address;\n"                                                \
   "        if (entryAddress < blasKey) {\n"                                                                   \
   "            lo = mid + 1;\n"                                                                               \
   "        } else if (entryAddress > blasKey) {\n"                                                            \
   "            hi = mid;\n"                                                                                   \
   "        } else {\n"                                                                                        \
   "            blasResourceID = blasLookup[mid].resourceID;\n"                                                \
   "            break;\n"                                                                                      \
   "        }\n"                                                                                               \
   "    }\n"                                                                                                   \
   "\n"                                                                                                        \
   "    device MTLIndirectAccelerationStructureInstanceDescriptor& mtlInst = mtlDescriptors[idx];\n"           \
   "\n"                                                                                                        \
   "    mtlInst.accelerationStructureID._impl = blasResourceID;\n"                                             \
   "    mtlInst.mask = vkInst.instanceCustomIndex24mask8 >> 24;\n"                                             \
   "    mtlInst.userID = vkInst.instanceCustomIndex24mask8 & 0x00FFFFFF;\n"                                    \
   "    mtlInst.intersectionFunctionTableOffset = 0;\n"                                                        \
   "\n"                                                                                                        \
   "    // Translate flags: Vulkan -> Metal\n"                                                                 \
   "    uint32_t vkFlags = vkInst.instanceShaderBindingTableRecordOffset24flags8 >> 24;\n"                     \
   "    uint32_t mtlOptions = 0;\n"                                                                            \
   "\n"                                                                                                        \
   "    if (vkFlags & 0x1)  // TRIANGLE_FACING_CULL_DISABLE\n"                                                 \
   "        mtlOptions |= MTLAccelerationStructureInstanceOptionDisableTriangleCulling;\n"                     \
   "    if (!(vkFlags & 0x2))  // !TRIANGLE_FLIP_FACING (Vulkan CCW = Metal needs flag)\n"                     \
   "        mtlOptions |= MTLAccelerationStructureInstanceOptionTriangleFrontFacingWindingCounterClockwise;\n" \
   "    if (vkFlags & 0x4)  // FORCE_OPAQUE\n"                                                                 \
   "        mtlOptions |= MTLAccelerationStructureInstanceOptionOpaque;\n"                                     \
   "    if (vkFlags & 0x8)  // FORCE_NO_OPAQUE\n"                                                              \
   "        mtlOptions |= MTLAccelerationStructureInstanceOptionNonOpaque;\n"                                  \
   "\n"                                                                                                        \
   "    mtlInst.options = (MTLAccelerationStructureInstanceOptions)mtlOptions;\n"                              \
   "\n"                                                                                                        \
   "    // Store the packed SBT record offset and instance flags word as-is:\n"                                \
   "    // lower 24 bits = SBT record offset, upper 8 bits = instance flags.\n"                                \
   "    sbtOffsets[idx] = vkInst.instanceShaderBindingTableRecordOffset24flags8;\n"                            \
   "    instanceFlags[idx] = uint8_t(vkFlags);\n"                                                              \
   "    blasHandles[idx] = vkInst.accelerationStructureReference;\n"                                           \
   "    geometryFlagsAddresses[idx] = 0;\n"                                                                    \
   "    if (vkInst.accelerationStructureReference != 0) {\n"                                                   \
   "        device const KKAccelerationStructureHeader* blasHeader =\n"                                        \
   "            (device const KKAccelerationStructureHeader*)vkInst.accelerationStructureReference;\n"         \
   "        geometryFlagsAddresses[idx] = blasHeader->geometryFlagsBufferAddress;\n"                           \
   "    }\n"                                                                                                   \
   "\n"                                                                                                        \
   "    if (idx == 0) {\n"                                                                                     \
   "        tlasHeader.sbtOffsetsBufferAddress = params.sbtOffsetsAddress;\n"                                  \
   "        tlasHeader.instanceCount = params.instanceCount;\n"                                                \
   "        tlasHeader.instanceGeometryFlagsBuffersAddress = params.geometryFlagsAddressesAddress;\n"          \
   "        tlasHeader.instanceFlagsAddress = params.instanceFlagsAddress;\n"                                  \
   "    }\n"                                                                                                   \
   "\n"                                                                                                        \
   "    // Transpose 3x4 row-major -> 4x3 column-major\n"                                                      \
   "    for (int col = 0; col < 4; col++) {\n"                                                                 \
   "        for (int row = 0; row < 3; row++) {\n"                                                             \
   "            mtlInst.transformationMatrix[col][row] = vkInst.transform[row][col];\n"                        \
   "        }\n"                                                                                               \
   "    }\n"                                                                                                   \
   "}\n"

/* MSL shader for expanding AABBs to work around Metal's exclusive boundary
 * testing */
#define EXPAND_AABBS_MSL                                                                                         \
   "#include <metal_stdlib>\n"                                                                                   \
   "using namespace metal;\n"                                                                                    \
   "\n"                                                                                                          \
   "struct VkAabbPositionsKHR {\n"                                                                               \
   "    float minX;\n"                                                                                           \
   "    float minY;\n"                                                                                           \
   "    float minZ;\n"                                                                                           \
   "    float maxX;\n"                                                                                           \
   "    float maxY;\n"                                                                                           \
   "    float maxZ;\n"                                                                                           \
   "};\n"                                                                                                        \
   "\n"                                                                                                          \
   "struct ExpandAABBParams {\n"                                                                                 \
   "    uint32_t aabbCount;\n"                                                                                   \
   "    uint32_t stride;\n"                                                                                      \
   "};\n"                                                                                                        \
   "\n"                                                                                                          \
   "kernel void expandAABBs(\n"                                                                                  \
   "    device const uint8_t* srcBuffer [[buffer(0)]],\n"                                                        \
   "    device uint8_t* dstBuffer [[buffer(1)]],\n"                                                              \
   "    constant ExpandAABBParams& params [[buffer(2)]],\n"                                                      \
   "    uint idx [[thread_position_in_grid]])\n"                                                                 \
   "{\n"                                                                                                         \
   "    if (idx >= params.aabbCount) return;\n"                                                                  \
   "\n"                                                                                                          \
   "    // Calculate offsets\n"                                                                                  \
   "    ulong srcOffset = (ulong)idx * (ulong)params.stride;\n"                                                  \
   "    ulong dstOffset = (ulong)idx * (ulong)params.stride;\n"                                                  \
   "\n"                                                                                                          \
   "    // Read AABB\n"                                                                                          \
   "    device const VkAabbPositionsKHR* srcAABB = (device const VkAabbPositionsKHR*)(srcBuffer + srcOffset);\n" \
   "    device VkAabbPositionsKHR* dstAABB = (device VkAabbPositionsKHR*)(dstBuffer + dstOffset);\n"             \
   "\n"                                                                                                          \
   "    // Move each bound outward by exactly one representable float.\n"                                        \
   "    float negativeInfinity = as_type<float>(0xff800000u);\n"                                                 \
   "    float positiveInfinity = as_type<float>(0x7f800000u);\n"                                                 \
   "    dstAABB->minX = nextafter(srcAABB->minX, negativeInfinity);\n"                                           \
   "    dstAABB->minY = nextafter(srcAABB->minY, negativeInfinity);\n"                                           \
   "    dstAABB->minZ = nextafter(srcAABB->minZ, negativeInfinity);\n"                                           \
   "    dstAABB->maxX = nextafter(srcAABB->maxX, positiveInfinity);\n"                                           \
   "    dstAABB->maxY = nextafter(srcAABB->maxY, positiveInfinity);\n"                                           \
   "    dstAABB->maxZ = nextafter(srcAABB->maxZ, positiveInfinity);\n"                                           \
   "\n"                                                                                                          \
   "    // Copy any extra stride data\n"                                                                         \
   "    if (params.stride > 24) {\n"                                                                             \
   "        for (ulong i = 24; i < (ulong)params.stride; i++) {\n"                                               \
   "            dstBuffer[dstOffset + i] = srcBuffer[srcOffset + i];\n"                                          \
   "        }\n"                                                                                                 \
   "    }\n"                                                                                                     \
   "}\n"

/* MSL shader for flattening array-of-pointers to a contiguous array */
#define FLATTEN_INSTANCE_ARRAY_OF_POINTERS_MSL                                 \
   "#include <metal_stdlib>\n"                                                 \
   "using namespace metal;\n"                                                  \
   "\n"                                                                        \
   "struct VkAccelerationStructureInstanceKHR {\n"                             \
   "    float3x4 transform;\n"                                                 \
   "    uint32_t instanceCustomIndex24mask8;\n"                                \
   "    uint32_t instanceShaderBindingTableRecordOffset24flags8;\n"            \
   "    uint64_t accelerationStructureReference;\n"                            \
   "};\n"                                                                      \
   "\n"                                                                        \
   "struct FlattenInstanceArrayParams {\n"                                     \
   "    uint32_t instanceCount;\n"                                             \
   "};\n"                                                                      \
   "\n"                                                                        \
   "kernel void flattenInstanceArrayOfPointers(\n"                             \
   "    device const uint64_t* srcAddresses [[buffer(0)]],\n"                  \
   "    device VkAccelerationStructureInstanceKHR* dstArray [[buffer(1)]],\n"  \
   "    constant FlattenInstanceArrayParams& params [[buffer(2)]],\n"          \
   "    uint idx [[thread_position_in_grid]])\n"                               \
   "{\n"                                                                       \
   "    if (idx >= params.instanceCount) return;\n"                            \
   "\n"                                                                        \
   "    // Read GPU address from array-of-addresses\n"                         \
   "    uint64_t srcAddr = srcAddresses[idx];\n"                               \
   "    device const VkAccelerationStructureInstanceKHR* srcPtr =\n"           \
   "        (device const VkAccelerationStructureInstanceKHR*)srcAddr;\n"      \
   "\n"                                                                        \
   "    // Copy the entire instance struct to the flat array\n"                \
   "    dstArray[idx] = *srcPtr;\n"                                            \
   "}\n"

/* MSL shader for converting Vulkan indirect ray tracing buffer to Metal format */
#define CONVERT_TRACE_RAYS_INDIRECT_MSL                                                                                      \
   "#include <metal_stdlib>\n"                                                                                               \
   "using namespace metal;\n"                                                                                                \
   "\n"                                                                                                                      \
   "struct VkTraceRaysIndirectCommandKHR {\n"                                                                                \
   "    uint32_t width;\n"                                                                                                   \
   "    uint32_t height;\n"                                                                                                  \
   "    uint32_t depth;\n"                                                                                                   \
   "};\n"                                                                                                                    \
   "\n"                                                                                                                      \
   "struct ConvertIndirectParams {\n"                                                                                        \
   "    uint32_t threadgroup_size_x;\n"                                                                                      \
   "    uint32_t threadgroup_size_y;\n"                                                                                      \
   "    uint32_t threadgroup_size_z;\n"                                                                                      \
   "    uint32_t max_worker_threads;\n"                                                                                      \
   "};\n"                                                                                                                    \
   "\n"                                                                                                                      \
   "kernel void convertTraceRaysIndirect(\n"                                                                                 \
   "    constant VkTraceRaysIndirectCommandKHR& vk_params [[buffer(0)]],\n"                                                  \
   "    device MTLDispatchThreadgroupsIndirectArguments& mtl_params [[buffer(1)]],\n"                                        \
   "    device uint32_t* launch_size_out [[buffer(2)]],\n"                                                                   \
   "    constant ConvertIndirectParams& params [[buffer(3)]])\n"                                                             \
   "{\n"                                                                                                                     \
   "    // Flatten the Vulkan launch so direct and indirect paths share launch-ID reconstruction.\n"                         \
   "    uint64_t total_threads = uint64_t(vk_params.width) * vk_params.height * vk_params.depth;\n"                          \
   "    // Never report zero workers: the raygen loop strides by this count.\n"                                              \
   "    uint32_t worker_threads = max(1u, uint32_t(min(total_threads, uint64_t(params.max_worker_threads))));\n"             \
   "    mtl_params.threadgroupsPerGrid[0] = (worker_threads + params.threadgroup_size_x - 1) / params.threadgroup_size_x;\n" \
   "    mtl_params.threadgroupsPerGrid[1] = 1;\n"                                                                            \
   "    mtl_params.threadgroupsPerGrid[2] = 1;\n"                                                                            \
   "\n"                                                                                                                      \
   "    // Store original Vulkan dimensions for gl_RayLaunchSizeEXT\n"                                                       \
   "    launch_size_out[0] = vk_params.width;\n"                                                                             \
   "    launch_size_out[1] = vk_params.height;\n"                                                                            \
   "    launch_size_out[2] = vk_params.depth;\n"                                                                             \
   "    launch_size_out[3] = worker_threads;\n"                                                                              \
   "}\n"

#define CONVERT_TRACE_RAYS_INDIRECT2_MSL                                                                                  \
   "#include <metal_stdlib>\n"                                                                                            \
   "using namespace metal;\n"                                                                                             \
   "\n"                                                                                                                   \
   "struct VkTraceRaysIndirectCommand2KHR {\n"                                                                            \
   "    uint64_t raygenShaderRecordAddress;\n"                                                                            \
   "    uint64_t raygenShaderRecordSize;\n"                                                                               \
   "    uint64_t missShaderBindingTableAddress;\n"                                                                        \
   "    uint64_t missShaderBindingTableSize;\n"                                                                           \
   "    uint64_t missShaderBindingTableStride;\n"                                                                         \
   "    uint64_t hitShaderBindingTableAddress;\n"                                                                         \
   "    uint64_t hitShaderBindingTableSize;\n"                                                                            \
   "    uint64_t hitShaderBindingTableStride;\n"                                                                          \
   "    uint64_t callableShaderBindingTableAddress;\n"                                                                    \
   "    uint64_t callableShaderBindingTableSize;\n"                                                                       \
   "    uint64_t callableShaderBindingTableStride;\n"                                                                     \
   "    uint32_t width;\n"                                                                                                \
   "    uint32_t height;\n"                                                                                               \
   "    uint32_t depth;\n"                                                                                                \
   "};\n"                                                                                                                 \
   "\n"                                                                                                                   \
   "struct ConvertIndirect2Params {\n"                                                                                    \
   "    uint32_t threadgroupSizeX;\n"                                                                                     \
   "    uint32_t maxWorkerThreads;\n"                                                                                     \
   "    uint32_t raygenAddressOffset;\n"                                                                                  \
   "    uint32_t missAddressOffset;\n"                                                                                    \
   "    uint32_t hitAddressOffset;\n"                                                                                     \
   "    uint32_t callableAddressOffset;\n"                                                                                \
   "    uint32_t raygenStrideOffset;\n"                                                                                   \
   "    uint32_t missStrideOffset;\n"                                                                                     \
   "    uint32_t hitStrideOffset;\n"                                                                                      \
   "    uint32_t callableStrideOffset;\n"                                                                                 \
   "};\n"                                                                                                                 \
   "\n"                                                                                                                   \
   "kernel void convertTraceRaysIndirect2(\n"                                                                             \
   "    constant VkTraceRaysIndirectCommand2KHR& vkParams [[buffer(0)]],\n"                                               \
   "    device MTLDispatchThreadgroupsIndirectArguments& mtlParams [[buffer(1)]],\n"                                      \
   "    device uint32_t* launchSizeOut [[buffer(2)]],\n"                                                                  \
   "    constant ConvertIndirect2Params& params [[buffer(3)]],\n"                                                         \
   "    device uint8_t* root [[buffer(4)]])\n"                                                                            \
   "{\n"                                                                                                                  \
   "    uint64_t totalThreads = uint64_t(vkParams.width) * vkParams.height * vkParams.depth;\n"                           \
   "    // Never report zero workers: the raygen loop strides by this count.\n"                                           \
   "    uint32_t workerThreads = max(1u, uint32_t(min(totalThreads, uint64_t(params.maxWorkerThreads))));\n"              \
   "    mtlParams.threadgroupsPerGrid[0] = (workerThreads + params.threadgroupSizeX - 1) / params.threadgroupSizeX;\n"    \
   "    mtlParams.threadgroupsPerGrid[1] = 1;\n"                                                                          \
   "    mtlParams.threadgroupsPerGrid[2] = 1;\n"                                                                          \
   "\n"                                                                                                                   \
   "    launchSizeOut[0] = vkParams.width;\n"                                                                             \
   "    launchSizeOut[1] = vkParams.height;\n"                                                                            \
   "    launchSizeOut[2] = vkParams.depth;\n"                                                                             \
   "    launchSizeOut[3] = workerThreads;\n"                                                                              \
   "\n"                                                                                                                   \
   "    *(device uint64_t*)(root + params.raygenAddressOffset) = vkParams.raygenShaderRecordAddress;\n"                   \
   "    *(device uint64_t*)(root + params.missAddressOffset) = vkParams.missShaderBindingTableAddress;\n"                 \
   "    *(device uint64_t*)(root + params.hitAddressOffset) = vkParams.hitShaderBindingTableAddress;\n"                   \
   "    *(device uint64_t*)(root + params.callableAddressOffset) = vkParams.callableShaderBindingTableAddress;\n"         \
   "    *(device uint32_t*)(root + params.raygenStrideOffset) = uint32_t(vkParams.raygenShaderRecordSize);\n"             \
   "    *(device uint32_t*)(root + params.missStrideOffset) = uint32_t(vkParams.missShaderBindingTableStride);\n"         \
   "    *(device uint32_t*)(root + params.hitStrideOffset) = uint32_t(vkParams.hitShaderBindingTableStride);\n"           \
   "    *(device uint32_t*)(root + params.callableStrideOffset) = uint32_t(vkParams.callableShaderBindingTableStride);\n" \
   "}\n"

/* Direct MSL shaders (no NIR compilation) */
static struct {
   enum kk_device_lib_pipeline ndx;
   const char *msl_source;
   const char *entry_point;
   /* expandAABBs relies on nextafter() around zero producing denormals, which
    * fast math flushes away, so it needs the precise math mode. */
   bool precise_math;
} msl_lib_shaders[] = {
   {KK_LIB_FILL_ACC_STR_INSTANCE_DESCRIPTORS, FILL_ACC_STRUCT_INSTANCE_MSL,
    "fillMTLInstanceDescriptors"},
   {KK_LIB_EXPAND_AABBS, EXPAND_AABBS_MSL, "expandAABBs", true},
   {KK_LIB_FLATTEN_INSTANCE_ARRAY_OF_POINTERS,
    FLATTEN_INSTANCE_ARRAY_OF_POINTERS_MSL, "flattenInstanceArrayOfPointers"},
   {KK_LIB_CONVERT_TRACE_RAYS_INDIRECT, CONVERT_TRACE_RAYS_INDIRECT_MSL,
    "convertTraceRaysIndirect"},
   {KK_LIB_CONVERT_TRACE_RAYS_INDIRECT2, CONVERT_TRACE_RAYS_INDIRECT2_MSL,
    "convertTraceRaysIndirect2"},
};

static_assert(ARRAY_SIZE(msl_lib_shaders) == KK_LIB_COUNT,
              "MSL shader count must equal total RT helper pipeline count");

static VkResult
init_msl_pipeline(struct kk_device *dev, enum kk_device_lib_pipeline ndx,
                  const char *msl_source, const char *entry_point,
                  bool precise_math)
{
   mtl_library *library =
      mtl_new_library(dev->mtl_compiler_handle, msl_source,
                      precise_math ? MTL_MATH_MODE_SAFE : MTL_MATH_MODE_FAST,
                      precise_math ? MTL_MATH_FLOATING_POINT_FUNCTIONS_PRECISE
                                   : MTL_MATH_FLOATING_POINT_FUNCTIONS_FAST);
   if (!library)
      return VK_ERROR_UNKNOWN;

   mtl_function_descriptor *function =
      mtl_new_library_function_descriptor(library, entry_point);
   if (!function) {
      mtl_release(library);
      return VK_ERROR_UNKNOWN;
   }

   /* Let Metal determine threadgroup size from shader attributes */
   dev->lib_pipelines[ndx] =
      mtl_new_compute_pipeline_state(dev->mtl_compiler_handle, function, 0, 0);

   mtl_release(function);
   mtl_release(library);

   return dev->lib_pipelines[ndx] ? VK_SUCCESS : VK_ERROR_UNKNOWN;
}

VkResult
kk_device_init_lib(struct kk_device *dev)
{
   VkResult result;

   result = build_precompiled_shaders(dev);
   if (result != VK_SUCCESS)
      return result;

   /* Initialize direct MSL pipelines */
   for (uint32_t i = 0; i < ARRAY_SIZE(msl_lib_shaders); i++) {
      result = init_msl_pipeline(
         dev, msl_lib_shaders[i].ndx, msl_lib_shaders[i].msl_source,
         msl_lib_shaders[i].entry_point, msl_lib_shaders[i].precise_math);
      if (result != VK_SUCCESS)
         goto fail;
   }

   return VK_SUCCESS;

fail:
   for (uint32_t i = 0; i < LIBKK_NUM_PROGRAMS; i++) {
      mtl_release(dev->precompiled_cache.shaders[i].pipeline);
      dev->precompiled_cache.shaders[i].pipeline = NULL;
   }

   for (uint32_t i = 0; i < KK_LIB_COUNT; i++) {
      mtl_release(dev->lib_pipelines[i]);
      dev->lib_pipelines[i] = NULL;
   }
   return vk_error(dev, result);
}

void
kk_device_finish_lib(struct kk_device *dev)
{
   for (uint32_t i = 0; i < LIBKK_NUM_PROGRAMS; ++i)
      mtl_release(dev->precompiled_cache.shaders[i].pipeline);

   for (uint32_t i = 0; i < KK_LIB_COUNT; ++i)
      mtl_release(dev->lib_pipelines[i]);
}
