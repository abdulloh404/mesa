/*
 * Copyright © 2026 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 *
 * End-to-end Vulkan 1.4 test for NVK on NVIDIA open-gpu-kernel-modules (GSP).
 * Loads libvulkan_nouveau.so directly via vk_icdGetInstanceProcAddr.
 */

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#undef NDEBUG
#include <assert.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xf86drm.h>

#define MESON_TEST_SKIP 77

/* #version 450
 * layout(local_size_x = 64) in;
 * layout(set = 0, binding = 0) buffer Buf { uint data[]; } b;
 * void main() { uint i = gl_GlobalInvocationID.x; b.data[i] = b.data[i] * 3u + 7u; }
 */
static const uint32_t comp_spv[] = {
   0x07230203u, 0x00010500u, 0x0008000bu, 0x00000023u, 0x00000000u, 0x00020011u, 0x00000001u, 0x0006000bu,
   0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u,
   0x0007000fu, 0x00000005u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x0000000bu, 0x00000013u, 0x00060010u,
   0x00000004u, 0x00000011u, 0x00000040u, 0x00000001u, 0x00000001u, 0x00030003u, 0x00000002u, 0x000001c2u,
   0x00040005u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x00030005u, 0x00000008u, 0x00000069u, 0x00080005u,
   0x0000000bu, 0x475f6c67u, 0x61626f6cu, 0x766e496cu, 0x7461636fu, 0x496e6f69u, 0x00000044u, 0x00030005u,
   0x00000011u, 0x00667542u, 0x00050006u, 0x00000011u, 0x00000000u, 0x61746164u, 0x00000000u, 0x00030005u,
   0x00000013u, 0x00000062u, 0x00040047u, 0x0000000bu, 0x0000000bu, 0x0000001cu, 0x00040047u, 0x00000010u,
   0x00000006u, 0x00000004u, 0x00030047u, 0x00000011u, 0x00000002u, 0x00050048u, 0x00000011u, 0x00000000u,
   0x00000023u, 0x00000000u, 0x00040047u, 0x00000013u, 0x00000021u, 0x00000000u, 0x00040047u, 0x00000013u,
   0x00000022u, 0x00000000u, 0x00040047u, 0x00000022u, 0x0000000bu, 0x00000019u, 0x00020013u, 0x00000002u,
   0x00030021u, 0x00000003u, 0x00000002u, 0x00040015u, 0x00000006u, 0x00000020u, 0x00000000u, 0x00040020u,
   0x00000007u, 0x00000007u, 0x00000006u, 0x00040017u, 0x00000009u, 0x00000006u, 0x00000003u, 0x00040020u,
   0x0000000au, 0x00000001u, 0x00000009u, 0x0004003bu, 0x0000000au, 0x0000000bu, 0x00000001u, 0x0004002bu,
   0x00000006u, 0x0000000cu, 0x00000000u, 0x00040020u, 0x0000000du, 0x00000001u, 0x00000006u, 0x0003001du,
   0x00000010u, 0x00000006u, 0x0003001eu, 0x00000011u, 0x00000010u, 0x00040020u, 0x00000012u, 0x0000000cu,
   0x00000011u, 0x0004003bu, 0x00000012u, 0x00000013u, 0x0000000cu, 0x00040015u, 0x00000014u, 0x00000020u,
   0x00000001u, 0x0004002bu, 0x00000014u, 0x00000015u, 0x00000000u, 0x00040020u, 0x00000018u, 0x0000000cu,
   0x00000006u, 0x0004002bu, 0x00000006u, 0x0000001bu, 0x00000003u, 0x0004002bu, 0x00000006u, 0x0000001du,
   0x00000007u, 0x0004002bu, 0x00000006u, 0x00000020u, 0x00000040u, 0x0004002bu, 0x00000006u, 0x00000021u,
   0x00000001u, 0x0006002cu, 0x00000009u, 0x00000022u, 0x00000020u, 0x00000021u, 0x00000021u, 0x00050036u,
   0x00000002u, 0x00000004u, 0x00000000u, 0x00000003u, 0x000200f8u, 0x00000005u, 0x0004003bu, 0x00000007u,
   0x00000008u, 0x00000007u, 0x00050041u, 0x0000000du, 0x0000000eu, 0x0000000bu, 0x0000000cu, 0x0004003du,
   0x00000006u, 0x0000000fu, 0x0000000eu, 0x0003003eu, 0x00000008u, 0x0000000fu, 0x0004003du, 0x00000006u,
   0x00000016u, 0x00000008u, 0x0004003du, 0x00000006u, 0x00000017u, 0x00000008u, 0x00060041u, 0x00000018u,
   0x00000019u, 0x00000013u, 0x00000015u, 0x00000017u, 0x0004003du, 0x00000006u, 0x0000001au, 0x00000019u,
   0x00050084u, 0x00000006u, 0x0000001cu, 0x0000001au, 0x0000001bu, 0x00050080u, 0x00000006u, 0x0000001eu,
   0x0000001cu, 0x0000001du, 0x00060041u, 0x00000018u, 0x0000001fu, 0x00000013u, 0x00000015u, 0x00000016u,
   0x0003003eu, 0x0000001fu, 0x0000001eu, 0x000100fdu, 0x00010038u,
};

