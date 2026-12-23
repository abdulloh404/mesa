/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Minimal Vulkan compute harness for the AIR fixture runners (fixrun.c,
 * texrun.c). It dlopens a Vulkan loader, points it at one ICD through
 * VK_ICD_FILENAMES, creates a device with VK_EXT_robustness2 enabled (as
 * games running through DXVK/vkd3d do, so bounds-check lowering matches real
 * pipelines), and runs one compute dispatch. Header-only, one user per binary.
 */

#ifndef VK_COMPUTE_H
#define VK_COMPUTE_H

#include <dlfcn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static int g_failures = 0;
static void *g_vk_lib = NULL;
/* Pipeline cache for create_compute_pipeline; VK_NULL_HANDLE means none */
static VkPipelineCache g_pipeline_cache = VK_NULL_HANDLE;
/* Bit i makes set 0 binding i a uniform buffer; 0 = all storage buffers */
static uint32_t g_ubo_mask = 0;
#define VKC_DESC_TYPE(i)                                                       \
   (((g_ubo_mask >> (i)) & 1) ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER              \
                              : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER)

#define VKC_FUNCS(X)                                                           \
   X(vkCreateInstance)                                                         \
   X(vkDestroyInstance)                                                        \
   X(vkEnumeratePhysicalDevices)                                               \
   X(vkGetPhysicalDeviceProperties)                                            \
   X(vkGetPhysicalDeviceQueueFamilyProperties)                                 \
   X(vkGetPhysicalDeviceMemoryProperties)                                      \
   X(vkCreateDevice)                                                           \
   X(vkDestroyDevice)                                                          \
   X(vkGetDeviceQueue)                                                         \
   X(vkCreateBuffer)                                                           \
   X(vkDestroyBuffer)                                                          \
   X(vkGetBufferMemoryRequirements)                                            \
   X(vkAllocateMemory)                                                         \
   X(vkFreeMemory)                                                             \
   X(vkBindBufferMemory)                                                       \
   X(vkMapMemory)                                                              \
   X(vkUnmapMemory)                                                            \
   X(vkCreateShaderModule)                                                     \
   X(vkDestroyShaderModule)                                                    \
   X(vkCreateDescriptorSetLayout)                                              \
   X(vkDestroyDescriptorSetLayout)                                             \
   X(vkCreateDescriptorPool)                                                   \
   X(vkDestroyDescriptorPool)                                                  \
   X(vkAllocateDescriptorSets)                                                 \
   X(vkUpdateDescriptorSets)                                                   \
   X(vkCreatePipelineLayout)                                                   \
   X(vkDestroyPipelineLayout)                                                  \
   X(vkCreateComputePipelines)                                                 \
   X(vkDestroyPipeline)                                                        \
   X(vkCreatePipelineCache)                                                    \
   X(vkGetPipelineCacheData)                                                   \
   X(vkDestroyPipelineCache)                                                   \
   X(vkCreateCommandPool)                                                      \
   X(vkDestroyCommandPool)                                                     \
   X(vkAllocateCommandBuffers)                                                 \
   X(vkFreeCommandBuffers)                                                     \
   X(vkBeginCommandBuffer)                                                     \
   X(vkEndCommandBuffer)                                                       \
   X(vkCmdBindPipeline)                                                        \
   X(vkCmdBindDescriptorSets)                                                  \
   X(vkCmdDispatch)                                                            \
   X(vkQueueSubmit)                                                            \
   X(vkQueueWaitIdle)

#define VKC_DECLARE(sym) static PFN_##sym p##sym;
VKC_FUNCS(VKC_DECLARE)
#undef VKC_DECLARE

static inline void *
read_file(const char *path, size_t *size)
{
   FILE *f = fopen(path, "rb");
   if (!f)
      return NULL;
   fseek(f, 0, SEEK_END);
   long n = ftell(f);
   fseek(f, 0, SEEK_SET);
   void *p = n > 0 ? malloc(n) : NULL;
   if (p && fread(p, 1, n, f) != (size_t)n) {
      free(p);
      p = NULL;
   }
   fclose(f);
   *size = p ? (size_t)n : 0;
   return p;
}

