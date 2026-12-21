/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "helpers.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "bvh/bvh_defines.h"
#include "drm-shim/amdgpu_noop_drm_shim.h"
#include "tools/radv_rra.h"
#include "util/half_float.h"

extern "C" {
PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *pName);

void PRINTFLIKE(2, 3) rra_validation_fail(struct rra_validation_context *ctx, const char *message, ...)
{
   ctx->failed = true;
}
}

static const uint32_t encode_spv[] = {
#include "bvh/encode.spv.h"
};

static const uint32_t radv_leaf_spv[] = {
#include "bvh/radv_leaf.spv.h"
};

/* Minimal GL_EXT_ray_query compute shader exercising radv_nir_rt_common traversal. */
static const uint32_t rq_trav_spv[] = {
   0x07230203, 0x00010500, 0x0008000b, 0x0000005e, 0x00000000, 0x00020011, 0x00000001, 0x00020011, 0x00001178,
   0x0006000a, 0x5f565053, 0x5f52484b, 0x5f796172, 0x72657571, 0x00000079, 0x0006000b, 0x00000001, 0x4c534c47,
   0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001, 0x0009000f, 0x00000005, 0x00000004,
   0x6e69616d, 0x00000000, 0x0000000b, 0x00000020, 0x00000023, 0x00000046, 0x00060010, 0x00000004, 0x00000011,
   0x00000040, 0x00000001, 0x00000001, 0x00030003, 0x00000002, 0x000001cc, 0x00070004, 0x455f4c47, 0x625f5458,
   0x65666675, 0x65725f72, 0x65726566, 0x0065636e, 0x00060004, 0x455f4c47, 0x725f5458, 0x715f7961, 0x79726575,
   0x00000000, 0x00040005, 0x00000004, 0x6e69616d, 0x00000000, 0x00030005, 0x00000008, 0x00786469, 0x00080005,
   0x0000000b, 0x475f6c67, 0x61626f6c, 0x766e496c, 0x7461636f, 0x496e6f69, 0x00000044, 0x00040005, 0x00000013,
   0x6769726f, 0x00000000, 0x00030005, 0x00000019, 0x00726964, 0x00030005, 0x00000020, 0x00007172, 0x00040005,
   0x00000023, 0x73616c74, 0x00000000, 0x00030005, 0x0000003b, 0x00000062, 0x00030005, 0x0000003e, 0x00646970,
   0x00030005, 0x00000040, 0x00646967, 0x00040005, 0x00000044, 0x4274754f, 0x00006675, 0x00050006, 0x00000044,
   0x00000000, 0x73746968, 0x00000000, 0x00030005, 0x00000046, 0x00000000, 0x00040047, 0x0000000b, 0x0000000b,
   0x0000001c, 0x00040047, 0x00000023, 0x00000021, 0x00000000, 0x00040047, 0x00000023, 0x00000022, 0x00000000,
   0x00040047, 0x00000043, 0x00000006, 0x00000010, 0x00030047, 0x00000044, 0x00000002, 0x00050048, 0x00000044,
   0x00000000, 0x00000023, 0x00000000, 0x00040047, 0x00000046, 0x00000021, 0x00000001, 0x00040047, 0x00000046,
   0x00000022, 0x00000000, 0x00040047, 0x0000005d, 0x0000000b, 0x00000019, 0x00020013, 0x00000002, 0x00030021,
   0x00000003, 0x00000002, 0x00040015, 0x00000006, 0x00000020, 0x00000000, 0x00040020, 0x00000007, 0x00000007,
   0x00000006, 0x00040017, 0x00000009, 0x00000006, 0x00000003, 0x00040020, 0x0000000a, 0x00000001, 0x00000009,
   0x0004003b, 0x0000000a, 0x0000000b, 0x00000001, 0x0004002b, 0x00000006, 0x0000000c, 0x00000000, 0x00040020,
   0x0000000d, 0x00000001, 0x00000006, 0x00030016, 0x00000010, 0x00000020, 0x00040017, 0x00000011, 0x00000010,
   0x00000003, 0x00040020, 0x00000012, 0x00000007, 0x00000011, 0x0004002b, 0x00000010, 0x00000016, 0x3f800000,
   0x0004002b, 0x00000010, 0x00000017, 0x40000000, 0x0004002b, 0x00000010, 0x0000001a, 0x3e40a8de, 0x0004002b,
   0x00000010, 0x0000001b, 0xbf70d315, 0x0004002b, 0x00000010, 0x0000001c, 0xbe907ea6, 0x0006002c, 0x00000011,
   0x0000001d, 0x0000001a, 0x0000001b, 0x0000001c, 0x00021178, 0x0000001e, 0x00040020, 0x0000001f, 0x00000006,
   0x0000001e, 0x0004003b, 0x0000001f, 0x00000020, 0x00000006, 0x000214dd, 0x00000021, 0x00040020, 0x00000022,
   0x00000000, 0x00000021, 0x0004003b, 0x00000022, 0x00000023, 0x00000000, 0x0004002b, 0x00000006, 0x00000025,
   0x00000001, 0x0004002b, 0x00000006, 0x00000026, 0x000000ff, 0x0004002b, 0x00000010, 0x00000028, 0x3a83126f,
   0x0004002b, 0x00000010, 0x0000002a, 0x447a0000, 0x00020014, 0x00000030, 0x00030029, 0x00000030, 0x00000032,
   0x00040015, 0x00000033, 0x00000020, 0x00000001, 0x0004002b, 0x00000033, 0x00000034, 0x00000001, 0x00040017,
   0x00000039, 0x00000010, 0x00000002, 0x00040020, 0x0000003a, 0x00000007, 0x00000039, 0x00040020, 0x0000003d,
   0x00000007, 0x00000033, 0x00040017, 0x00000042, 0x00000010, 0x00000004, 0x0003001d, 0x00000043, 0x00000042,
   0x0003001e, 0x00000044, 0x00000043, 0x00040020, 0x00000045, 0x0000000c, 0x00000044, 0x0004003b, 0x00000045,
   0x00000046, 0x0000000c, 0x0004002b, 0x00000033, 0x00000047, 0x00000000, 0x00040020, 0x00000049, 0x00000007,
   0x00000010, 0x00040020, 0x00000055, 0x0000000c, 0x00000042, 0x0004002b, 0x00000010, 0x00000059, 0xbf800000,
   0x0007002c, 0x00000042, 0x0000005a, 0x00000059, 0x00000059, 0x00000059, 0x00000059, 0x0004002b, 0x00000006,
   0x0000005c, 0x00000040, 0x0006002c, 0x00000009, 0x0000005d, 0x0000005c, 0x00000025, 0x00000025, 0x00050036,
   0x00000002, 0x00000004, 0x00000000, 0x00000003, 0x000200f8, 0x00000005, 0x0004003b, 0x00000007, 0x00000008,
   0x00000007, 0x0004003b, 0x00000012, 0x00000013, 0x00000007, 0x0004003b, 0x00000012, 0x00000019, 0x00000007,
   0x0004003b, 0x0000003a, 0x0000003b, 0x00000007, 0x0004003b, 0x0000003d, 0x0000003e, 0x00000007, 0x0004003b,
   0x0000003d, 0x00000040, 0x00000007, 0x00050041, 0x0000000d, 0x0000000e, 0x0000000b, 0x0000000c, 0x0004003d,
   0x00000006, 0x0000000f, 0x0000000e, 0x0003003e, 0x00000008, 0x0000000f, 0x0004003d, 0x00000006, 0x00000014,
   0x00000008, 0x00040070, 0x00000010, 0x00000015, 0x00000014, 0x00060050, 0x00000011, 0x00000018, 0x00000015,
   0x00000016, 0x00000017, 0x0003003e, 0x00000013, 0x00000018, 0x0003003e, 0x00000019, 0x0000001d, 0x0004003d,
   0x00000021, 0x00000024, 0x00000023, 0x0004003d, 0x00000011, 0x00000027, 0x00000013, 0x0004003d, 0x00000011,
   0x00000029, 0x00000019, 0x00091179, 0x00000020, 0x00000024, 0x00000025, 0x00000026, 0x00000027, 0x00000028,
   0x00000029, 0x0000002a, 0x000200f9, 0x0000002b, 0x000200f8, 0x0000002b, 0x000400f6, 0x0000002d, 0x0000002e,
   0x00000000, 0x000200f9, 0x0000002f, 0x000200f8, 0x0000002f, 0x0004117d, 0x00000030, 0x00000031, 0x00000020,
   0x000400fa, 0x00000031, 0x0000002c, 0x0000002d, 0x000200f8, 0x0000002c, 0x000200f9, 0x0000002e, 0x000200f8,
   0x0000002e, 0x000200f9, 0x0000002b, 0x000200f8, 0x0000002d, 0x0005117f, 0x00000006, 0x00000035, 0x00000020,
   0x00000034, 0x000500aa, 0x00000030, 0x00000036, 0x00000035, 0x00000025, 0x000300f7, 0x00000038, 0x00000000,
   0x000400fa, 0x00000036, 0x00000037, 0x00000057, 0x000200f8, 0x00000037, 0x00051788, 0x00000039, 0x0000003c,
   0x00000020, 0x00000034, 0x0003003e, 0x0000003b, 0x0000003c, 0x00051787, 0x00000033, 0x0000003f, 0x00000020,
   0x00000034, 0x0003003e, 0x0000003e, 0x0000003f, 0x00051786, 0x00000033, 0x00000041, 0x00000020, 0x00000034,
   0x0003003e, 0x00000040, 0x00000041, 0x0004003d, 0x00000006, 0x00000048, 0x00000008, 0x00050041, 0x00000049,
   0x0000004a, 0x0000003b, 0x0000000c, 0x0004003d, 0x00000010, 0x0000004b, 0x0000004a, 0x00050041, 0x00000049,
   0x0000004c, 0x0000003b, 0x00000025, 0x0004003d, 0x00000010, 0x0000004d, 0x0000004c, 0x0004003d, 0x00000033,
   0x0000004e, 0x0000003e, 0x0004007c, 0x00000006, 0x0000004f, 0x0000004e, 0x0004007c, 0x00000010, 0x00000050,
   0x0000004f, 0x0004003d, 0x00000033, 0x00000051, 0x00000040, 0x0004007c, 0x00000006, 0x00000052, 0x00000051,
   0x0004007c, 0x00000010, 0x00000053, 0x00000052, 0x00070050, 0x00000042, 0x00000054, 0x0000004b, 0x0000004d,
   0x00000050, 0x00000053, 0x00060041, 0x00000055, 0x00000056, 0x00000046, 0x00000047, 0x00000048, 0x0003003e,
   0x00000056, 0x00000054, 0x000200f9, 0x00000038, 0x000200f8, 0x00000057, 0x0004003d, 0x00000006, 0x00000058,
   0x00000008, 0x00060041, 0x00000055, 0x0000005b, 0x00000046, 0x00000047, 0x00000058, 0x0003003e, 0x0000005b,
   0x0000005a, 0x000200f9, 0x00000038, 0x000200f8, 0x00000038, 0x000100fd, 0x00010038,
};