/* Fullscreen triangle vertex shader */
static const uint32_t vert_spv[] = {
   0x07230203u, 0x00010500u, 0x0008000bu, 0x0000002bu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0006000bu,
   0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u,
   0x0007000fu, 0x00000000u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x0000000cu, 0x0000001du, 0x00030003u,
   0x00000002u, 0x000001c2u, 0x00040005u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x00030005u, 0x00000009u,
   0x00736f70u, 0x00060005u, 0x0000000cu, 0x565f6c67u, 0x65747265u, 0x646e4978u, 0x00007865u, 0x00060005u,
   0x0000001bu, 0x505f6c67u, 0x65567265u, 0x78657472u, 0x00000000u, 0x00060006u, 0x0000001bu, 0x00000000u,
   0x505f6c67u, 0x7469736fu, 0x006e6f69u, 0x00070006u, 0x0000001bu, 0x00000001u, 0x505f6c67u, 0x746e696fu,
   0x657a6953u, 0x00000000u, 0x00070006u, 0x0000001bu, 0x00000002u, 0x435f6c67u, 0x4470696cu, 0x61747369u,
   0x0065636eu, 0x00070006u, 0x0000001bu, 0x00000003u, 0x435f6c67u, 0x446c6c75u, 0x61747369u, 0x0065636eu,
   0x00030005u, 0x0000001du, 0x00000000u, 0x00040047u, 0x0000000cu, 0x0000000bu, 0x0000002au, 0x00030047u,
   0x0000001bu, 0x00000002u, 0x00050048u, 0x0000001bu, 0x00000000u, 0x0000000bu, 0x00000000u, 0x00050048u,
   0x0000001bu, 0x00000001u, 0x0000000bu, 0x00000001u, 0x00050048u, 0x0000001bu, 0x00000002u, 0x0000000bu,
   0x00000003u, 0x00050048u, 0x0000001bu, 0x00000003u, 0x0000000bu, 0x00000004u, 0x00020013u, 0x00000002u,
   0x00030021u, 0x00000003u, 0x00000002u, 0x00030016u, 0x00000006u, 0x00000020u, 0x00040017u, 0x00000007u,
   0x00000006u, 0x00000002u, 0x00040020u, 0x00000008u, 0x00000007u, 0x00000007u, 0x00040015u, 0x0000000au,
   0x00000020u, 0x00000001u, 0x00040020u, 0x0000000bu, 0x00000001u, 0x0000000au, 0x0004003bu, 0x0000000bu,
   0x0000000cu, 0x00000001u, 0x0004002bu, 0x0000000au, 0x0000000eu, 0x00000001u, 0x0004002bu, 0x0000000au,
   0x00000010u, 0x00000002u, 0x00040017u, 0x00000017u, 0x00000006u, 0x00000004u, 0x00040015u, 0x00000018u,
   0x00000020u, 0x00000000u, 0x0004002bu, 0x00000018u, 0x00000019u, 0x00000001u, 0x0004001cu, 0x0000001au,
   0x00000006u, 0x00000019u, 0x0006001eu, 0x0000001bu, 0x00000017u, 0x00000006u, 0x0000001au, 0x0000001au,
   0x00040020u, 0x0000001cu, 0x00000003u, 0x0000001bu, 0x0004003bu, 0x0000001cu, 0x0000001du, 0x00000003u,
   0x0004002bu, 0x0000000au, 0x0000001eu, 0x00000000u, 0x0004002bu, 0x00000006u, 0x00000020u, 0x40000000u,
   0x0004002bu, 0x00000006u, 0x00000022u, 0x3f800000u, 0x0004002bu, 0x00000006u, 0x00000025u, 0x3f000000u,
   0x00040020u, 0x00000029u, 0x00000003u, 0x00000017u, 0x00050036u, 0x00000002u, 0x00000004u, 0x00000000u,
   0x00000003u, 0x000200f8u, 0x00000005u, 0x0004003bu, 0x00000008u, 0x00000009u, 0x00000007u, 0x0004003du,
   0x0000000au, 0x0000000du, 0x0000000cu, 0x000500c4u, 0x0000000au, 0x0000000fu, 0x0000000du, 0x0000000eu,
   0x000500c7u, 0x0000000au, 0x00000011u, 0x0000000fu, 0x00000010u, 0x0004006fu, 0x00000006u, 0x00000012u,
   0x00000011u, 0x0004003du, 0x0000000au, 0x00000013u, 0x0000000cu, 0x000500c7u, 0x0000000au, 0x00000014u,
   0x00000013u, 0x00000010u, 0x0004006fu, 0x00000006u, 0x00000015u, 0x00000014u, 0x00050050u, 0x00000007u,
   0x00000016u, 0x00000012u, 0x00000015u, 0x0003003eu, 0x00000009u, 0x00000016u, 0x0004003du, 0x00000007u,
   0x0000001fu, 0x00000009u, 0x0005008eu, 0x00000007u, 0x00000021u, 0x0000001fu, 0x00000020u, 0x00050050u,
   0x00000007u, 0x00000023u, 0x00000022u, 0x00000022u, 0x00050083u, 0x00000007u, 0x00000024u, 0x00000021u,
   0x00000023u, 0x00050051u, 0x00000006u, 0x00000026u, 0x00000024u, 0x00000000u, 0x00050051u, 0x00000006u,
   0x00000027u, 0x00000024u, 0x00000001u, 0x00070050u, 0x00000017u, 0x00000028u, 0x00000026u, 0x00000027u,
   0x00000025u, 0x00000022u, 0x00050041u, 0x00000029u, 0x0000002au, 0x0000001du, 0x0000001eu, 0x0003003eu,
   0x0000002au, 0x00000028u, 0x000100fdu, 0x00010038u,
};