static inline bool
load_vulkan_symbols(const char *lib_path)
{
   g_vk_lib = dlopen(lib_path, RTLD_NOW);
   if (!g_vk_lib) {
      fprintf(stderr, "ERROR: dlopen failed on '%s': %s\n", lib_path,
              dlerror());
      g_failures++;
      return false;
   }
#define VKC_LOAD(sym)                                                          \
   p##sym = (PFN_##sym)dlsym(g_vk_lib, #sym);                                  \
   if (!p##sym) {                                                              \
      fprintf(stderr, "ERROR: missing symbol %s\n", #sym);                     \
      g_failures++;                                                            \
      return false;                                                            \
   }
   VKC_FUNCS(VKC_LOAD)
#undef VKC_LOAD
   return true;
}

struct vk_context {
   VkInstance instance;
   VkPhysicalDevice phys_dev;
   VkDevice device;
   VkQueue queue;
   uint32_t queue_family;
   VkPhysicalDeviceMemoryProperties mem_props;
   VkCommandPool cmd_pool;
};

static inline uint32_t
find_memory_type(struct vk_context *ctx, uint32_t type_filter,
                 VkMemoryPropertyFlags properties)
{
   for (uint32_t i = 0; i < ctx->mem_props.memoryTypeCount; i++) {
      if ((type_filter & (1u << i)) &&
          (ctx->mem_props.memoryTypes[i].propertyFlags & properties) ==
             properties)
         return i;
   }
   return 0;
}

static inline bool
init_vulkan_context(struct vk_context *ctx, const char *icd_json)
{
   if (icd_json)
      setenv("VK_ICD_FILENAMES", icd_json, 1);

   VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "kk-air-fixture",
      .apiVersion = VK_API_VERSION_1_3,
   };
   VkInstanceCreateInfo inst = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
   };
   VkResult res = pvkCreateInstance(&inst, NULL, &ctx->instance);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateInstance failed: %d\n", res);
      g_failures++;
      return false;
   }

   /* The first device: VK_ICD_FILENAMES leaves only the one driver */
   uint32_t dev_count = 1;
   res = pvkEnumeratePhysicalDevices(ctx->instance, &dev_count, &ctx->phys_dev);
   if ((res != VK_SUCCESS && res != VK_INCOMPLETE) || dev_count == 0) {
      fprintf(stderr, "ERROR: no Vulkan physical device\n");
      g_failures++;
      return false;
   }
   pvkGetPhysicalDeviceMemoryProperties(ctx->phys_dev, &ctx->mem_props);

   VkPhysicalDeviceProperties props;
   pvkGetPhysicalDeviceProperties(ctx->phys_dev, &props);
   if (strstr(props.deviceName, "Apple") == NULL) {
      fprintf(stderr, "ERROR: device is not an Apple GPU: %s\n",
              props.deviceName);
      g_failures++;
      return false;
   }

   uint32_t qf_count = 0;
   pvkGetPhysicalDeviceQueueFamilyProperties(ctx->phys_dev, &qf_count, NULL);
   VkQueueFamilyProperties *qf = calloc(qf_count, sizeof(*qf));
   pvkGetPhysicalDeviceQueueFamilyProperties(ctx->phys_dev, &qf_count, qf);
   ctx->queue_family = 0;
   for (uint32_t i = 0; i < qf_count; i++) {
      if (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
         ctx->queue_family = i;
         break;
      }
   }
   free(qf);

   float priority = 1.0f;
   VkDeviceQueueCreateInfo queue = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = ctx->queue_family,
      .queueCount = 1,
      .pQueuePriorities = &priority,
   };
   VkPhysicalDeviceRobustness2FeaturesEXT rob2 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT,
      .robustBufferAccess2 = VK_TRUE,
      .robustImageAccess2 = VK_TRUE,
      .nullDescriptor = VK_TRUE,
   };
   static const char *rob2_ext[] = {"VK_EXT_robustness2"};
   VkDeviceCreateInfo dev = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = &rob2,
      .queueCreateInfoCount = 1,
      .pQueueCreateInfos = &queue,
      .enabledExtensionCount = 1,
      .ppEnabledExtensionNames = rob2_ext,
   };
   res = pvkCreateDevice(ctx->phys_dev, &dev, NULL, &ctx->device);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateDevice failed: %d\n", res);
      g_failures++;
      return false;
   }
   pvkGetDeviceQueue(ctx->device, ctx->queue_family, 0, &ctx->queue);

   VkCommandPoolCreateInfo pool = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = ctx->queue_family,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
   };
   res = pvkCreateCommandPool(ctx->device, &pool, NULL, &ctx->cmd_pool);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateCommandPool failed: %d\n", res);
      g_failures++;
      return false;
   }
   return true;
}

static inline void
cleanup_vulkan_context(struct vk_context *ctx)
{
   if (ctx->cmd_pool)
      pvkDestroyCommandPool(ctx->device, ctx->cmd_pool, NULL);
   if (ctx->device)
      pvkDestroyDevice(ctx->device, NULL);
   if (ctx->instance)
      pvkDestroyInstance(ctx->instance, NULL);
}