namespace {

static inline vk_aabb
make_box(float x0, float y0, float z0, float x1, float y1, float z1)
{
   return {{x0, y0, z0}, {x1, y1, z1}};
}

static inline radv_aabb16
aabb_f32_to_f16(vk_aabb aabb)
{
   radv_aabb16 out;
   out.min_x = _mesa_float_to_float16_rd(aabb.min.x);
   out.min_y = _mesa_float_to_float16_rd(aabb.min.y);
   out.min_z = _mesa_float_to_float16_rd(aabb.min.z);
   out.max_x = _mesa_float_to_float16_ru(aabb.max.x);
   out.max_y = _mesa_float_to_float16_ru(aabb.max.y);
   out.max_z = _mesa_float_to_float16_ru(aabb.max.z);
   return out;
}

} /* namespace */

class radv_bvh4 : public radv_test {};

TEST_F(radv_bvh4, triangle_node_layout)
{
   EXPECT_EQ(sizeof(struct radv_bvh_triangle_node), 64u);
   EXPECT_EQ(offsetof(struct radv_bvh_triangle_node, coords), 0u);
   EXPECT_EQ(offsetof(struct radv_bvh_triangle_node, triangle_id), 48u);
   EXPECT_EQ(offsetof(struct radv_bvh_triangle_node, geometry_id_and_flags), 52u);
   EXPECT_EQ(offsetof(struct radv_bvh_triangle_node, triangle_id1), 56u);
   EXPECT_EQ(offsetof(struct radv_bvh_triangle_node, id), 60u);
}