/* Fragment shader outputting vec4(0.25, 0.5, 0.75, 1.0) */
static const uint32_t frag_spv[] = {
   0x07230203u, 0x00010500u, 0x0008000bu, 0x0000000fu, 0x00000000u, 0x00020011u, 0x00000001u, 0x0006000bu,
   0x00000001u, 0x4c534c47u, 0x6474732eu, 0x3035342eu, 0x00000000u, 0x0003000eu, 0x00000000u, 0x00000001u,
   0x0006000fu, 0x00000004u, 0x00000004u, 0x6e69616du, 0x00000000u, 0x00000009u, 0x00030010u, 0x00000004u,
   0x00000007u, 0x00030003u, 0x00000002u, 0x000001c2u, 0x00040005u, 0x00000004u, 0x6e69616du, 0x00000000u,
   0x00050005u, 0x00000009u, 0x4374756fu, 0x726f6c6fu, 0x00000000u, 0x00040047u, 0x00000009u, 0x0000001eu,
   0x00000000u, 0x00020013u, 0x00000002u, 0x00030021u, 0x00000003u, 0x00000002u, 0x00030016u, 0x00000006u,
   0x00000020u, 0x00040017u, 0x00000007u, 0x00000006u, 0x00000004u, 0x00040020u, 0x00000008u, 0x00000003u,
   0x00000007u, 0x0004003bu, 0x00000008u, 0x00000009u, 0x00000003u, 0x0004002bu, 0x00000006u, 0x0000000au,
   0x3e800000u, 0x0004002bu, 0x00000006u, 0x0000000bu, 0x3f000000u, 0x0004002bu, 0x00000006u, 0x0000000cu,
   0x3f400000u, 0x0004002bu, 0x00000006u, 0x0000000du, 0x3f800000u, 0x0007002cu, 0x00000007u, 0x0000000eu,
   0x0000000au, 0x0000000bu, 0x0000000cu, 0x0000000du, 0x00050036u, 0x00000002u, 0x00000004u, 0x00000000u,
   0x00000003u, 0x000200f8u, 0x00000005u, 0x0003003eu, 0x00000009u, 0x0000000eu, 0x000100fdu, 0x00010038u,
};

static bool
has_nvidia_drm_render_node(void)
{
   drmDevicePtr devs[16];
   int n = drmGetDevices2(0, devs, 16);
   if (n <= 0)
      return false;

   bool found = false;
   for (int i = 0; i < n && !found; i++) {
      if (!(devs[i]->available_nodes & (1 << DRM_NODE_RENDER)))
         continue;
      int fd = open(devs[i]->nodes[DRM_NODE_RENDER], O_RDWR | O_CLOEXEC);
      if (fd < 0)
         continue;
      drmVersionPtr ver = drmGetVersion(fd);
      if (ver) {
         if (ver->name_len == 10 && strncmp(ver->name, "nvidia-drm", 10) == 0)
            found = true;
         drmFreeVersion(ver);
      }
      close(fd);
   }
   drmFreeDevices(devs, n);
   return found && access("/dev/nvidiactl", R_OK | W_OK) == 0;
}

static uint32_t
find_mem_type(const VkPhysicalDeviceMemoryProperties *mp,
              uint32_t type_bits,
              VkMemoryPropertyFlags req)
{
   for (uint32_t i = 0; i < mp->memoryTypeCount; i++) {
      if ((type_bits & (1u << i)) &&
          (mp->memoryTypes[i].propertyFlags & req) == req)
         return i;
   }
   abort();
}

