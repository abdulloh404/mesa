/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Texture variant of fixrun: runs one compute SPIR-V module once with a fixed
 * set of textures and writes the output buffer followed by the contents of
 * every storage image.
 *
 *   texrun loader icd spv groups_x out_bytes out_file [in_file ...]
 *
 * Set 0: binding 0 = output (0xA5 filled), 1.. = one storage buffer per input.
 * Set 1 (fixed, every texel from a fixed LCG; see TEX[] below):
 *   0 sampler2D        RGBA8_UNORM 8x8, 4 mips          (linear, mip linear, repeat)
 *   1 sampler3D        RGBA8_UNORM 4x4x4               (linear, repeat)
 *   2 sampler2DArray   RGBA8_UNORM 8x8, 4 layers, 2 mips (linear, mip linear, repeat)
 *   3 samplerCube      RGBA8_UNORM 8x8                 (linear, clamp)
 *   4 usampler2D       RGBA32_UINT 8x8                 (nearest, clamp)
 *   5 sampler2DArrayShadow D32_SFLOAT 8x8, 4 layers    (linear, compare LESS_OR_EQUAL, clamp)
 *   6 image2D          RGBA32_SFLOAT 16x16             storage
 *   7 uimage2D         RGBA32_UINT 16x16               storage
 *   8 iimage2D         RGBA32_SINT 16x16               storage
 *   9 image3D          RGBA32_SFLOAT 8x8x8             storage
 *  10 uimage2DArray    RGBA32_UINT 16x16, 4 layers     storage
 *  11 uimage2D         R32_UINT 16x16                  storage (atomics)
 *  12 iimage2DArray    R32_SINT 16x16, 4 layers        storage (atomics)
 *  13 uimage3D         R32_UINT 8x8x8                  storage (atomics)
 * Output file = output buffer, then bindings 6..13 read back (tightly packed,
 * layer/slice major). The caller's environment decides MESA_KK_AIR and friends.
 */

#include "vk_compute.h"

#define MAX_IN 4
#define NTEX 14

static PFN_vkCreateImage pvkCreateImage;
static PFN_vkDestroyImage pvkDestroyImage;
static PFN_vkGetImageMemoryRequirements pvkGetImageMemoryRequirements;
static PFN_vkBindImageMemory pvkBindImageMemory;
static PFN_vkCreateImageView pvkCreateImageView;
static PFN_vkDestroyImageView pvkDestroyImageView;
static PFN_vkCreateSampler pvkCreateSampler;
static PFN_vkDestroySampler pvkDestroySampler;
static PFN_vkCmdPipelineBarrier pvkCmdPipelineBarrier;
static PFN_vkCmdCopyBufferToImage pvkCmdCopyBufferToImage;
static PFN_vkCmdCopyImageToBuffer pvkCmdCopyImageToBuffer;

struct tex_desc {
   VkImageType type;
   VkImageViewType view;
   VkFormat format;
   uint32_t w, h, d, layers, mips, bpp; /* bytes per texel */
   bool storage, depth, cube;
   int sampler; /* 0 linear repeat, 1 linear clamp, 2 nearest clamp, 3 compare; -1 none */
};

static const struct tex_desc TEX[NTEX] = {
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 1, 4, 4, false, false, false, 0 },
   { VK_IMAGE_TYPE_3D, VK_IMAGE_VIEW_TYPE_3D, VK_FORMAT_R8G8B8A8_UNORM, 4, 4, 4, 1, 1, 4, false, false, false, 0 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 4, 2, 4, false, false, false, 0 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_CUBE, VK_FORMAT_R8G8B8A8_UNORM, 8, 8, 1, 6, 1, 4, false, false, true, 1 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_UINT, 8, 8, 1, 1, 1, 16, false, false, false, 2 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_FORMAT_D32_SFLOAT, 8, 8, 1, 4, 1, 4, false, true, false, 3 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_SFLOAT, 16, 16, 1, 1, 1, 16, true, false, false, -1 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_UINT, 16, 16, 1, 1, 1, 16, true, false, false, -1 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32G32B32A32_SINT, 16, 16, 1, 1, 1, 16, true, false, false, -1 },
   { VK_IMAGE_TYPE_3D, VK_IMAGE_VIEW_TYPE_3D, VK_FORMAT_R32G32B32A32_SFLOAT, 8, 8, 8, 1, 1, 16, true, false, false, -1 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_FORMAT_R32G32B32A32_UINT, 16, 16, 1, 4, 1, 16, true, false, false, -1 },
   /* atomics */
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D, VK_FORMAT_R32_UINT, 16, 16, 1, 1, 1, 4, true, false, false, -1 },
   { VK_IMAGE_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_FORMAT_R32_SINT, 16, 16, 1, 4, 1, 4, true, false, false, -1 },
   { VK_IMAGE_TYPE_3D, VK_IMAGE_VIEW_TYPE_3D, VK_FORMAT_R32_UINT, 8, 8, 8, 1, 1, 4, true, false, false, -1 },
};