TEST_F(radv_bvh4, build_sizes_vangogh_and_navi33)
{
   const enum radeon_family families[2] = {CHIP_VANGOGH, CHIP_NAVI33};

   for (enum radeon_family fam : families) {
      drm_shim_amdgpu_select_device(ac_get_family_name(fam));

      VkApplicationInfo app_info = {
         .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
         .pApplicationName = "radv_bvh4_tests",
         .apiVersion = VK_API_VERSION_1_4,
      };
      VkInstanceCreateInfo inst_info = {
         .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
         .pApplicationInfo = &app_info,
      };
      VkInstance inst = VK_NULL_HANDLE;
      auto create_instance = (PFN_vkCreateInstance)vk_icdGetInstanceProcAddr(NULL, "vkCreateInstance");
      ASSERT_EQ(create_instance(&inst_info, NULL, &inst), VK_SUCCESS);

      auto enum_phys = (PFN_vkEnumeratePhysicalDevices)vk_icdGetInstanceProcAddr(inst, "vkEnumeratePhysicalDevices");
      auto create_dev = (PFN_vkCreateDevice)vk_icdGetInstanceProcAddr(inst, "vkCreateDevice");
      auto destroy_dev = (PFN_vkDestroyDevice)vk_icdGetInstanceProcAddr(inst, "vkDestroyDevice");
      auto destroy_inst = (PFN_vkDestroyInstance)vk_icdGetInstanceProcAddr(inst, "vkDestroyInstance");
      auto get_dev_proc = (PFN_vkGetDeviceProcAddr)vk_icdGetInstanceProcAddr(inst, "vkGetDeviceProcAddr");

      uint32_t dev_count = 1;
      VkPhysicalDevice pdev = VK_NULL_HANDLE;
      ASSERT_EQ(enum_phys(inst, &dev_count, &pdev), VK_SUCCESS);

      static const char *exts[] = {
         "VK_KHR_buffer_device_address",
         "VK_KHR_deferred_host_operations",
         "VK_KHR_acceleration_structure",
      };
      VkPhysicalDeviceBufferDeviceAddressFeatures bda_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
         .bufferDeviceAddress = VK_TRUE,
      };
      VkPhysicalDeviceAccelerationStructureFeaturesKHR as_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
         .pNext = &bda_feat,
         .accelerationStructure = VK_TRUE,
      };
      VkDeviceCreateInfo dev_info = {
         .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
         .pNext = &as_feat,
         .enabledExtensionCount = ARRAY_SIZE(exts),
         .ppEnabledExtensionNames = exts,
      };
      VkDevice dev = VK_NULL_HANDLE;
      ASSERT_EQ(create_dev(pdev, &dev_info, NULL, &dev), VK_SUCCESS);

      auto get_as_sizes =
         (PFN_vkGetAccelerationStructureBuildSizesKHR)get_dev_proc(dev, "vkGetAccelerationStructureBuildSizesKHR");
      ASSERT_NE(get_as_sizes, nullptr);

      const uint32_t prim_count = 1024;
      VkAccelerationStructureGeometryKHR tri_geom = {
         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
         .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
         .geometry =
            {
               .triangles =
                  {
                     .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                     .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                     .vertexStride = 12,
                     .maxVertex = prim_count * 3,
                     .indexType = VK_INDEX_TYPE_UINT32,
                  },
            },
      };

      auto query_sizes = [&](const VkAccelerationStructureGeometryKHR &geom, VkAccelerationStructureTypeKHR type,
                             VkBuildAccelerationStructureFlagsKHR flags) {
         VkAccelerationStructureBuildGeometryInfoKHR binfo = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .type = type,
            .flags = flags,
            .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
            .geometryCount = 1,
            .pGeometries = &geom,
         };
         VkAccelerationStructureBuildSizesInfoKHR sizes = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
         };
         get_as_sizes(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &binfo, &prim_count, &sizes);
         return sizes;
      };

      auto static_tri = query_sizes(tri_geom, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
      auto data_access_tri = query_sizes(tri_geom, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                         VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_DATA_ACCESS_BIT_KHR);
      auto updatable_tri = query_sizes(tri_geom, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                       VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR);

      /* Static triangle BLAS enables late_pair_compression (VK_BUILD_FLAG_HAS_QUADS),
       * adding vk_ir_triangle_node_quad (16B/leaf) to buildScratchSize compared to ALLOW_DATA_ACCESS.
       */
      EXPECT_GT(static_tri.buildScratchSize, data_access_tri.buildScratchSize);
      EXPECT_EQ(static_tri.accelerationStructureSize, data_access_tri.accelerationStructureSize);
      EXPECT_GT(updatable_tri.updateScratchSize, 0u);

      VkAccelerationStructureGeometryKHR aabb_geom = {
         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
         .geometryType = VK_GEOMETRY_TYPE_AABBS_KHR,
      };
      auto aabb_sizes = query_sizes(aabb_geom, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
                                    VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR);
      EXPECT_GT(aabb_sizes.accelerationStructureSize, prim_count * sizeof(struct radv_bvh_aabb_node));

      /* Huge primitive count near maxPrimitiveCount must not overflow 32-bit AS size calculation. */
      uint32_t huge_prim_count = (1u << 29) - 1u;
      VkAccelerationStructureBuildGeometryInfoKHR huge_binfo = {
         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
         .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
         .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
         .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
         .geometryCount = 1,
         .pGeometries = &tri_geom,
      };
      VkAccelerationStructureBuildSizesInfoKHR huge_sizes = {
         .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
      };
      get_as_sizes(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &huge_binfo, &huge_prim_count, &huge_sizes);
      EXPECT_GT(huge_sizes.accelerationStructureSize, uint64_t(UINT32_MAX));

      destroy_dev(dev, NULL);
      destroy_inst(inst, NULL);
   }
}