int
main(int argc, char **argv)
{
   if (argc < 2) {
      fprintf(stderr, "Usage: %s <path/to/libvulkan_nouveau.so>\n", argv[0]);
      return 1;
   }

   if (!has_nvidia_drm_render_node()) {
      fprintf(stderr, "No nvidia-drm render node available; skipping.\n");
      return MESON_TEST_SKIP;
   }

   void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   assert(lib != NULL);

   PFN_vkGetInstanceProcAddr gipa =
      (PFN_vkGetInstanceProcAddr)dlsym(lib, "vk_icdGetInstanceProcAddr");
   assert(gipa != NULL);

#define INST_FN(name) PFN_##name p_##name = (PFN_##name)gipa(inst, #name); assert(p_##name)
#define DEV_FN(name)  PFN_##name p_##name = (PFN_##name)p_vkGetDeviceProcAddr(dev, #name); assert(p_##name)

   PFN_vkCreateInstance p_vkCreateInstance =
      (PFN_vkCreateInstance)gipa(VK_NULL_HANDLE, "vkCreateInstance");
   assert(p_vkCreateInstance != NULL);

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .apiVersion = VK_API_VERSION_1_3,
   };
   VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkInstance inst = VK_NULL_HANDLE;
   assert(p_vkCreateInstance(&ici, NULL, &inst) == VK_SUCCESS);

   INST_FN(vkDestroyInstance);
   INST_FN(vkEnumeratePhysicalDevices);
   INST_FN(vkGetPhysicalDeviceProperties2);
   INST_FN(vkGetPhysicalDeviceQueueFamilyProperties);
   INST_FN(vkGetPhysicalDeviceMemoryProperties);
   INST_FN(vkCreateDevice);
   INST_FN(vkGetDeviceProcAddr);

   uint32_t pdev_count = 0;
   assert(p_vkEnumeratePhysicalDevices(inst, &pdev_count, NULL) == VK_SUCCESS);
   if (pdev_count == 0) {
      p_vkDestroyInstance(inst, NULL);
      dlclose(lib);
      return MESON_TEST_SKIP;
   }

   VkPhysicalDevice pdevs[8];
   if (pdev_count > 8)
      pdev_count = 8;
   assert(p_vkEnumeratePhysicalDevices(inst, &pdev_count, pdevs) == VK_SUCCESS);
   VkPhysicalDevice pdev = pdevs[0];

   VkPhysicalDeviceDriverProperties drv_props = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
   };
   VkPhysicalDeviceProperties2 props2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
      .pNext = &drv_props,
   };
   p_vkGetPhysicalDeviceProperties2(pdev, &props2);
   assert(drv_props.driverID == VK_DRIVER_ID_MESA_NVK);

   VkPhysicalDeviceMemoryProperties mem_props;
   p_vkGetPhysicalDeviceMemoryProperties(pdev, &mem_props);

   uint32_t qf_count = 0;
   p_vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qf_count, NULL);
   VkQueueFamilyProperties qfs[8];
   assert(qf_count > 0 && qf_count <= 8);
   p_vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qf_count, qfs);

   uint32_t gfx_qf = UINT32_MAX, xfer_qf = UINT32_MAX;
   for (uint32_t i = 0; i < qf_count; i++) {
      if ((qfs[i].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_SPARSE_BINDING_BIT)) ==
          (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_SPARSE_BINDING_BIT) &&
          gfx_qf == UINT32_MAX)
         gfx_qf = i;
      else if ((qfs[i].queueFlags & VK_QUEUE_TRANSFER_BIT) &&
               !(qfs[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
               xfer_qf == UINT32_MAX)
         xfer_qf = i;
   }
   assert(gfx_qf != UINT32_MAX);

   float qprio = 1.0f;
   VkDeviceQueueCreateInfo qcis[2] = {
      {
         .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
         .queueFamilyIndex = gfx_qf,
         .queueCount = 1,
         .pQueuePriorities = &qprio,
      },
      {
         .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
         .queueFamilyIndex = xfer_qf,
         .queueCount = 1,
         .pQueuePriorities = &qprio,
      },
   };

   VkPhysicalDeviceVulkan13Features f13 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
      .dynamicRendering = VK_TRUE,
      .synchronization2 = VK_TRUE,
   };
   VkPhysicalDeviceVulkan12Features f12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .pNext = &f13,
      .timelineSemaphore = VK_TRUE,
   };
   VkPhysicalDeviceFeatures f10 = {
      .sparseBinding = VK_TRUE,
      .sparseResidencyBuffer = VK_TRUE,
   };
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = &f12,
      .queueCreateInfoCount = xfer_qf != UINT32_MAX ? 2u : 1u,
      .pQueueCreateInfos = qcis,
      .pEnabledFeatures = &f10,
   };

   VkDevice dev = VK_NULL_HANDLE;
   assert(p_vkCreateDevice(pdev, &dci, NULL, &dev) == VK_SUCCESS);

   DEV_FN(vkDestroyDevice);
   DEV_FN(vkGetDeviceQueue);
   DEV_FN(vkCreateBuffer);
   DEV_FN(vkDestroyBuffer);
   DEV_FN(vkGetBufferMemoryRequirements);
   DEV_FN(vkAllocateMemory);
   DEV_FN(vkFreeMemory);
   DEV_FN(vkBindBufferMemory);
   DEV_FN(vkMapMemory);
   DEV_FN(vkCreateImage);
   DEV_FN(vkDestroyImage);
   DEV_FN(vkGetImageMemoryRequirements);
   DEV_FN(vkBindImageMemory);
   DEV_FN(vkCreateImageView);
   DEV_FN(vkDestroyImageView);
   DEV_FN(vkCreateShaderModule);
   DEV_FN(vkDestroyShaderModule);
   DEV_FN(vkCreateDescriptorSetLayout);
   DEV_FN(vkDestroyDescriptorSetLayout);
   DEV_FN(vkCreateDescriptorPool);
   DEV_FN(vkDestroyDescriptorPool);
   DEV_FN(vkAllocateDescriptorSets);
   DEV_FN(vkUpdateDescriptorSets);
   DEV_FN(vkCreatePipelineLayout);
   DEV_FN(vkDestroyPipelineLayout);
   DEV_FN(vkCreateComputePipelines);
   DEV_FN(vkCreateGraphicsPipelines);
   DEV_FN(vkDestroyPipeline);
   DEV_FN(vkCreateCommandPool);
   DEV_FN(vkDestroyCommandPool);
   DEV_FN(vkAllocateCommandBuffers);
   DEV_FN(vkBeginCommandBuffer);
   DEV_FN(vkEndCommandBuffer);
   DEV_FN(vkCmdBindPipeline);
   DEV_FN(vkCmdBindDescriptorSets);
   DEV_FN(vkCmdDispatch);
   DEV_FN(vkCmdCopyBuffer);
   DEV_FN(vkCmdPipelineBarrier2);
   DEV_FN(vkCmdBeginRendering);
   DEV_FN(vkCmdEndRendering);
   DEV_FN(vkCmdSetViewport);
   DEV_FN(vkCmdSetScissor);
   DEV_FN(vkCmdDraw);
   DEV_FN(vkCmdCopyImageToBuffer);
   DEV_FN(vkCreateSemaphore);
   DEV_FN(vkDestroySemaphore);
   DEV_FN(vkWaitSemaphores);
   DEV_FN(vkQueueSubmit2);
   DEV_FN(vkQueueBindSparse);
   DEV_FN(vkQueueWaitIdle);

   VkQueue gfx_q = VK_NULL_HANDLE, xfer_q = VK_NULL_HANDLE;
   p_vkGetDeviceQueue(dev, gfx_qf, 0, &gfx_q);
   if (xfer_qf != UINT32_MAX)
      p_vkGetDeviceQueue(dev, xfer_qf, 0, &xfer_q);
   else
      xfer_q = gfx_q;

   /* 1. Compute dispatch + cross-queue Timeline Semaphore + Sparse Buffer */
   VkBuffer sparse_buf = VK_NULL_HANDLE, out_buf = VK_NULL_HANDLE;
   VkBufferCreateInfo sbci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT,
      .size = 131072, /* Page 0 (64K) bound, Page 1 (64K) unbound sparse-zero */
      .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
   };
   assert(p_vkCreateBuffer(dev, &sbci, NULL, &sparse_buf) == VK_SUCCESS);

   VkMemoryRequirements sreq;
   p_vkGetBufferMemoryRequirements(dev, sparse_buf, &sreq);
   assert(sreq.alignment <= 65536);

   VkMemoryAllocateInfo smai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = 65536,
      .memoryTypeIndex = find_mem_type(&mem_props, sreq.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
   };
   VkDeviceMemory page0_mem = VK_NULL_HANDLE;
   assert(p_vkAllocateMemory(dev, &smai, NULL, &page0_mem) == VK_SUCCESS);
   uint32_t *page0_cpu = NULL;
   assert(p_vkMapMemory(dev, page0_mem, 0, 65536, 0, (void **)&page0_cpu) == VK_SUCCESS);
   for (uint32_t i = 0; i < 16384; i++)
      page0_cpu[i] = i + 10u;

   VkBufferCreateInfo obci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = 131072,
      .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
   };
   assert(p_vkCreateBuffer(dev, &obci, NULL, &out_buf) == VK_SUCCESS);
   VkMemoryRequirements oreq;
   p_vkGetBufferMemoryRequirements(dev, out_buf, &oreq);
   VkMemoryAllocateInfo omai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = oreq.size,
      .memoryTypeIndex = find_mem_type(&mem_props, oreq.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                       VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
   };
   VkDeviceMemory out_mem = VK_NULL_HANDLE;
   assert(p_vkAllocateMemory(dev, &omai, NULL, &out_mem) == VK_SUCCESS);
   assert(p_vkBindBufferMemory(dev, out_buf, out_mem, 0) == VK_SUCCESS);
   uint32_t *out_cpu = NULL;
   assert(p_vkMapMemory(dev, out_mem, 0, 131072, 0, (void **)&out_cpu) == VK_SUCCESS);
   memset(out_cpu, 0xff, 131072);

   VkSemaphoreTypeCreateInfo stci = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
      .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
      .initialValue = 0,
   };
   VkSemaphoreCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
      .pNext = &stci,
   };
   VkSemaphore tl_sem = VK_NULL_HANDLE;
   assert(p_vkCreateSemaphore(dev, &sci, NULL, &tl_sem) == VK_SUCCESS);

   /* Bind Page 0 [0..64K) of sparse_buf, signal timeline = 1 */
   uint64_t sig1 = 1;
   VkTimelineSemaphoreSubmitInfo tssi_bind = {
      .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
      .signalSemaphoreValueCount = 1,
      .pSignalSemaphoreValues = &sig1,
   };
   VkSparseMemoryBind smb = {
      .resourceOffset = 0,
      .size = 65536,
      .memory = page0_mem,
      .memoryOffset = 0,
   };
   VkSparseBufferMemoryBindInfo sbmb = {
      .buffer = sparse_buf,
      .bindCount = 1,
      .pBinds = &smb,
   };
   VkBindSparseInfo bsi = {
      .sType = VK_STRUCTURE_TYPE_BIND_SPARSE_INFO,
      .pNext = &tssi_bind,
      .bufferBindCount = 1,
      .pBufferBinds = &sbmb,
      .signalSemaphoreCount = 1,
      .pSignalSemaphores = &tl_sem,
   };
   assert(p_vkQueueBindSparse(gfx_q, 1, &bsi, VK_NULL_HANDLE) == VK_SUCCESS);

   /* Create compute pipeline operating on sparse_buf[0..32768) */
   VkDescriptorSetLayoutBinding dslb = {
      .binding = 0,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .descriptorCount = 1,
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
   };
   VkDescriptorSetLayoutCreateInfo dslci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = 1,
      .pBindings = &dslb,
   };
   VkDescriptorSetLayout dsl = VK_NULL_HANDLE;
   assert(p_vkCreateDescriptorSetLayout(dev, &dslci, NULL, &dsl) == VK_SUCCESS);

   VkPipelineLayoutCreateInfo plci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = 1,
      .pSetLayouts = &dsl,
   };
   VkPipelineLayout comp_pl = VK_NULL_HANDLE;
   assert(p_vkCreatePipelineLayout(dev, &plci, NULL, &comp_pl) == VK_SUCCESS);

   VkShaderModuleCreateInfo smci = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = sizeof(comp_spv),
      .pCode = comp_spv,
   };
   VkShaderModule comp_mod = VK_NULL_HANDLE;
   assert(p_vkCreateShaderModule(dev, &smci, NULL, &comp_mod) == VK_SUCCESS);

   VkComputePipelineCreateInfo cpci = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
         .stage = VK_SHADER_STAGE_COMPUTE_BIT,
         .module = comp_mod,
         .pName = "main",
      },
      .layout = comp_pl,
   };
   VkPipeline comp_pipe = VK_NULL_HANDLE;
   assert(p_vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpci, NULL, &comp_pipe) == VK_SUCCESS);

   VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
   VkDescriptorPoolCreateInfo dpci = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 1,
      .pPoolSizes = &dps,
   };
   VkDescriptorPool dpool = VK_NULL_HANDLE;
   assert(p_vkCreateDescriptorPool(dev, &dpci, NULL, &dpool) == VK_SUCCESS);

   VkDescriptorSetAllocateInfo dsai = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = dpool,
      .descriptorSetCount = 1,
      .pSetLayouts = &dsl,
   };
   VkDescriptorSet dset = VK_NULL_HANDLE;
   assert(p_vkAllocateDescriptorSets(dev, &dsai, &dset) == VK_SUCCESS);

   VkDescriptorBufferInfo dbi = { sparse_buf, 0, VK_WHOLE_SIZE };
   VkWriteDescriptorSet wds = {
      .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
      .dstSet = dset,
      .dstBinding = 0,
      .descriptorCount = 1,
      .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
      .pBufferInfo = &dbi,
   };
   p_vkUpdateDescriptorSets(dev, 1, &wds, 0, NULL);

   VkCommandPoolCreateInfo cp_gfx_ci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = gfx_qf,
   };
   VkCommandPool gfx_pool = VK_NULL_HANDLE, xfer_pool = VK_NULL_HANDLE;
   assert(p_vkCreateCommandPool(dev, &cp_gfx_ci, NULL, &gfx_pool) == VK_SUCCESS);
   VkCommandPoolCreateInfo cp_xfer_ci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = xfer_qf != UINT32_MAX ? xfer_qf : gfx_qf,
   };
   assert(p_vkCreateCommandPool(dev, &cp_xfer_ci, NULL, &xfer_pool) == VK_SUCCESS);

   VkCommandBuffer gfx_cbs[2], xfer_cb;
   VkCommandBufferAllocateInfo cbai_gfx = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = gfx_pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 2,
   };
   assert(p_vkAllocateCommandBuffers(dev, &cbai_gfx, gfx_cbs) == VK_SUCCESS);
   VkCommandBufferAllocateInfo cbai_xfer = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = xfer_pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   assert(p_vkAllocateCommandBuffers(dev, &cbai_xfer, &xfer_cb) == VK_SUCCESS);

   VkCommandBufferBeginInfo cbbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
   assert(p_vkBeginCommandBuffer(gfx_cbs[0], &cbbi) == VK_SUCCESS);
   p_vkCmdBindPipeline(gfx_cbs[0], VK_PIPELINE_BIND_POINT_COMPUTE, comp_pipe);
   p_vkCmdBindDescriptorSets(gfx_cbs[0], VK_PIPELINE_BIND_POINT_COMPUTE, comp_pl, 0, 1, &dset, 0, NULL);
   p_vkCmdDispatch(gfx_cbs[0], 512, 1, 1); /* 32768 elements = 128 KiB */
   assert(p_vkEndCommandBuffer(gfx_cbs[0]) == VK_SUCCESS);

   assert(p_vkBeginCommandBuffer(xfer_cb, &cbbi) == VK_SUCCESS);
   VkBufferCopy bcopy = { 0, 0, 131072 };
   p_vkCmdCopyBuffer(xfer_cb, sparse_buf, out_buf, 1, &bcopy);
   assert(p_vkEndCommandBuffer(xfer_cb) == VK_SUCCESS);

   /* Submit compute waiting on timeline=1, signaling timeline=2 */
   VkSemaphoreSubmitInfo wait_1 = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = tl_sem,
      .value = 1,
      .stageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
   };
   VkSemaphoreSubmitInfo sig_2 = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = tl_sem,
      .value = 2,
      .stageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
   };
   VkCommandBufferSubmitInfo cbsi0 = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
      .commandBuffer = gfx_cbs[0],
   };
   VkSubmitInfo2 si_comp = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
      .waitSemaphoreInfoCount = 1,
      .pWaitSemaphoreInfos = &wait_1,
      .commandBufferInfoCount = 1,
      .pCommandBufferInfos = &cbsi0,
      .signalSemaphoreInfoCount = 1,
      .pSignalSemaphoreInfos = &sig_2,
   };
   assert(p_vkQueueSubmit2(gfx_q, 1, &si_comp, VK_NULL_HANDLE) == VK_SUCCESS);

   /* Submit async transfer copy waiting on timeline=2, signaling timeline=3 */
   VkSemaphoreSubmitInfo wait_2 = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = tl_sem,
      .value = 2,
      .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
   };
   VkSemaphoreSubmitInfo sig_3 = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
      .semaphore = tl_sem,
      .value = 3,
      .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
   };
   VkCommandBufferSubmitInfo cbsi_xfer = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
      .commandBuffer = xfer_cb,
   };
   VkSubmitInfo2 si_xfer = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
      .waitSemaphoreInfoCount = 1,
      .pWaitSemaphoreInfos = &wait_2,
      .commandBufferInfoCount = 1,
      .pCommandBufferInfos = &cbsi_xfer,
      .signalSemaphoreInfoCount = 1,
      .pSignalSemaphoreInfos = &sig_3,
   };
   assert(p_vkQueueSubmit2(xfer_q, 1, &si_xfer, VK_NULL_HANDLE) == VK_SUCCESS);

   uint64_t wait_val = 3;
   VkSemaphoreWaitInfo swi = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
      .semaphoreCount = 1,
      .pSemaphores = &tl_sem,
      .pValues = &wait_val,
   };
   assert(p_vkWaitSemaphores(dev, &swi, UINT64_MAX) == VK_SUCCESS);

   /* Page 0 [0..16384): (i + 10) * 3 + 7; Page 1 [16384..32768): unbound sparse-zero == 0 */
   for (uint32_t i = 0; i < 16384; i++)
      assert(out_cpu[i] == (i + 10u) * 3u + 7u);
   for (uint32_t i = 16384; i < 32768; i++)
      assert(out_cpu[i] == 0u);

   /* 2. 3D Dynamic Rendering into optimal compressed color + depth attachments */
   VkImageCreateInfo col_ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .extent = { 64, 64, 1 },
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
   };
   VkImage col_img = VK_NULL_HANDLE, dep_img = VK_NULL_HANDLE;
   assert(p_vkCreateImage(dev, &col_ici, NULL, &col_img) == VK_SUCCESS);

   VkImageCreateInfo dep_ici = col_ici;
   dep_ici.format = VK_FORMAT_D32_SFLOAT;
   dep_ici.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
   assert(p_vkCreateImage(dev, &dep_ici, NULL, &dep_img) == VK_SUCCESS);

   VkMemoryRequirements creq, dreq;
   p_vkGetImageMemoryRequirements(dev, col_img, &creq);
   p_vkGetImageMemoryRequirements(dev, dep_img, &dreq);

   VkMemoryDedicatedAllocateInfo col_ded = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = col_img,
   };
   VkMemoryAllocateInfo cmai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &col_ded,
      .allocationSize = creq.size,
      .memoryTypeIndex = find_mem_type(&mem_props, creq.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
   };
   VkDeviceMemory col_mem = VK_NULL_HANDLE, dep_mem = VK_NULL_HANDLE;
   assert(p_vkAllocateMemory(dev, &cmai, NULL, &col_mem) == VK_SUCCESS);
   assert(p_vkBindImageMemory(dev, col_img, col_mem, 0) == VK_SUCCESS);

   VkMemoryDedicatedAllocateInfo dep_ded = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = dep_img,
   };
   VkMemoryAllocateInfo dmai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &dep_ded,
      .allocationSize = dreq.size,
      .memoryTypeIndex = find_mem_type(&mem_props, dreq.memoryTypeBits,
                                       VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
   };
   assert(p_vkAllocateMemory(dev, &dmai, NULL, &dep_mem) == VK_SUCCESS);
   assert(p_vkBindImageMemory(dev, dep_img, dep_mem, 0) == VK_SUCCESS);

   VkImageViewCreateInfo col_ivci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = col_img,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
   };
   VkImageView col_view = VK_NULL_HANDLE, dep_view = VK_NULL_HANDLE;
   assert(p_vkCreateImageView(dev, &col_ivci, NULL, &col_view) == VK_SUCCESS);

   VkImageViewCreateInfo dep_ivci = col_ivci;
   dep_ivci.image = dep_img;
   dep_ivci.format = VK_FORMAT_D32_SFLOAT;
   dep_ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
   assert(p_vkCreateImageView(dev, &dep_ivci, NULL, &dep_view) == VK_SUCCESS);

   VkShaderModule vs_mod = VK_NULL_HANDLE, fs_mod = VK_NULL_HANDLE;
   VkShaderModuleCreateInfo vsmci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(vert_spv), vert_spv };
   VkShaderModuleCreateInfo fsmci = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, sizeof(frag_spv), frag_spv };
   assert(p_vkCreateShaderModule(dev, &vsmci, NULL, &vs_mod) == VK_SUCCESS);
   assert(p_vkCreateShaderModule(dev, &fsmci, NULL, &fs_mod) == VK_SUCCESS);

   VkPipelineLayoutCreateInfo gplci = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
   VkPipelineLayout gfx_pl = VK_NULL_HANDLE;
   assert(p_vkCreatePipelineLayout(dev, &gplci, NULL, &gfx_pl) == VK_SUCCESS);

   VkFormat col_fmt = VK_FORMAT_R8G8B8A8_UNORM;
   VkPipelineRenderingCreateInfo prci = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
      .colorAttachmentCount = 1,
      .pColorAttachmentFormats = &col_fmt,
      .depthAttachmentFormat = VK_FORMAT_D32_SFLOAT,
   };
   VkPipelineShaderStageCreateInfo stages[2] = {
      { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_VERTEX_BIT, vs_mod, "main", NULL },
      { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, NULL, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs_mod, "main", NULL },
   };
   VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
   VkPipelineInputAssemblyStateCreateInfo ia = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
      .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
   };
   VkPipelineViewportStateCreateInfo vp = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
      .viewportCount = 1,
      .scissorCount = 1,
   };
   VkPipelineRasterizationStateCreateInfo rs = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
      .polygonMode = VK_POLYGON_MODE_FILL,
      .cullMode = VK_CULL_MODE_NONE,
      .lineWidth = 1.0f,
   };
   VkPipelineMultisampleStateCreateInfo ms = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
      .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
   };
   VkPipelineDepthStencilStateCreateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
      .depthTestEnable = VK_TRUE,
      .depthWriteEnable = VK_TRUE,
      .depthCompareOp = VK_COMPARE_OP_LESS,
   };
   VkPipelineColorBlendAttachmentState cba = { .colorWriteMask = 0xf };
   VkPipelineColorBlendStateCreateInfo cb = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
      .attachmentCount = 1,
      .pAttachments = &cba,
   };
   VkDynamicState dyn_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
   VkPipelineDynamicStateCreateInfo dyn = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
      .dynamicStateCount = 2,
      .pDynamicStates = dyn_states,
   };
   VkGraphicsPipelineCreateInfo gpci = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .pNext = &prci,
      .stageCount = 2,
      .pStages = stages,
      .pVertexInputState = &vi,
      .pInputAssemblyState = &ia,
      .pViewportState = &vp,
      .pRasterizationState = &rs,
      .pMultisampleState = &ms,
      .pDepthStencilState = &ds,
      .pColorBlendState = &cb,
      .pDynamicState = &dyn,
      .layout = gfx_pl,
   };
   VkPipeline gfx_pipe = VK_NULL_HANDLE;
   assert(p_vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpci, NULL, &gfx_pipe) == VK_SUCCESS);

   assert(p_vkBeginCommandBuffer(gfx_cbs[1], &cbbi) == VK_SUCCESS);

   VkImageMemoryBarrier2 ib_in[2] = {
      {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
         .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
         .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
         .image = col_img,
         .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
      },
      {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
         .dstStageMask = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
         .dstAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
         .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
         .image = dep_img,
         .subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 },
      },
   };
   VkDependencyInfo dep_in = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .imageMemoryBarrierCount = 2,
      .pImageMemoryBarriers = ib_in,
   };
   p_vkCmdPipelineBarrier2(gfx_cbs[1], &dep_in);

   VkRenderingAttachmentInfo col_att = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = col_view,
      .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue.color.float32 = { 0.0f, 0.0f, 0.0f, 1.0f },
   };
   VkRenderingAttachmentInfo dep_att = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
      .imageView = dep_view,
      .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
      .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
      .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
      .clearValue.depthStencil.depth = 1.0f,
   };
   VkRenderingInfo ri = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
      .renderArea = { { 0, 0 }, { 64, 64 } },
      .layerCount = 1,
      .colorAttachmentCount = 1,
      .pColorAttachments = &col_att,
      .pDepthAttachment = &dep_att,
   };
   p_vkCmdBeginRendering(gfx_cbs[1], &ri);
   VkViewport viewport = { 0.0f, 0.0f, 64.0f, 64.0f, 0.0f, 1.0f };
   VkRect2D scissor = { { 0, 0 }, { 64, 64 } };
   p_vkCmdSetViewport(gfx_cbs[1], 0, 1, &viewport);
   p_vkCmdSetScissor(gfx_cbs[1], 0, 1, &scissor);
   p_vkCmdBindPipeline(gfx_cbs[1], VK_PIPELINE_BIND_POINT_GRAPHICS, gfx_pipe);
   p_vkCmdDraw(gfx_cbs[1], 3, 1, 0, 0);
   p_vkCmdEndRendering(gfx_cbs[1]);

   VkImageMemoryBarrier2 ib_out = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
      .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT,
      .dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
      .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
      .image = col_img,
      .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
   };
   VkDependencyInfo dep_out = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .imageMemoryBarrierCount = 1,
      .pImageMemoryBarriers = &ib_out,
   };
   p_vkCmdPipelineBarrier2(gfx_cbs[1], &dep_out);

   VkBufferImageCopy bic = {
      .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
      .imageExtent = { 64, 64, 1 },
   };
   memset(out_cpu, 0, 64 * 64 * 4);
   p_vkCmdCopyImageToBuffer(gfx_cbs[1], col_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                            out_buf, 1, &bic);
   assert(p_vkEndCommandBuffer(gfx_cbs[1]) == VK_SUCCESS);

   VkCommandBufferSubmitInfo cbsi1 = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
      .commandBuffer = gfx_cbs[1],
   };
   VkSubmitInfo2 si_gfx = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
      .commandBufferInfoCount = 1,
      .pCommandBufferInfos = &cbsi1,
   };
   assert(p_vkQueueSubmit2(gfx_q, 1, &si_gfx, VK_NULL_HANDLE) == VK_SUCCESS);
   assert(p_vkQueueWaitIdle(gfx_q) == VK_SUCCESS);

   const uint8_t *px = (const uint8_t *)out_cpu;
   for (uint32_t i = 0; i < 64 * 64; i++) {
      assert(abs((int)px[i * 4 + 0] - 64) <= 1);
      assert(abs((int)px[i * 4 + 1] - 128) <= 1);
      assert(abs((int)px[i * 4 + 2] - 191) <= 1);
      assert(px[i * 4 + 3] == 255);
   }

   p_vkDestroyPipeline(dev, gfx_pipe, NULL);
   p_vkDestroyPipelineLayout(dev, gfx_pl, NULL);
   p_vkDestroyShaderModule(dev, fs_mod, NULL);
   p_vkDestroyShaderModule(dev, vs_mod, NULL);
   p_vkDestroyImageView(dev, dep_view, NULL);
   p_vkDestroyImageView(dev, col_view, NULL);
   p_vkDestroyImage(dev, dep_img, NULL);
   p_vkDestroyImage(dev, col_img, NULL);
   p_vkFreeMemory(dev, dep_mem, NULL);
   p_vkFreeMemory(dev, col_mem, NULL);

   p_vkDestroyCommandPool(dev, xfer_pool, NULL);
   p_vkDestroyCommandPool(dev, gfx_pool, NULL);
   p_vkDestroyDescriptorPool(dev, dpool, NULL);
   p_vkDestroyPipeline(dev, comp_pipe, NULL);
   p_vkDestroyShaderModule(dev, comp_mod, NULL);
   p_vkDestroyPipelineLayout(dev, comp_pl, NULL);
   p_vkDestroyDescriptorSetLayout(dev, dsl, NULL);
   p_vkDestroySemaphore(dev, tl_sem, NULL);
   p_vkDestroyBuffer(dev, out_buf, NULL);
   p_vkFreeMemory(dev, out_mem, NULL);
   p_vkDestroyBuffer(dev, sparse_buf, NULL);
   p_vkFreeMemory(dev, page0_mem, NULL);

   p_vkDestroyDevice(dev, NULL);
   p_vkDestroyInstance(inst, NULL);
   dlclose(lib);

   return 0;
}