struct tex {
   VkImage image;
   VkDeviceMemory mem;
   VkImageView view;
   size_t bytes; /* all mips and layers */
   size_t off;   /* in the staging buffer */
};

static uint32_t g_lcg = 12345;
static uint32_t lcg(void)
{
   g_lcg = g_lcg * 1664525u + 1013904223u;
   return g_lcg >> 8;
}

static size_t mip_bytes(const struct tex_desc *t, uint32_t m)
{
   uint32_t w = t->w >> m, h = t->h >> m, d = t->d >> m;
   return (size_t)(w ? w : 1) * (h ? h : 1) * (d ? d : 1) * t->layers * t->bpp;
}

static void fill(const struct tex_desc *t, uint8_t *p, size_t n)
{
   if (t->depth) {
      for (size_t i = 0; i < n / 4; i++)
         ((float *)p)[i] = (float)(lcg() % 257) / 256.0f;
   } else if (t->format == VK_FORMAT_R32G32B32A32_SFLOAT) {
      for (size_t i = 0; i < n / 4; i++)
         ((float *)p)[i] = ((float)(lcg() % 2049) - 1024.0f) / 64.0f;
   } else if (t->bpp == 16) {
      for (size_t i = 0; i < n / 4; i++)
         ((uint32_t *)p)[i] = lcg() ^ (lcg() << 24);
   } else {
      for (size_t i = 0; i < n; i++)
         p[i] = (uint8_t)lcg();
   }
}

static bool mk_buf(struct vk_context *ctx, size_t size, VkBufferUsageFlags usage, struct vk_buffer *buf)
{
   buf->size = size;
   VkBufferCreateInfo bi = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = size,
      .usage = usage,
   };
   if (pvkCreateBuffer(ctx->device, &bi, NULL, &buf->buffer) != VK_SUCCESS)
      return false;
   VkMemoryRequirements mr;
   pvkGetBufferMemoryRequirements(ctx->device, buf->buffer, &mr);
   VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size,
      .memoryTypeIndex = find_memory_type(ctx, mr.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                             VK_MEMORY_PROPERTY_HOST_COHERENT_BIT),
   };
   if (pvkAllocateMemory(ctx->device, &ai, NULL, &buf->memory) != VK_SUCCESS)
      return false;
   if (pvkBindBufferMemory(ctx->device, buf->buffer, buf->memory, 0) != VK_SUCCESS)
      return false;
   return pvkMapMemory(ctx->device, buf->memory, 0, size, 0, &buf->mapped) == VK_SUCCESS;
}

static bool mk_tex(struct vk_context *ctx, const struct tex_desc *t, struct tex *x)
{
   VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                             (t->storage ? VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                                         : VK_IMAGE_USAGE_SAMPLED_BIT);
   VkImageCreateInfo ii = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .flags = t->cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0,
      .imageType = t->type,
      .format = t->format,
      .extent = { t->w, t->h, t->d },
      .mipLevels = t->mips,
      .arrayLayers = t->layers,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   if (pvkCreateImage(ctx->device, &ii, NULL, &x->image) != VK_SUCCESS)
      return false;
   VkMemoryRequirements mr;
   pvkGetImageMemoryRequirements(ctx->device, x->image, &mr);
   VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size,
      .memoryTypeIndex = find_memory_type(ctx, mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
   };
   if (pvkAllocateMemory(ctx->device, &ai, NULL, &x->mem) != VK_SUCCESS ||
       pvkBindImageMemory(ctx->device, x->image, x->mem, 0) != VK_SUCCESS)
      return false;
   VkImageViewCreateInfo vi = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
      .image = x->image,
      .viewType = t->view,
      .format = t->format,
      .subresourceRange = {
         .aspectMask = t->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
         .levelCount = t->mips,
         .layerCount = t->layers,
      },
   };
   if (pvkCreateImageView(ctx->device, &vi, NULL, &x->view) != VK_SUCCESS)
      return false;
   x->bytes = 0;
   for (uint32_t m = 0; m < t->mips; m++)
      x->bytes += mip_bytes(t, m);
   return true;
}

