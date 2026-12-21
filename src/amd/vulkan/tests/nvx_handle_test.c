/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 *
 * Standalone VK_NVX_binary_import / VK_NVX_image_view_handle test. Build with:
 *   cc -I<mesa>/include -o nvx_handle_test nvx_handle_test.c -lvulkan
 */

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#define SLOT_SIZE  128
#define POOL_SLOTS 4096

#define CHECK(x)                                                                                                       \
   do {                                                                                                                \
      VkResult r_ = (x);                                                                                               \
      if (r_ != VK_SUCCESS) {                                                                                          \
         fprintf(stderr, "%s failed: %d\n", #x, r_);                                                                   \
         exit(1);                                                                                                      \
      }                                                                                                                \
   } while (0)

#define EXPECT(cond)                                                                                                   \
   do {                                                                                                                \
      if (!(cond)) {                                                                                                   \
         fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                               \
         exit(1);                                                                                                      \
      }                                                                                                                \
   } while (0)

static VkInstance instance;
static VkPhysicalDevice pdev;
static VkDevice dev;
static VkQueue queue;
static uint32_t qfam;

static PFN_vkGetImageViewHandleNVX pGetHandle;
static PFN_vkGetImageViewHandle64NVX pGetHandle64;
static PFN_vkGetImageViewAddressNVX pGetAddress;
static PFN_vkGetDeviceCombinedImageSamplerIndexNVX pGetCombined;
static PFN_vkCreateCuModuleNVX pCreateModule;
static PFN_vkCreateCuFunctionNVX pCreateFunction;
static PFN_vkDestroyCuModuleNVX pDestroyModule;
static PFN_vkDestroyCuFunctionNVX pDestroyFunction;
static PFN_vkCmdCuLaunchKernelNVX pLaunch;

static uint32_t
find_memory(uint32_t type_bits, VkMemoryPropertyFlags props)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(pdev, &mp);
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++) {
      if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
         return i;
   }
   fprintf(stderr, "no memory type\n");
   exit(1);
}

static void
setup(void)
{
   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .apiVersion = VK_API_VERSION_1_2,
   };
   VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   CHECK(vkCreateInstance(&ici, NULL, &instance));

   uint32_t n = 1;
   CHECK(vkEnumeratePhysicalDevices(instance, &n, &pdev));
   EXPECT(n == 1);

   uint32_t qn = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qn, NULL);
   VkQueueFamilyProperties *qp = calloc(qn, sizeof(*qp));
   vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qn, qp);
   qfam = UINT32_MAX;
   for (uint32_t i = 0; i < qn; i++) {
      if (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
         qfam = i;
         break;
      }
   }
   EXPECT(qfam != UINT32_MAX);
   free(qp);

   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = qfam,
      .queueCount = 1,
      .pQueuePriorities = &prio,
   };
   VkPhysicalDeviceVulkan12Features f12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
      .bufferDeviceAddress = VK_TRUE,
   };
   const char *exts[] = {VK_NVX_BINARY_IMPORT_EXTENSION_NAME, VK_NVX_IMAGE_VIEW_HANDLE_EXTENSION_NAME};
   VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = &f12,
      .queueCreateInfoCount = 1,
      .pQueueCreateInfos = &qci,
      .enabledExtensionCount = 2,
      .ppEnabledExtensionNames = exts,
   };
   CHECK(vkCreateDevice(pdev, &dci, NULL, &dev));
   vkGetDeviceQueue(dev, qfam, 0, &queue);

#define LOAD(var, name)                                                                                                \
   var = (PFN_##name)vkGetDeviceProcAddr(dev, #name);                                                                  \
   EXPECT(var != NULL)
   LOAD(pGetHandle, vkGetImageViewHandleNVX);
   LOAD(pGetHandle64, vkGetImageViewHandle64NVX);
   LOAD(pGetAddress, vkGetImageViewAddressNVX);
   LOAD(pGetCombined, vkGetDeviceCombinedImageSamplerIndexNVX);
   LOAD(pCreateModule, vkCreateCuModuleNVX);
   LOAD(pCreateFunction, vkCreateCuFunctionNVX);
   LOAD(pDestroyModule, vkDestroyCuModuleNVX);
   LOAD(pDestroyFunction, vkDestroyCuFunctionNVX);
   LOAD(pLaunch, vkCmdCuLaunchKernelNVX);
}

static VkImage image;
static VkDeviceMemory image_mem;
static VkSampler sampler;

static VkImageView
make_view(void)
{
   VkImageViewCreateInfo vci = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = image,
      .viewType = VK_IMAGE_VIEW_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   VkImageView view;
   CHECK(vkCreateImageView(dev, &vci, NULL, &view));
   return view;
}

static void
make_image(void)
{
   VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = VK_FORMAT_R8G8B8A8_UNORM,
      .extent = {64, 64, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   CHECK(vkCreateImage(dev, &ici, NULL, &image));
   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(dev, image, &mr);
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size,
      .memoryTypeIndex = find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
   };
   CHECK(vkAllocateMemory(dev, &mai, NULL, &image_mem));
   CHECK(vkBindImageMemory(dev, image, image_mem, 0));

   VkSamplerCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
      .magFilter = VK_FILTER_LINEAR,
      .minFilter = VK_FILTER_LINEAR,
      .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
      .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
   };
   CHECK(vkCreateSampler(dev, &sci, NULL, &sampler));
}