TEST_F(radv_bvh4, compile_shaders_and_record_rgp_build_vangogh_and_navi33)
{
   const enum radeon_family families[2] = {CHIP_VANGOGH, CHIP_NAVI33};

   for (enum radeon_family fam : families) {
      bool is_gfx11 = fam == CHIP_NAVI33;
      add_envvar("RADV_THREAD_TRACE_CACHE_COUNTERS", "false");
      add_envvar("MESA_VK_TRACE", "rgp");

      drm_shim_amdgpu_select_device(ac_get_family_name(fam));

      VkApplicationInfo app_info = {
         .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
         .pApplicationName = "radv_bvh4_tests",
         .apiVersion = VK_API_VERSION_1_4,
      };
      VkInstanceCreateInfo inst_info = {
         .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
         .pApplicationInfo = &app_info,
      };
      VkInstance inst = VK_NULL_HANDLE;
      auto create_instance = (PFN_vkCreateInstance)vk_icdGetInstanceProcAddr(NULL, "vkCreateInstance");
      ASSERT_EQ(create_instance(&inst_info, NULL, &inst), VK_SUCCESS);

      auto enum_phys = (PFN_vkEnumeratePhysicalDevices)vk_icdGetInstanceProcAddr(inst, "vkEnumeratePhysicalDevices");
      auto create_dev = (PFN_vkCreateDevice)vk_icdGetInstanceProcAddr(inst, "vkCreateDevice");
      auto destroy_dev = (PFN_vkDestroyDevice)vk_icdGetInstanceProcAddr(inst, "vkDestroyDevice");
      auto destroy_inst = (PFN_vkDestroyInstance)vk_icdGetInstanceProcAddr(inst, "vkDestroyInstance");
      auto get_dev_proc = (PFN_vkGetDeviceProcAddr)vk_icdGetInstanceProcAddr(inst, "vkGetDeviceProcAddr");

      uint32_t dev_count = 1;
      VkPhysicalDevice pdev = VK_NULL_HANDLE;
      ASSERT_EQ(enum_phys(inst, &dev_count, &pdev), VK_SUCCESS);

      static const char *exts[] = {
         "VK_KHR_pipeline_executable_properties",
         "VK_KHR_buffer_device_address",
         "VK_KHR_deferred_host_operations",
         "VK_KHR_acceleration_structure",
         "VK_KHR_ray_query",
      };
      VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pep_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR,
         .pipelineExecutableInfo = VK_TRUE,
      };
      VkPhysicalDeviceBufferDeviceAddressFeatures bda_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
         .pNext = &pep_feat,
         .bufferDeviceAddress = VK_TRUE,
      };
      VkPhysicalDeviceAccelerationStructureFeaturesKHR as_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
         .pNext = &bda_feat,
         .accelerationStructure = VK_TRUE,
      };
      VkPhysicalDeviceRayQueryFeaturesKHR rq_feat = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
         .pNext = &as_feat,
         .rayQuery = VK_TRUE,
      };
      VkDeviceCreateInfo dev_info = {
         .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
         .pNext = &rq_feat,
         .enabledExtensionCount = ARRAY_SIZE(exts),
         .ppEnabledExtensionNames = exts,
      };
      VkDevice dev = VK_NULL_HANDLE;
      ASSERT_EQ(create_dev(pdev, &dev_info, NULL, &dev), VK_SUCCESS);

      auto create_sm = (PFN_vkCreateShaderModule)get_dev_proc(dev, "vkCreateShaderModule");
      auto destroy_sm = (PFN_vkDestroyShaderModule)get_dev_proc(dev, "vkDestroyShaderModule");
      auto create_pl = (PFN_vkCreatePipelineLayout)get_dev_proc(dev, "vkCreatePipelineLayout");
      auto destroy_pl = (PFN_vkDestroyPipelineLayout)get_dev_proc(dev, "vkDestroyPipelineLayout");
      auto create_dsl = (PFN_vkCreateDescriptorSetLayout)get_dev_proc(dev, "vkCreateDescriptorSetLayout");
      auto destroy_dsl = (PFN_vkDestroyDescriptorSetLayout)get_dev_proc(dev, "vkDestroyDescriptorSetLayout");
      auto create_cp = (PFN_vkCreateComputePipelines)get_dev_proc(dev, "vkCreateComputePipelines");
      auto destroy_p = (PFN_vkDestroyPipeline)get_dev_proc(dev, "vkDestroyPipeline");
      auto get_props =
         (PFN_vkGetPipelineExecutablePropertiesKHR)get_dev_proc(dev, "vkGetPipelineExecutablePropertiesKHR");
      auto get_stats =
         (PFN_vkGetPipelineExecutableStatisticsKHR)get_dev_proc(dev, "vkGetPipelineExecutableStatisticsKHR");

      auto verify_zero_spills = [&](VkPipeline pipe) {
         uint32_t exec_cnt = 4;
         VkPipelineExecutablePropertiesKHR execs[4];
         VkPipelineInfoKHR pinfo = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, .pipeline = pipe};
         ASSERT_EQ(get_props(dev, &pinfo, &exec_cnt, execs), VK_SUCCESS);
         ASSERT_GT(exec_cnt, 0u);

         uint32_t stat_cnt = 32;
         VkPipelineExecutableStatisticKHR stats[32];
         VkPipelineExecutableInfoKHR einfo = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR,
            .pipeline = pipe,
            .executableIndex = 0,
         };
         ASSERT_EQ(get_stats(dev, &einfo, &stat_cnt, stats), VK_SUCCESS);
         for (uint32_t i = 0; i < stat_cnt; ++i) {
            if (!std::strcmp(stats[i].name, "Spilled SGPRs") || !std::strcmp(stats[i].name, "Spilled VGPRs")) {
               EXPECT_EQ(stats[i].value.u64, 0u);
            }
         }
      };

      /* 1. Compile rayQuery traversal shader (radv_nir_rt_common.c) */
      {
         VkDescriptorSetLayoutBinding bindings[2] = {
            {0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
            {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
         };
         VkDescriptorSetLayoutCreateInfo dsl_ci = {
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 2,
            .pBindings = bindings,
         };
         VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
         ASSERT_EQ(create_dsl(dev, &dsl_ci, NULL, &dsl), VK_SUCCESS);

         VkPipelineLayoutCreateInfo pl_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 1,
            .pSetLayouts = &dsl,
         };
         VkPipelineLayout pl = VK_NULL_HANDLE;
         ASSERT_EQ(create_pl(dev, &pl_ci, NULL, &pl), VK_SUCCESS);

         VkShaderModuleCreateInfo sm_ci = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = sizeof(rq_trav_spv),
            .pCode = rq_trav_spv,
         };
         VkShaderModule sm = VK_NULL_HANDLE;
         ASSERT_EQ(create_sm(dev, &sm_ci, NULL, &sm), VK_SUCCESS);

         VkComputePipelineCreateInfo cp_ci = {
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR,
            .stage =
               {
                  .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                  .module = sm,
                  .pName = "main",
               },
            .layout = pl,
         };
         VkPipeline pipe = VK_NULL_HANDLE;
         ASSERT_EQ(create_cp(dev, VK_NULL_HANDLE, 1, &cp_ci, NULL, &pipe), VK_SUCCESS);
         verify_zero_spills(pipe);
         destroy_p(dev, pipe, NULL);
         destroy_sm(dev, sm, NULL);
         destroy_pl(dev, pl, NULL);
         destroy_dsl(dev, dsl, NULL);
      }

      /* 2. Compile encode_spv (HAS_QUADS+BOX16 and non-quad+BOX16) and radv_leaf_spv */
      {
         VkPushConstantRange pc = {.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .offset = 0, .size = 64};
         VkPipelineLayoutCreateInfo pl_ci = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &pc,
         };
         VkPipelineLayout pl = VK_NULL_HANDLE;
         ASSERT_EQ(create_pl(dev, &pl_ci, NULL, &pl), VK_SUCCESS);

         VkShaderModuleCreateInfo enc_sm_ci = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = sizeof(encode_spv),
            .pCode = encode_spv,
         };
         VkShaderModule enc_sm = VK_NULL_HANDLE;
         ASSERT_EQ(create_sm(dev, &enc_sm_ci, NULL, &enc_sm), VK_SUCCESS);

         VkShaderModuleCreateInfo leaf_sm_ci = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .codeSize = sizeof(radv_leaf_spv),
            .pCode = radv_leaf_spv,
         };
         VkShaderModule leaf_sm = VK_NULL_HANDLE;
         ASSERT_EQ(create_sm(dev, &leaf_sm_ci, NULL, &leaf_sm), VK_SUCCESS);

         uint32_t base_flags = RADV_BUILD_FLAG_USE_BOX16 |
                               (is_gfx11 ? (VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS | RADV_BUILD_FLAG_NO_INFS) : 0u);
         uint32_t quad_flags = base_flags | VK_BUILD_FLAG_HAS_QUADS;

         for (uint32_t flags : {base_flags, quad_flags}) {
            uint32_t spec[6] = {64, 8, flags, 4, 512, 2};
            VkSpecializationMapEntry map[6] = {
               {0, 0, 4}, {1, 4, 4}, {2, 8, 4}, {3, 12, 4}, {4, 16, 4}, {5, 20, 4},
            };
            VkSpecializationInfo si = {6, map, sizeof(spec), spec};
            VkPipelineShaderStageRequiredSubgroupSizeCreateInfoEXT rssci = {
               .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO_EXT,
               .requiredSubgroupSize = 64,
            };
            VkComputePipelineCreateInfo cp_ci = {
               .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
               .flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR,
               .stage =
                  {
                     .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .pNext = &rssci,
                     .flags = VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT_EXT,
                     .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                     .module = enc_sm,
                     .pName = "main",
                     .pSpecializationInfo = &si,
                  },
               .layout = pl,
            };
            VkPipeline pipe = VK_NULL_HANDLE;
            ASSERT_EQ(create_cp(dev, VK_NULL_HANDLE, 1, &cp_ci, NULL, &pipe), VK_SUCCESS);
            verify_zero_spills(pipe);
            destroy_p(dev, pipe, NULL);
         }

         /* radv_leaf_spv with HAS_QUADS */
         {
            uint32_t spec[6] = {64, 8,   VK_BUILD_FLAG_HAS_QUADS | (is_gfx11 ? VK_BUILD_FLAG_PROPAGATE_CULL_FLAGS : 0u),
                                4,  512, 2};
            VkSpecializationMapEntry map[6] = {
               {0, 0, 4}, {1, 4, 4}, {2, 8, 4}, {3, 12, 4}, {4, 16, 4}, {5, 20, 4},
            };
            VkSpecializationInfo si = {6, map, sizeof(spec), spec};
            VkComputePipelineCreateInfo cp_ci = {
               .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
               .flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR,
               .stage =
                  {
                     .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                     .module = leaf_sm,
                     .pName = "main",
                     .pSpecializationInfo = &si,
                  },
               .layout = pl,
            };
            VkPipeline pipe = VK_NULL_HANDLE;
            ASSERT_EQ(create_cp(dev, VK_NULL_HANDLE, 1, &cp_ci, NULL, &pipe), VK_SUCCESS);
            verify_zero_spills(pipe);
            destroy_p(dev, pipe, NULL);
         }

         destroy_sm(dev, leaf_sm, NULL);
         destroy_sm(dev, enc_sm, NULL);
         destroy_pl(dev, pl, NULL);
      }

      /* 3. Record vkCmdBuildAccelerationStructuresKHR with RGP trace active (PAIR_TRIANGLES + ID_PREFIX_SUM markers) */
      {
         auto get_as_sizes =
            (PFN_vkGetAccelerationStructureBuildSizesKHR)get_dev_proc(dev, "vkGetAccelerationStructureBuildSizesKHR");
         auto create_buf = (PFN_vkCreateBuffer)get_dev_proc(dev, "vkCreateBuffer");
         auto destroy_buf = (PFN_vkDestroyBuffer)get_dev_proc(dev, "vkDestroyBuffer");
         auto get_mem_reqs = (PFN_vkGetBufferMemoryRequirements)get_dev_proc(dev, "vkGetBufferMemoryRequirements");
         auto alloc_mem = (PFN_vkAllocateMemory)get_dev_proc(dev, "vkAllocateMemory");
         auto free_mem = (PFN_vkFreeMemory)get_dev_proc(dev, "vkFreeMemory");
         auto bind_mem = (PFN_vkBindBufferMemory)get_dev_proc(dev, "vkBindBufferMemory");
         auto get_bda = (PFN_vkGetBufferDeviceAddress)get_dev_proc(dev, "vkGetBufferDeviceAddress");
         auto create_as = (PFN_vkCreateAccelerationStructureKHR)get_dev_proc(dev, "vkCreateAccelerationStructureKHR");
         auto destroy_as =
            (PFN_vkDestroyAccelerationStructureKHR)get_dev_proc(dev, "vkDestroyAccelerationStructureKHR");
         auto create_cpool = (PFN_vkCreateCommandPool)get_dev_proc(dev, "vkCreateCommandPool");
         auto destroy_cpool = (PFN_vkDestroyCommandPool)get_dev_proc(dev, "vkDestroyCommandPool");
         auto alloc_cmds = (PFN_vkAllocateCommandBuffers)get_dev_proc(dev, "vkAllocateCommandBuffers");
         auto begin_cmd = (PFN_vkBeginCommandBuffer)get_dev_proc(dev, "vkBeginCommandBuffer");
         auto end_cmd = (PFN_vkEndCommandBuffer)get_dev_proc(dev, "vkEndCommandBuffer");
         auto cmd_build_as =
            (PFN_vkCmdBuildAccelerationStructuresKHR)get_dev_proc(dev, "vkCmdBuildAccelerationStructuresKHR");

         const uint32_t prim_count = 4;
         VkAccelerationStructureGeometryKHR tri_geom = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR,
            .geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR,
            .geometry =
               {
                  .triangles =
                     {
                        .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR,
                        .vertexFormat = VK_FORMAT_R32G32B32_SFLOAT,
                        .vertexStride = 12,
                        .maxVertex = prim_count * 3,
                        .indexType = VK_INDEX_TYPE_UINT32,
                     },
               },
         };
         VkAccelerationStructureBuildGeometryInfoKHR size_info = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR,
            .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
            .flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR,
            .mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR,
            .geometryCount = 1,
            .pGeometries = &tri_geom,
         };
         VkAccelerationStructureBuildSizesInfoKHR sizes = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR,
         };
         get_as_sizes(dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &size_info, &prim_count, &sizes);

         VkBufferCreateInfo buf_ci = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
            .size = align64(sizes.accelerationStructureSize, 256) + align64(sizes.buildScratchSize, 256) + 4096,
            .usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR |
                     VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
         };
         VkBuffer buf = VK_NULL_HANDLE;
         ASSERT_EQ(create_buf(dev, &buf_ci, NULL, &buf), VK_SUCCESS);

         VkMemoryRequirements mem_reqs = {};
         get_mem_reqs(dev, buf, &mem_reqs);

         VkMemoryAllocateFlagsInfo alloc_flags = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
            .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
         };
         VkMemoryAllocateInfo mem_ai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = &alloc_flags,
            .allocationSize = mem_reqs.size,
            .memoryTypeIndex = 0,
         };
         VkDeviceMemory mem = VK_NULL_HANDLE;
         ASSERT_EQ(alloc_mem(dev, &mem_ai, NULL, &mem), VK_SUCCESS);
         ASSERT_EQ(bind_mem(dev, buf, mem, 0), VK_SUCCESS);

         VkBufferDeviceAddressInfo bda_info = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buf};
         VkDeviceAddress base_va = get_bda(dev, &bda_info);
         VkDeviceSize as_size = align64(sizes.accelerationStructureSize, 256);

         VkAccelerationStructureCreateInfoKHR as_ci = {
            .sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR,
            .buffer = buf,
            .offset = 0,
            .size = sizes.accelerationStructureSize,
            .type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR,
         };
         VkAccelerationStructureKHR blas = VK_NULL_HANDLE;
         ASSERT_EQ(create_as(dev, &as_ci, NULL, &blas), VK_SUCCESS);

         VkCommandPoolCreateInfo cpool_ci = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .queueFamilyIndex = 0,
         };
         VkCommandPool cpool = VK_NULL_HANDLE;
         ASSERT_EQ(create_cpool(dev, &cpool_ci, NULL, &cpool), VK_SUCCESS);

         VkCommandBufferAllocateInfo cmd_ai = {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = cpool,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
         };
         VkCommandBuffer cmd = VK_NULL_HANDLE;
         ASSERT_EQ(alloc_cmds(dev, &cmd_ai, &cmd), VK_SUCCESS);

         VkCommandBufferBeginInfo begin_ci = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
         ASSERT_EQ(begin_cmd(cmd, &begin_ci), VK_SUCCESS);

         tri_geom.geometry.triangles.vertexData.deviceAddress =
            base_va + as_size + align64(sizes.buildScratchSize, 256);
         tri_geom.geometry.triangles.indexData.deviceAddress =
            base_va + as_size + align64(sizes.buildScratchSize, 256) + 2048;

         VkAccelerationStructureBuildGeometryInfoKHR build_info = size_info;
         build_info.dstAccelerationStructure = blas;
         build_info.scratchData.deviceAddress = base_va + as_size;

         VkAccelerationStructureBuildRangeInfoKHR range_info = {.primitiveCount = prim_count};
         const VkAccelerationStructureBuildRangeInfoKHR *pRange = &range_info;
         cmd_build_as(cmd, 1, &build_info, &pRange);
         ASSERT_EQ(end_cmd(cmd), VK_SUCCESS);

         destroy_cpool(dev, cpool, NULL);
         destroy_as(dev, blas, NULL);
         destroy_buf(dev, buf, NULL);
         free_mem(dev, mem, NULL);
      }

      destroy_dev(dev, NULL);
      destroy_inst(inst, NULL);
      unset_envvars();
   }
}