static void barrier(VkCommandBuffer cmd, VkImage img, const struct tex_desc *t,
                    VkImageLayout from, VkImageLayout to, VkAccessFlags sa, VkAccessFlags da,
                    VkPipelineStageFlags ss, VkPipelineStageFlags ds)
{
   VkImageMemoryBarrier b = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = sa,
      .dstAccessMask = da,
      .oldLayout = from,
      .newLayout = to,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = img,
      .subresourceRange = {
         .aspectMask = t->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
         .levelCount = t->mips,
         .layerCount = t->layers,
      },
   };
   pvkCmdPipelineBarrier(cmd, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}

/* one region per mip, all layers; buffer rows tightly packed */
static void copy_regions(const struct tex_desc *t, size_t off, VkBufferImageCopy *r)
{
   for (uint32_t m = 0; m < t->mips; m++) {
      uint32_t w = t->w >> m, h = t->h >> m, d = t->d >> m;
      r[m] = (VkBufferImageCopy) {
         .bufferOffset = off,
         .imageSubresource = {
            .aspectMask = t->depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT,
            .mipLevel = m,
            .layerCount = t->layers,
         },
         .imageExtent = { w ? w : 1, h ? h : 1, d ? d : 1 },
      };
      off += mip_bytes(t, m);
   }
}