static uint64_t
handle64(VkImageView view, VkDescriptorType type, VkSampler s)
{
   VkImageViewHandleInfoNVX info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_HANDLE_INFO_NVX,
      .imageView = view,
      .descriptorType = type,
      .sampler = s,
   };
   return pGetHandle64(dev, &info);
}

static uint32_t
handle32(VkImageView view, VkDescriptorType type, VkSampler s)
{
   VkImageViewHandleInfoNVX info = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_HANDLE_INFO_NVX,
      .imageView = view,
      .descriptorType = type,
      .sampler = s,
   };
   return pGetHandle(dev, &info);
}

static void
test_handles(void)
{
   make_image();
   VkImageView view = make_view();

   uint64_t h1 = handle64(view, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   EXPECT(h1 != 0);
   EXPECT(handle64(view, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler) == h1);

   uint64_t h2 = handle64(view, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   EXPECT(h2 != 0);
   EXPECT(h2 != h1);
   EXPECT((h2 - h1) % SLOT_SIZE == 0);

   uint32_t i1 = handle32(view, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   uint32_t i2 = handle32(view, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   EXPECT(i1 != 0 && i2 != 0 && i1 != i2);
   uint64_t base = h1 - (uint64_t)SLOT_SIZE * i1;
   EXPECT(h2 == base + (uint64_t)SLOT_SIZE * i2);

   uint64_t c = pGetCombined(dev, i2, i1);
   EXPECT(c != 0 && c != i1 && c != i2);

   VkImageViewAddressPropertiesNVX addr = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_ADDRESS_PROPERTIES_NVX};
   CHECK(pGetAddress(dev, view, &addr));
   EXPECT(addr.deviceAddress != 0);
   EXPECT(addr.size >= 64 * 64 * 4);

   vkDestroyImageView(dev, view, NULL);
   EXPECT(pGetCombined(dev, i2, i1) == 0);
   VkImageView view2 = make_view();
   uint64_t h3 = handle64(view2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   EXPECT(h3 == h1);
   uint32_t i3 = handle32(view2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   EXPECT(i3 == i2);
   EXPECT(pGetCombined(dev, i3, (uint32_t)(h3 - base) / SLOT_SIZE) == c);

   for (int k = 0; k < 10; k++) {
      VkImageView tmp = make_view();
      uint32_t ti = handle32(tmp, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
      uint32_t ts = handle32(tmp, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
      EXPECT(pGetCombined(dev, ti, ts) != 0);
      vkDestroyImageView(dev, tmp, NULL);
   }

   VkImageView *views = calloc(POOL_SLOTS, sizeof(*views));
   uint32_t n = 0;
   uint64_t last = 1;
   for (; n < POOL_SLOTS && last != 0; n++) {
      views[n] = make_view();
      last = handle64(views[n], VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   }
   EXPECT(last == 0);
   /* Slot 0 is reserved and view2 holds three slots; the next view gets no handle. */
   EXPECT(n == POOL_SLOTS - 1 - 3 + 1);
   for (uint32_t i = 0; i < n; i++)
      vkDestroyImageView(dev, views[i], NULL);
   free(views);
   vkDestroyImageView(dev, view2, NULL);
   printf("handles ok\n");
}

static const char kFillPtx[] = ".version 8.0\n"
                               ".target sm_80\n"
                               ".address_size 64\n"
                               ".visible .entry fill(.param .u64 fill_param_0, .param .u32 fill_param_1)\n"
                               "{\n"
                               ".reg .b32 %r<6>; .reg .b64 %rd<4>; .reg .pred %p<2>;\n"
                               "ld.param.u64 %rd1, [fill_param_0];\n"
                               "ld.param.u32 %r1, [fill_param_1];\n"
                               "mov.u32 %r2, %ctaid.x; mov.u32 %r3, %ntid.x; mov.u32 %r4, %tid.x;\n"
                               "mad.lo.s32 %r5, %r2, %r3, %r4;\n"
                               "setp.ge.u32 %p1, %r5, %r1;\n"
                               "@%p1 bra $L_end;\n"
                               "mul.wide.u32 %rd2, %r5, 4;\n"
                               "add.s64 %rd3, %rd1, %rd2;\n"
                               "st.global.u32 [%rd3], %r5;\n"
                               "$L_end:\n"
                               "ret;\n"
                               "}\n";

#define CU_LAUNCH_PARAM_END            ((const void *)0x00)
#define CU_LAUNCH_PARAM_BUFFER_POINTER ((const void *)0x01)
#define CU_LAUNCH_PARAM_BUFFER_SIZE    ((const void *)0x02)

#define N_ELEMS 1000

static VkBuffer buffer;
static VkDeviceMemory buffer_mem;
static uint32_t *buffer_map;
static VkDeviceAddress buffer_va;
static VkCommandPool cmd_pool;
static VkCommandBuffer cmd;
static VkCuModuleNVX cu_module;
static VkCuFunctionNVX cu_function;

static void
make_buffer(void)
{
   VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = N_ELEMS * 4,
      .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT,
   };
   CHECK(vkCreateBuffer(dev, &bci, NULL, &buffer));
   VkMemoryRequirements mr;
   vkGetBufferMemoryRequirements(dev, buffer, &mr);
   VkMemoryAllocateFlagsInfo flags = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
      .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
   };
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &flags,
      .allocationSize = mr.size,
      .memoryTypeIndex =
         find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
   };
   CHECK(vkAllocateMemory(dev, &mai, NULL, &buffer_mem));
   CHECK(vkBindBufferMemory(dev, buffer, buffer_mem, 0));
   CHECK(vkMapMemory(dev, buffer_mem, 0, VK_WHOLE_SIZE, 0, (void **)&buffer_map));
   VkBufferDeviceAddressInfo bai = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO,
      .buffer = buffer,
   };
   buffer_va = vkGetBufferDeviceAddress(dev, &bai);
   EXPECT(buffer_va != 0);

   VkCommandPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = qfam,
   };
   CHECK(vkCreateCommandPool(dev, &pci, NULL, &cmd_pool));
   VkCommandBufferAllocateInfo cai = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = cmd_pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
}

static void
run_launch(const VkCuLaunchInfoNVX *info)
{
   VkCommandBufferBeginInfo bi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, info);
   CHECK(vkEndCommandBuffer(cmd));
   VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &cmd,
   };
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));
}