TEST_F(radv_bvh4, rra_validation_and_transcoding_gfx10_3)
{
   alignas(64) uint8_t bvh_buf[512] = {};
   auto *root = reinterpret_cast<struct radv_bvh_box32_node *>(bvh_buf);
   auto *box16 = reinterpret_cast<struct radv_bvh_box16_node *>(bvh_buf + 128);
   auto *tri = reinterpret_cast<struct radv_bvh_triangle_node *>(bvh_buf + 192);

   uint32_t box16_id = (128u >> 3) | radv_bvh_node_box16;
   uint32_t tri0_id = (192u >> 3) | radv_bvh_node_triangle;
   uint32_t tri1_id = (192u >> 3) | (radv_bvh_node_triangle + 1);

   root->children[0] = box16_id;
   root->children[1] = RADV_BVH_INVALID_NODE;
   root->children[2] = RADV_BVH_INVALID_NODE;
   root->children[3] = RADV_BVH_INVALID_NODE;
   root->coords[0] = make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
   for (int i = 1; i < 4; ++i)
      root->coords[i] = {{NAN, NAN, NAN}, {NAN, NAN, NAN}};

   box16->children[0] = tri0_id;
   box16->children[1] = tri1_id;
   box16->children[2] = RADV_BVH_INVALID_NODE;
   box16->children[3] = RADV_BVH_INVALID_NODE;
   box16->coords[0] = aabb_f32_to_f16(make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f));
   box16->coords[1] = aabb_f32_to_f16(make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f));

   tri->triangle_id = 10;
   tri->triangle_id1 = 11;
   tri->geometry_id_and_flags = 0u | RADV_GEOMETRY_OPAQUE;
   tri->id = 9u | (4u << 8);

   /* 1. Valid paired quad BVH validates cleanly. */
   EXPECT_FALSE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 256, true, 0));

   /* 2. Gather & transcode valid paired quad BVH. */
   struct rra_geometry_info geom_info = {};
   struct rra_bvh_info info = {.geometry_infos = &geom_info};
   rra_gather_bvh_info_gfx10_3(bvh_buf, RADV_BVH_ROOT_NODE, &info);
   EXPECT_EQ(info.box32_count, 1u);
   EXPECT_EQ(info.box16_count, 1u);
   EXPECT_EQ(info.leaf_nodes_size, 64u);
   EXPECT_EQ(geom_info.primitive_count, 2u);

   std::vector<uint8_t> dst(RRA_ROOT_NODE_OFFSET + info.internal_nodes_size + info.leaf_nodes_size, 0);
   uint32_t parent_table[4] = {};
   uint32_t leaf_node_ids[2] = {};
   uint32_t leaf_indices[1] = {0};
   struct rra_transcoding_context tctx = {
      .src = bvh_buf,
      .dst = dst.data(),
      .dst_leaf_offset = uint32_t(RRA_ROOT_NODE_OFFSET + info.internal_nodes_size),
      .dst_internal_offset = RRA_ROOT_NODE_OFFSET,
      .parent_id_table = parent_table,
      .parent_id_table_size = sizeof(parent_table),
      .leaf_node_ids = leaf_node_ids,
      .leaf_indices = leaf_indices,
   };
   uint32_t transcoded_root =
      rra_transcode_node_gfx10_3(&tctx, 0xffffffffu, RADV_BVH_ROOT_NODE, make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f));
   uint32_t expected_root_id = radv_bvh_node_box32 | (RRA_ROOT_NODE_OFFSET >> 3);
   EXPECT_EQ(transcoded_root, expected_root_id);
   EXPECT_EQ(leaf_indices[0], 2u);
   EXPECT_EQ(leaf_node_ids[0] & ~7u, leaf_node_ids[1] & ~7u);
   EXPECT_EQ(leaf_node_ids[0] & 7u, radv_bvh_node_triangle);
   EXPECT_EQ(leaf_node_ids[1] & 7u, radv_bvh_node_triangle + 1u);

   /* 3. Corrupted node checks in rra_validate_node_gfx10_3. */
   box16->children[1] = (192u >> 3) | (radv_bvh_node_triangle + 2);
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 256, true, 0));

   box16->children[1] = (192u >> 3) | (radv_bvh_node_triangle + 3);
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 256, true, 0));

   /* Unpaired/reordered triangle1 at slot 0. */
   box16->children[0] = tri1_id;
   box16->children[1] = tri0_id;
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 256, true, 0));

   /* Orphaned triangle1 at slot 1 referencing a different 64B offset. */
   box16->children[0] = tri0_id;
   box16->children[1] = (256u >> 3) | (radv_bvh_node_triangle + 1);
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 512, true, 0));
   box16->children[1] = tri1_id;

   /* Unaligned child offset ((offset & 63) != 0 -> bits [5:3] non-zero). */
   box16->children[0] = ((192u + 8u) >> 3) | radv_bvh_node_triangle;
   box16->children[1] = RADV_BVH_INVALID_NODE;
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 512, true, 0));
   box16->children[0] = tri0_id;
   box16->children[1] = tri1_id;

   /* Truncated buffer (size leaves < 64B for triangle node). */
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 1, 240, true, 0));

   /* Leaf node when geometry_count == 0. */
   EXPECT_TRUE(rra_validate_node_gfx10_3(NULL, bvh_buf, bvh_buf, 0, 256, true, 0));

   /* 4. Corrupted transcode checks: non-NaN coords with children[i] == 0xffffffff, and orphaned triangle1. */
   root->children[1] = RADV_BVH_INVALID_NODE;
   root->coords[1] = make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f);
   struct rra_transcoding_context tctx2 = {
      .src = bvh_buf,
      .dst = dst.data(),
      .dst_leaf_offset = uint32_t(RRA_ROOT_NODE_OFFSET + info.internal_nodes_size),
      .dst_internal_offset = RRA_ROOT_NODE_OFFSET,
      .parent_id_table = NULL,
      .parent_id_table_size = 0,
      .leaf_node_ids = leaf_node_ids,
      .leaf_indices = leaf_indices,
   };
   leaf_indices[0] = 0;
   EXPECT_EQ(
      rra_transcode_node_gfx10_3(&tctx2, 0xffffffffu, RADV_BVH_ROOT_NODE, make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f)),
      expected_root_id);
   EXPECT_EQ(rra_transcode_node_gfx10_3(&tctx2, 0xffffffffu, tri1_id, make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f)),
             0xffffffffu);

   /* 5. box16 slot with NAN_F16 bounds is skipped cleanly during transcoding. */
   box16->children[2] = tri0_id;
   box16->coords[2] = {0x7e00u, 0x7e00u, 0x7e00u, 0x7e00u, 0x7e00u, 0x7e00u};
   struct rra_transcoding_context tctx3 = {
      .src = bvh_buf,
      .dst = dst.data(),
      .dst_leaf_offset = uint32_t(RRA_ROOT_NODE_OFFSET + info.internal_nodes_size),
      .dst_internal_offset = RRA_ROOT_NODE_OFFSET,
      .parent_id_table = NULL,
      .parent_id_table_size = 0,
      .leaf_node_ids = leaf_node_ids,
      .leaf_indices = leaf_indices,
   };
   leaf_indices[0] = 0;
   EXPECT_EQ(
      rra_transcode_node_gfx10_3(&tctx3, 0xffffffffu, RADV_BVH_ROOT_NODE, make_box(0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f)),
      expected_root_id);
   EXPECT_EQ(leaf_indices[0], 2u);
}