struct vk_buffer {
   VkBuffer buffer;
   VkDeviceMemory memory;
   void *mapped;
   size_t size;
};

/* Host-visible, coherent and mapped */
static inline bool
create_buffer_usage(struct vk_context *ctx, size_t size,
                    VkBufferUsageFlags usage, struct vk_buffer *buf)
{
   buf->size = size;
   VkBufferCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = size,
      .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult res = pvkCreateBuffer(ctx->device, &info, NULL, &buf->buffer);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateBuffer failed: %d\n", res);
      g_failures++;
      return false;
   }

   VkMemoryRequirements req;
   pvkGetBufferMemoryRequirements(ctx->device, buf->buffer, &req);
   VkMemoryAllocateInfo alloc = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size,
      .memoryTypeIndex =
         find_memory_type(ctx, req.memoryTypeBits,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
   };
   res = pvkAllocateMemory(ctx->device, &alloc, NULL, &buf->memory);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkAllocateMemory failed: %d\n", res);
      g_failures++;
      return false;
   }
   pvkBindBufferMemory(ctx->device, buf->buffer, buf->memory, 0);
   pvkMapMemory(ctx->device, buf->memory, 0, size, 0, &buf->mapped);
   return true;
}

static inline bool
create_buffer(struct vk_context *ctx, size_t size, struct vk_buffer *buf)
{
   return create_buffer_usage(ctx, size,
                              VK_BUFFER_USAGE_STORAGE_BUFFER_BIT |
                                 VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              buf);
}

static inline void
destroy_buffer(struct vk_context *ctx, struct vk_buffer *buf)
{
   if (buf->mapped)
      pvkUnmapMemory(ctx->device, buf->memory);
   if (buf->buffer)
      pvkDestroyBuffer(ctx->device, buf->buffer, NULL);
   if (buf->memory)
      pvkFreeMemory(ctx->device, buf->memory, NULL);
}

struct pipeline_fixture {
   VkShaderModule shader_module;
   VkDescriptorSetLayout desc_layout;
   VkDescriptorPool desc_pool;
   VkDescriptorSet desc_set;
   VkPipelineLayout pipe_layout;
   VkPipeline pipeline;
};

/* Set 0 = binding_count buffers (VKC_DESC_TYPE), plus extra_set (set 1) when
 * it is not VK_NULL_HANDLE. Entry point "main". */
static inline bool
create_compute_pipeline_sets(struct vk_context *ctx, const uint32_t *spv,
                             size_t spv_size, uint32_t binding_count,
                             VkDescriptorSetLayout extra_set,
                             struct pipeline_fixture *fix)
{
   VkShaderModuleCreateInfo sm = {
      .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
      .codeSize = spv_size,
      .pCode = spv,
   };
   VkResult res =
      pvkCreateShaderModule(ctx->device, &sm, NULL, &fix->shader_module);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateShaderModule failed: %d\n", res);
      g_failures++;
      return false;
   }

   VkDescriptorSetLayoutBinding *bindings =
      calloc(binding_count, sizeof(*bindings));
   for (uint32_t i = 0; i < binding_count; i++) {
      bindings[i].binding = i;
      bindings[i].descriptorType = VKC_DESC_TYPE(i);
      bindings[i].descriptorCount = 1;
      bindings[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   VkDescriptorSetLayoutCreateInfo dsl = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = binding_count,
      .pBindings = bindings,
   };
   res = pvkCreateDescriptorSetLayout(ctx->device, &dsl, NULL,
                                      &fix->desc_layout);
   free(bindings);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateDescriptorSetLayout failed: %d\n", res);
      g_failures++;
      return false;
   }

   VkDescriptorSetLayout layouts[2] = {fix->desc_layout, extra_set};
   VkPipelineLayoutCreateInfo pl = {
      .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
      .setLayoutCount = extra_set != VK_NULL_HANDLE ? 2 : 1,
      .pSetLayouts = layouts,
   };
   res = pvkCreatePipelineLayout(ctx->device, &pl, NULL, &fix->pipe_layout);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreatePipelineLayout failed: %d\n", res);
      g_failures++;
      return false;
   }

   VkComputePipelineCreateInfo cp = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage =
         {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = fix->shader_module,
            .pName = "main",
         },
      .layout = fix->pipe_layout,
   };
   res = pvkCreateComputePipelines(ctx->device, g_pipeline_cache, 1, &cp,
                                   NULL, &fix->pipeline);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateComputePipelines failed: %d\n", res);
      g_failures++;
      return false;
   }

   VkDescriptorPoolSize sizes[2] = {
      {.type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
       .descriptorCount = binding_count},
      {.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
       .descriptorCount = binding_count},
   };
   VkDescriptorPoolCreateInfo dp = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
      .maxSets = 1,
      .poolSizeCount = 2,
      .pPoolSizes = sizes,
   };
   res = pvkCreateDescriptorPool(ctx->device, &dp, NULL, &fix->desc_pool);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkCreateDescriptorPool failed: %d\n", res);
      g_failures++;
      return false;
   }
   VkDescriptorSetAllocateInfo ds = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
      .descriptorPool = fix->desc_pool,
      .descriptorSetCount = 1,
      .pSetLayouts = &fix->desc_layout,
   };
   res = pvkAllocateDescriptorSets(ctx->device, &ds, &fix->desc_set);
   if (res != VK_SUCCESS) {
      fprintf(stderr, "ERROR: vkAllocateDescriptorSets failed: %d\n", res);
      g_failures++;
      return false;
   }
   return true;
}