static VkCuLaunchInfoNVX
fill_launch(const void *const *params, size_t count)
{
   VkCuLaunchInfoNVX info = {
      .sType = VK_STRUCTURE_TYPE_CU_LAUNCH_INFO_NVX,
      .function = cu_function,
      .gridDimX = 8,
      .gridDimY = 1,
      .gridDimZ = 1,
      .blockDimX = 128,
      .blockDimY = 1,
      .blockDimZ = 1,
      .sharedMemBytes = 0,
      .paramCount = count,
      .pParams = params,
   };
   return info;
}

static bool
buffer_is_filled(void)
{
   for (uint32_t i = 0; i < N_ELEMS; i++)
      if (buffer_map[i] != i)
         return false;
   return true;
}

static bool
buffer_is_all(uint32_t v)
{
   for (uint32_t i = 0; i < N_ELEMS; i++)
      if (buffer_map[i] != v)
         return false;
   return true;
}

static void
test_launch(void)
{
   make_buffer();

   VkCuModuleCreateInfoNVX mci = {
      .sType = VK_STRUCTURE_TYPE_CU_MODULE_CREATE_INFO_NVX,
      .dataSize = sizeof(kFillPtx),
      .pData = kFillPtx,
   };
   CHECK(pCreateModule(dev, &mci, NULL, &cu_module));
   VkCuFunctionCreateInfoNVX fci = {
      .sType = VK_STRUCTURE_TYPE_CU_FUNCTION_CREATE_INFO_NVX,
      .module = cu_module,
      .pName = "fill",
   };
   CHECK(pCreateFunction(dev, &fci, NULL, &cu_function));

   uint64_t va = buffer_va;
   uint32_t n = N_ELEMS;
   const void *params[2] = {&va, &n};

   memset(buffer_map, 0xff, N_ELEMS * 4);
   VkCuLaunchInfoNVX info = fill_launch(params, 2);
   run_launch(&info);
   EXPECT(buffer_is_filled());

   memset(buffer_map, 0xff, N_ELEMS * 4);
   info = fill_launch(params, 1);
   run_launch(&info);
   EXPECT(buffer_is_all(0xffffffffu));

   info = fill_launch(params, 2);
   info.blockDimX = 0;
   run_launch(&info);
   EXPECT(buffer_is_all(0xffffffffu));

   info = fill_launch(params, 2);
   info.blockDimX = 1024;
   info.blockDimY = 2;
   run_launch(&info);
   EXPECT(buffer_is_all(0xffffffffu));

   info = fill_launch(params, 2);
   info.sharedMemBytes = 1u << 20;
   run_launch(&info);
   EXPECT(buffer_is_all(0xffffffffu));

   struct {
      uint64_t va;
      uint32_t n;
   } block = {va, n};
   size_t block_size = sizeof(block);
   const void *extras[] = {CU_LAUNCH_PARAM_BUFFER_POINTER, &block, CU_LAUNCH_PARAM_BUFFER_SIZE, &block_size,
                           CU_LAUNCH_PARAM_END};
   info = fill_launch(NULL, 0);
   info.extraCount = 5;
   info.pExtras = extras;
   run_launch(&info);
   EXPECT(buffer_is_filled());

   pDestroyFunction(dev, cu_function, NULL);
   pDestroyModule(dev, cu_module, NULL);
   printf("launch ok\n");
}

int
main(void)
{
   setup();
   test_handles();
   test_launch();
   printf("ok\n");
   return 0;
}