int main(int argc, char **argv)
{
   if (argc < 7 || argc - 7 > MAX_IN) {
      fprintf(stderr, "usage: texrun loader icd spv groups_x out_bytes out_file [in ...]\n");
      return 2;
   }
   setvbuf(stderr, NULL, _IONBF, 0);
   const uint32_t groups = (uint32_t)strtoul(argv[4], NULL, 0);
   const size_t out_bytes = strtoull(argv[5], NULL, 0);
   const unsigned nin = argc - 7;
   if (!groups || !out_bytes || out_bytes % 4)
      return 2;
   size_t spv_size;
   uint32_t *spv = read_file(argv[3], &spv_size);
   if (!spv || spv_size % 4) {
      fprintf(stderr, "TEXRUN: bad spv %s\n", argv[3]);
      return 1;
   }
   if (!load_vulkan_symbols(argv[1]))
      return 1;
#define LD(sym)                                                  \
   do {                                                          \
      p##sym = (PFN_##sym)dlsym(g_vk_lib, #sym);                 \
      if (!p##sym) {                                             \
         fprintf(stderr, "TEXRUN: missing %s\n", #sym);          \
         return 1;                                               \
      }                                                          \
   } while (0)
   LD(vkCreateImage);
   LD(vkDestroyImage);
   LD(vkGetImageMemoryRequirements);
   LD(vkBindImageMemory);
   LD(vkCreateImageView);
   LD(vkDestroyImageView);
   LD(vkCreateSampler);
   LD(vkDestroySampler);
   LD(vkCmdPipelineBarrier);
   LD(vkCmdCopyBufferToImage);
   LD(vkCmdCopyImageToBuffer);
#undef LD
   struct vk_context ctx = {0};
   if (!init_vulkan_context(&ctx, argv[2]))
      return 1;
   VkDevice dev = ctx.device;

   /* set 0 buffers */
   struct vk_buffer bufs[1 + MAX_IN] = {0};
   if (!mk_buf(&ctx, out_bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &bufs[0]))
      return 1;
   memset(bufs[0].mapped, 0xA5, out_bytes);
   for (unsigned i = 0; i < nin; i++) {
      size_t n;
      void *data = read_file(argv[7 + i], &n);
      if (!data || !mk_buf(&ctx, n, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &bufs[1 + i])) {
         fprintf(stderr, "TEXRUN: bad input %s\n", argv[7 + i]);
         return 1;
      }
      memcpy(bufs[1 + i].mapped, data, n);
      free(data);
   }

   /* textures, staging (upload) and readback buffers */
   struct tex tx[NTEX] = {0};
   size_t up = 0, down = 0;
   for (unsigned i = 0; i < NTEX; i++) {
      if (!mk_tex(&ctx, &TEX[i], &tx[i])) {
         fprintf(stderr, "TEXRUN: texture %u failed\n", i);
         return 1;
      }
      tx[i].off = up;
      up += tx[i].bytes;
      if (TEX[i].storage)
         down += tx[i].bytes;
   }
   struct vk_buffer stage = {0}, back = {0};
   if (!mk_buf(&ctx, up, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &stage) ||
       !mk_buf(&ctx, down, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &back))
      return 1;
   for (unsigned i = 0; i < NTEX; i++)
      fill(&TEX[i], (uint8_t *)stage.mapped + tx[i].off, tx[i].bytes);

   VkSampler smp[4];
   for (unsigned s = 0; s < 4; s++) {
      VkSamplerAddressMode am = s == 0 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
      VkSamplerCreateInfo si = {
         .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
         .magFilter = s == 2 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR,
         .minFilter = s == 2 ? VK_FILTER_NEAREST : VK_FILTER_LINEAR,
         .mipmapMode = s == 2 ? VK_SAMPLER_MIPMAP_MODE_NEAREST : VK_SAMPLER_MIPMAP_MODE_LINEAR,
         .addressModeU = am,
         .addressModeV = am,
         .addressModeW = am,
         .compareEnable = s == 3,
         .compareOp = VK_COMPARE_OP_LESS_OR_EQUAL,
         .maxLod = 16.0f,
      };
      if (pvkCreateSampler(dev, &si, NULL, &smp[s]) != VK_SUCCESS)
         return 1;
   }

   /* layouts and sets */
   VkDescriptorSetLayoutBinding b0[1 + MAX_IN], b1[NTEX];
   for (unsigned i = 0; i < 1 + nin; i++)
      b0[i] = (VkDescriptorSetLayoutBinding) { i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   for (unsigned i = 0; i < NTEX; i++)
      b1[i] = (VkDescriptorSetLayoutBinding) {
         i, TEX[i].storage ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
         1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
   VkDescriptorSetLayout dsl[2];
   VkDescriptorSetLayoutCreateInfo li0 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 1 + nin, b0 };
   VkDescriptorSetLayoutCreateInfo li1 = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, NTEX, b1 };
   if (pvkCreateDescriptorSetLayout(dev, &li0, NULL, &dsl[0]) != VK_SUCCESS ||
       pvkCreateDescriptorSetLayout(dev, &li1, NULL, &dsl[1]) != VK_SUCCESS)
      return 1;
   VkDescriptorPoolSize ps[3] = {
      { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 + MAX_IN },
      { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NTEX },
      { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, NTEX },
   };
   VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 2, 3, ps };
   VkDescriptorPool pool;
   VkDescriptorSet sets[2];
   if (pvkCreateDescriptorPool(dev, &pi, NULL, &pool) != VK_SUCCESS)
      return 1;
   VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, pool, 2, dsl };
   if (pvkAllocateDescriptorSets(dev, &dai, sets) != VK_SUCCESS)
      return 1;
   VkWriteDescriptorSet w[1 + MAX_IN + NTEX];
   VkDescriptorBufferInfo bi[1 + MAX_IN];
   VkDescriptorImageInfo ii[NTEX];
   unsigned nw = 0;
   for (unsigned i = 0; i < 1 + nin; i++) {
      bi[i] = (VkDescriptorBufferInfo) { bufs[i].buffer, 0, VK_WHOLE_SIZE };
      w[nw++] = (VkWriteDescriptorSet) {
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[0], .dstBinding = i,
         .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[i] };
   }
   for (unsigned i = 0; i < NTEX; i++) {
      ii[i] = (VkDescriptorImageInfo) { TEX[i].sampler >= 0 ? smp[TEX[i].sampler] : VK_NULL_HANDLE,
                                        tx[i].view, VK_IMAGE_LAYOUT_GENERAL };
      w[nw++] = (VkWriteDescriptorSet) {
         .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[1], .dstBinding = i,
         .descriptorCount = 1, .descriptorType = b1[i].descriptorType, .pImageInfo = &ii[i] };
   }
   pvkUpdateDescriptorSets(dev, nw, w, 0, NULL);

   VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 2, dsl, 0, NULL };
   VkPipelineLayout pl;
   if (pvkCreatePipelineLayout(dev, &pli, NULL, &pl) != VK_SUCCESS)
      return 1;
   VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, spv_size, spv };
   VkShaderModule sm;
   if (pvkCreateShaderModule(dev, &smi, NULL, &sm) != VK_SUCCESS)
      return 1;
   VkComputePipelineCreateInfo cpi = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                 .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = sm, .pName = "main" },
      .layout = pl,
   };
   VkPipeline pipe;
   VkResult r = pvkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe);
   if (r != VK_SUCCESS) {
      fprintf(stderr, "TEXRUN: vkCreateComputePipelines %d\n", r);
      return 1;
   }

   /* upload, dispatch, read back: one command buffer */
   VkCommandBuffer cmd;
   VkCommandBufferAllocateInfo cai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, ctx.cmd_pool,
                                       VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
   if (pvkAllocateCommandBuffers(dev, &cai, &cmd) != VK_SUCCESS)
      return 1;
   VkCommandBufferBeginInfo cbi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
   pvkBeginCommandBuffer(cmd, &cbi);
   VkBufferImageCopy reg[8];
   for (unsigned i = 0; i < NTEX; i++) {
      barrier(cmd, tx[i].image, &TEX[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
              0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      copy_regions(&TEX[i], tx[i].off, reg);
      pvkCmdCopyBufferToImage(cmd, stage.buffer, tx[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, TEX[i].mips, reg);
      barrier(cmd, tx[i].image, &TEX[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
              VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
              VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
   }
   pvkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   pvkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 2, sets, 0, NULL);
   pvkCmdDispatch(cmd, groups, 1, 1);
   size_t boff = 0;
   for (unsigned i = 0; i < NTEX; i++) {
      if (!TEX[i].storage)
         continue;
      barrier(cmd, tx[i].image, &TEX[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
              VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
              VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      copy_regions(&TEX[i], boff, reg);
      pvkCmdCopyImageToBuffer(cmd, tx[i].image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, back.buffer, TEX[i].mips, reg);
      boff += tx[i].bytes;
   }
   VkMemoryBarrier hb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL,
                          VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
   pvkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb, 0, NULL, 0, NULL);
   if (pvkEndCommandBuffer(cmd) != VK_SUCCESS)
      return 1;
   VkSubmitInfo sub = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd };
   if (pvkQueueSubmit(ctx.queue, 1, &sub, VK_NULL_HANDLE) != VK_SUCCESS ||
       pvkQueueWaitIdle(ctx.queue) != VK_SUCCESS) {
      fprintf(stderr, "TEXRUN: submit failed\n");
      return 1;
   }

   FILE *o = fopen(argv[6], "wb");
   if (!o || fwrite(bufs[0].mapped, 1, out_bytes, o) != out_bytes ||
       fwrite(back.mapped, 1, down, o) != down || fclose(o)) {
      fprintf(stderr, "TEXRUN: cannot write %s\n", argv[6]);
      return 1;
   }
   pvkDestroyPipeline(dev, pipe, NULL);
   pvkDestroyShaderModule(dev, sm, NULL);
   pvkDestroyPipelineLayout(dev, pl, NULL);
   pvkDestroyDescriptorPool(dev, pool, NULL);
   pvkDestroyDescriptorSetLayout(dev, dsl[0], NULL);
   pvkDestroyDescriptorSetLayout(dev, dsl[1], NULL);
   for (unsigned s = 0; s < 4; s++)
      pvkDestroySampler(dev, smp[s], NULL);
   for (unsigned i = 0; i < NTEX; i++) {
      pvkDestroyImageView(dev, tx[i].view, NULL);
      pvkDestroyImage(dev, tx[i].image, NULL);
      pvkFreeMemory(dev, tx[i].mem, NULL);
   }
   destroy_buffer(&ctx, &stage);
   destroy_buffer(&ctx, &back);
   for (unsigned i = 0; i < 1 + nin; i++)
      destroy_buffer(&ctx, &bufs[i]);
   cleanup_vulkan_context(&ctx);
   free(spv);
   return g_failures ? 1 : 0;
}