static inline bool
create_compute_pipeline(struct vk_context *ctx, const uint32_t *spv,
                        size_t spv_size, uint32_t binding_count,
                        struct pipeline_fixture *fix)
{
   return create_compute_pipeline_sets(ctx, spv, spv_size, binding_count,
                                       VK_NULL_HANDLE, fix);
}

static inline void
destroy_pipeline_fixture(struct vk_context *ctx, struct pipeline_fixture *fix)
{
   if (fix->pipeline)
      pvkDestroyPipeline(ctx->device, fix->pipeline, NULL);
   if (fix->pipe_layout)
      pvkDestroyPipelineLayout(ctx->device, fix->pipe_layout, NULL);
   if (fix->desc_pool)
      pvkDestroyDescriptorPool(ctx->device, fix->desc_pool, NULL);
   if (fix->desc_layout)
      pvkDestroyDescriptorSetLayout(ctx->device, fix->desc_layout, NULL);
   if (fix->shader_module)
      pvkDestroyShaderModule(ctx->device, fix->shader_module, NULL);
   memset(fix, 0, sizeof(*fix));
}

static inline void
bind_buffers(struct vk_context *ctx, struct pipeline_fixture *fix,
             struct vk_buffer **buffers, uint32_t count)
{
   VkWriteDescriptorSet *writes = calloc(count, sizeof(*writes));
   VkDescriptorBufferInfo *infos = calloc(count, sizeof(*infos));
   for (uint32_t i = 0; i < count; i++) {
      infos[i].buffer = buffers[i]->buffer;
      infos[i].range = buffers[i]->size;
      writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[i].dstSet = fix->desc_set;
      writes[i].dstBinding = i;
      writes[i].descriptorCount = 1;
      writes[i].descriptorType = VKC_DESC_TYPE(i);
      writes[i].pBufferInfo = &infos[i];
   }
   pvkUpdateDescriptorSets(ctx->device, count, writes, 0, NULL);
   free(writes);
   free(infos);
}

/* One vkCmdDispatch(groups_x, 1, 1), submitted and waited for */
static inline bool
dispatch_compute(struct vk_context *ctx, struct pipeline_fixture *fix,
                 uint32_t groups_x)
{
   VkCommandBuffer cmd;
   VkCommandBufferAllocateInfo alloc = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = ctx->cmd_pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };
   if (pvkAllocateCommandBuffers(ctx->device, &alloc, &cmd) != VK_SUCCESS) {
      g_failures++;
      return false;
   }
   VkCommandBufferBeginInfo begin = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
   };
   pvkBeginCommandBuffer(cmd, &begin);
   pvkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, fix->pipeline);
   pvkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                            fix->pipe_layout, 0, 1, &fix->desc_set, 0, NULL);
   pvkCmdDispatch(cmd, groups_x, 1, 1);
   pvkEndCommandBuffer(cmd);

   VkSubmitInfo submit = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &cmd,
   };
   VkResult res = pvkQueueSubmit(ctx->queue, 1, &submit, VK_NULL_HANDLE);
   if (res == VK_SUCCESS)
      pvkQueueWaitIdle(ctx->queue);
   else
      fprintf(stderr, "ERROR: vkQueueSubmit failed: %d\n", res);
   pvkFreeCommandBuffers(ctx->device, ctx->cmd_pool, 1, &cmd);
   if (res != VK_SUCCESS)
      g_failures++;
   return res == VK_SUCCESS;
}

#endif /* VK_COMPUTE_H */
