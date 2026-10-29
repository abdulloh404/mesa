/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 *
 * Runs small PTX kernels through VK_NVX_binary_import and checks the results
 * against CPU references. Build with:
 *   cc -O1 -I<mesa>/include -o nvx_ptx_check nvx_ptx_check.c -lvulkan -lm
 */

#include <inttypes.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <vulkan/vulkan.h>

#define CHECK(x)                                                                                                       \
   do {                                                                                                                \
      VkResult r_ = (x);                                                                                               \
      if (r_ != VK_SUCCESS) {                                                                                          \
         fprintf(stderr, "%s failed: %d\n", #x, r_);                                                                   \
         exit(1);                                                                                                      \
      }                                                                                                                \
   } while (0)

#define BUF_SIZE                       (1u << 20)
#define MIN2(a, b)                     ((a) < (b) ? (a) : (b))
#define CU_LAUNCH_PARAM_END            ((const void *)0x00)
#define CU_LAUNCH_PARAM_BUFFER_POINTER ((const void *)0x01)
#define CU_LAUNCH_PARAM_BUFFER_SIZE    ((const void *)0x02)
#define OUT_OFF                        0x40000

static VkInstance instance;
static VkPhysicalDevice pdev;
static VkDevice dev;
static VkQueue queue;
static uint32_t qfam;
static PFN_vkCreateCuModuleNVX pCreateModule;
static PFN_vkCreateCuFunctionNVX pCreateFunction;
static PFN_vkDestroyCuModuleNVX pDestroyModule;
static PFN_vkDestroyCuFunctionNVX pDestroyFunction;
static PFN_vkCmdCuLaunchKernelNVX pLaunch;

static VkBuffer buffer;
static VkDeviceMemory buffer_mem;
static uint8_t *map;
static VkDeviceAddress buffer_va;
static VkCommandPool cmd_pool;
static VkCommandBuffer cmd;

static int failures;

static uint32_t
find_memory(uint32_t type_bits, VkMemoryPropertyFlags props)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(pdev, &mp);
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
      if ((type_bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
         return i;
   fprintf(stderr, "no memory type\n");
   exit(1);
}

static void
setup(void)
{
   VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_2};
   VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   CHECK(vkCreateInstance(&ici, NULL, &instance));
   uint32_t n = 1;
   CHECK(vkEnumeratePhysicalDevices(instance, &n, &pdev));

   uint32_t qn = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qn, NULL);
   VkQueueFamilyProperties *qp = calloc(qn, sizeof(*qp));
   vkGetPhysicalDeviceQueueFamilyProperties(pdev, &qn, qp);
   qfam = 0;
   for (uint32_t i = 0; i < qn; i++)
      if (qp[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
         qfam = i;
         break;
      }
   free(qp);

   float prio = 1.0f;
   VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                  .queueFamilyIndex = qfam,
                                  .queueCount = 1,
                                  .pQueuePriorities = &prio};
   VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                           .bufferDeviceAddress = VK_TRUE};
   const char *exts[] = {VK_NVX_BINARY_IMPORT_EXTENSION_NAME, VK_NVX_IMAGE_VIEW_HANDLE_EXTENSION_NAME};
   VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                             .pNext = &f12,
                             .queueCreateInfoCount = 1,
                             .pQueueCreateInfos = &qci,
                             .enabledExtensionCount = 2,
                             .ppEnabledExtensionNames = exts};
   CHECK(vkCreateDevice(pdev, &dci, NULL, &dev));
   vkGetDeviceQueue(dev, qfam, 0, &queue);
#define LOAD(var, name) var = (PFN_##name)vkGetDeviceProcAddr(dev, #name)
   LOAD(pCreateModule, vkCreateCuModuleNVX);
   LOAD(pCreateFunction, vkCreateCuFunctionNVX);
   LOAD(pDestroyModule, vkDestroyCuModuleNVX);
   LOAD(pDestroyFunction, vkDestroyCuFunctionNVX);
   LOAD(pLaunch, vkCmdCuLaunchKernelNVX);

   VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = BUF_SIZE,
                             .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT};
   CHECK(vkCreateBuffer(dev, &bci, NULL, &buffer));
   VkMemoryRequirements mr;
   vkGetBufferMemoryRequirements(dev, buffer, &mr);
   VkMemoryAllocateFlagsInfo flags = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
                                      .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT};
   VkMemoryAllocateInfo mai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &flags,
      .allocationSize = mr.size,
      .memoryTypeIndex =
         find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   CHECK(vkAllocateMemory(dev, &mai, NULL, &buffer_mem));
   CHECK(vkBindBufferMemory(dev, buffer, buffer_mem, 0));
   CHECK(vkMapMemory(dev, buffer_mem, 0, VK_WHOLE_SIZE, 0, (void **)&map));
   VkBufferDeviceAddressInfo bai = {.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = buffer};
   buffer_va = vkGetBufferDeviceAddress(dev, &bai);

   VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                                  .queueFamilyIndex = qfam};
   CHECK(vkCreateCommandPool(dev, &pci, NULL, &cmd_pool));
   VkCommandBufferAllocateInfo cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                      .commandPool = cmd_pool,
                                      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                      .commandBufferCount = 1};
   CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
}

static const char kHeader[] = ".version 8.0\n.target sm_80\n.address_size 64\n";

static const char *module_prefix = "";
static const char *param_decl = ".param .u64 p0";
static bool use_64bit_texturing;

static bool
run_kernel(const char *name, const char *body, uint32_t block, uint32_t grid)
{
   char *src = malloc(strlen(kHeader) + strlen(module_prefix) + strlen(body) + 512);
   sprintf(src,
           "%s%s.visible .entry %s(%s)\n{\n.reg .pred %%p<16>;\n.reg .b16 %%rs<64>;\n"
           ".reg .b32 %%r<128>;\n.reg .b64 %%rd<32>;\n.reg .f32 %%f<64>;\n.reg .f64 %%fd<8>;\n"
           "ld.param.u64 %%rd0, [p0];\ncvta.to.global.u64 %%rd1, %%rd0;\nadd.s64 %%rd2, %%rd1, %u;\n"
           "mov.u32 %%r0, %%tid.x;\nmov.u32 %%r1, %%laneid;\n%s\nret;\n}\n",
           kHeader, module_prefix, name, param_decl, OUT_OFF, body);
   module_prefix = "";
   param_decl = ".param .u64 p0";

   VkCuModuleNVX module;
   VkCuFunctionNVX function;
   VkCuModuleTexturingModeCreateInfoNVX texturing = {
      .sType = VK_STRUCTURE_TYPE_CU_MODULE_TEXTURING_MODE_CREATE_INFO_NVX,
      .use64bitTexturing = use_64bit_texturing};
   VkCuModuleCreateInfoNVX mci = {.sType = VK_STRUCTURE_TYPE_CU_MODULE_CREATE_INFO_NVX,
                                  .pNext = &texturing,
                                  .dataSize = strlen(src) + 1,
                                  .pData = src};
   VkResult r = pCreateModule(dev, &mci, NULL, &module);
   if (r != VK_SUCCESS) {
      printf("FAIL %s: module creation failed (%d)\n", name, r);
      free(src);
      return false;
   }
   VkCuFunctionCreateInfoNVX fci = {.sType = VK_STRUCTURE_TYPE_CU_FUNCTION_CREATE_INFO_NVX,
                                    .module = module,
                                    .pName = name};
   r = pCreateFunction(dev, &fci, NULL, &function);
   if (r != VK_SUCCESS) {
      printf("FAIL %s: function creation failed (%d)\n", name, r);
      pDestroyModule(dev, module, NULL);
      free(src);
      return false;
   }

   uint64_t va = buffer_va;
   const void *params[1] = {&va};
   VkCuLaunchInfoNVX info = {.sType = VK_STRUCTURE_TYPE_CU_LAUNCH_INFO_NVX,
                             .function = function,
                             .gridDimX = grid,
                             .gridDimY = 1,
                             .gridDimZ = 1,
                             .blockDimX = block,
                             .blockDimY = 1,
                             .blockDimZ = 1,
                             .paramCount = 1,
                             .pParams = params};
   VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, &info);
   CHECK(vkEndCommandBuffer(cmd));
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));

   pDestroyFunction(dev, function, NULL);
   pDestroyModule(dev, module, NULL);
   free(src);
   return true;
}

static uint32_t *
out32(void)
{
   return (uint32_t *)(map + OUT_OFF);
}

static void
clear_buffer(void)
{
   memset(map, 0, BUF_SIZE);
   memset(map + OUT_OFF, 0xcd, BUF_SIZE - OUT_OFF);
}

static int test_fail_count;

static void
expect_u32(const char *test, unsigned idx, uint32_t got, uint32_t want)
{
   if (got != want) {
      if (test_fail_count < 6)
         printf("  %s[%u]: got 0x%08x want 0x%08x\n", test, idx, got, want);
      test_fail_count++;
   }
}

static void
finish(const char *test)
{
   if (test_fail_count) {
      printf("FAIL %s (%d mismatches)\n", test, test_fail_count);
      failures++;
   } else {
      printf("ok   %s\n", test);
   }
   test_fail_count = 0;
}

static uint16_t
f2h(float f)
{
   _Float16 h = (_Float16)f;
   uint16_t bits;
   memcpy(&bits, &h, 2);
   return bits;
}

static float
h2f(uint16_t bits)
{
   _Float16 h;
   memcpy(&h, &bits, 2);
   return (float)h;
}

static float
e4m3_to_f(uint8_t v)
{
   int sign = v >> 7, exp = (v >> 3) & 0xf, mant = v & 7;
   float r;
   if (exp == 15 && mant == 7)
      r = NAN;
   else if (exp == 0)
      r = mant * ldexpf(1.0f, -9);
   else
      r = ldexpf(1.0f + mant / 8.0f, exp - 7);
   return sign ? -r : r;
}

static uint8_t
f_to_e4m3(float f)
{
   if (f != f)
      return 0x7f;
   uint8_t sign = signbit(f) ? 0x80 : 0;
   float x = fabsf(f);
   if (x > 448.0f)
      x = 448.0f;
   if (x < ldexpf(1.0f, -6)) {
      float m = x * 512.0f;
      int mi = (int)nearbyintf(m);
      return sign | (uint8_t)mi;
   }
   int e;
   float m = frexpf(x, &e);
   /* m in [0.5,1): mantissa with 3 bits after the leading one */
   float scaled = m * 16.0f; /* 8..16 */
   int mi = (int)nearbyintf(scaled);
   if (mi == 16) {
      mi = 8;
      e++;
   }
   int exp = e - 1 + 7;
   if (exp >= 15 && (exp > 15 || (mi & 7) > 6))
      return sign | 0x7e;
   return sign | (uint8_t)((exp << 3) | (mi & 7));
}

static void
test_warp(void)
{
   clear_buffer();
   run_kernel("warp",
              "mov.u32 %r2, 31;\nmov.u32 %r3, -1;\n"
              "shfl.sync.down.b32 %r4|%p0, %r0, 1, %r2, %r3;\n"
              "shfl.sync.up.b32 %r5, %r0, 1, 0, %r3;\n"
              "shfl.sync.bfly.b32 %r6, %r0, 1, %r2, %r3;\n"
              "shfl.sync.idx.b32 %r7, %r0, 5, %r2, %r3;\n"
              "and.b32 %r8, %r1, 1;\nsetp.ne.u32 %p1, %r8, 0;\n"
              "vote.sync.ballot.b32 %r9, %p1, %r3;\n"
              "selp.u32 %r10, 1, 0, %p0;\n"
              "vote.sync.any.pred %p2, %p1, %r3;\nvote.sync.all.pred %p3, %p1, %r3;\n"
              "selp.u32 %r11, 1, 0, %p2;\nselp.u32 %r12, 1, 0, %p3;\n"
              "mul.wide.u32 %rd3, %r0, 48;\nadd.s64 %rd4, %rd2, %rd3;\n"
              "st.global.v4.u32 [%rd4], {%r1, %r4, %r5, %r6};\n"
              "st.global.v4.u32 [%rd4+16], {%r7, %r9, %r10, %r0};\n"
              "st.global.v4.u32 [%rd4+32], {%r11, %r12, %r0, %r0};\n",
              64, 1);
   uint32_t *o = out32();
   for (unsigned t = 0; t < 64; t++) {
      unsigned w = t >> 5, l = t & 31;
      expect_u32("laneid", t, o[t * 12 + 0], l);
      expect_u32("shfl.down", t, o[t * 12 + 1], l < 31 ? t + 1 : t);
      expect_u32("shfl.up", t, o[t * 12 + 2], l > 0 ? t - 1 : t);
      expect_u32("shfl.bfly", t, o[t * 12 + 3], t ^ 1);
      expect_u32("shfl.idx", t, o[t * 12 + 4], w * 32 + 5);
      expect_u32("ballot", t, o[t * 12 + 5], 0xaaaaaaaau);
      expect_u32("shfl.pred", t, o[t * 12 + 6], l < 31);
      expect_u32("tid", t, o[t * 12 + 7], t);
      expect_u32("vote.any", t, o[t * 12 + 8], 1);
      expect_u32("vote.all", t, o[t * 12 + 9], 0);
   }
   finish("warp shuffles and votes");
}

static void
test_movmatrix(void)
{
   clear_buffer();
   run_kernel("movm",
              "shl.b32 %r2, %r1, 1;\nadd.s32 %r3, %r2, 1;\ncvt.u16.u32 %rs0, %r2;\ncvt.u16.u32 %rs1, %r3;\n"
              "mov.b32 %r4, {%rs0, %rs1};\nmovmatrix.sync.aligned.m8n8.trans.b16 %r5, %r4;\n"
              "mul.wide.u32 %rd3, %r0, 4;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.u32 [%rd4], %r5;\n",
              32, 1);
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      uint32_t lo = (2 * t) * 8 + g, hi = (2 * t + 1) * 8 + g;
      expect_u32("movmatrix", l, o[l], lo | (hi << 16));
   }
   finish("movmatrix transpose");
}

static void
test_ldmatrix(void)
{
   clear_buffer();
   run_kernel("ldm",
              ".shared .align 16 .b8 smem[512];\n"
              "mov.u32 %r2, smem;\nshl.b32 %r3, %r0, 4;\nadd.s32 %r4, %r2, %r3;\n"
              "shl.b32 %r5, %r0, 3;\n"
              "add.s32 %r6, %r5, 1;\nshl.b32 %r7, %r6, 16;\nor.b32 %r8, %r5, %r7;\n"
              "add.s32 %r9, %r5, 2;\nadd.s32 %r10, %r5, 3;\nshl.b32 %r11, %r10, 16;\nor.b32 %r12, %r9, %r11;\n"
              "add.s32 %r13, %r5, 4;\nadd.s32 %r14, %r5, 5;\nshl.b32 %r15, %r14, 16;\nor.b32 %r16, %r13, %r15;\n"
              "add.s32 %r17, %r5, 6;\nadd.s32 %r18, %r5, 7;\nshl.b32 %r19, %r18, 16;\nor.b32 %r20, %r17, %r19;\n"
              "st.shared.v4.u32 [%r4], {%r8, %r12, %r16, %r20};\nbar.sync 0;\n"
              "shr.u32 %r21, %r0, 3;\nshl.b32 %r22, %r21, 7;\nand.b32 %r23, %r0, 7;\nshl.b32 %r24, %r23, 4;\n"
              "add.s32 %r25, %r2, %r22;\nadd.s32 %r26, %r25, %r24;\n"
              "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r30, %r31, %r32, %r33}, [%r26];\n"
              "ldmatrix.sync.aligned.m8n8.x4.trans.shared.b16 {%r34, %r35, %r36, %r37}, [%r26];\n"
              "mul.wide.u32 %rd3, %r0, 32;\nadd.s64 %rd4, %rd2, %rd3;\n"
              "st.global.v4.u32 [%rd4], {%r30, %r31, %r32, %r33};\n"
              "st.global.v4.u32 [%rd4+16], {%r34, %r35, %r36, %r37};\n",
              32, 1);
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned i = 0; i < 4; i++) {
         uint32_t lo = i * 64 + g * 8 + 2 * t, hi = lo + 1;
         expect_u32("ldmatrix", l * 4 + i, o[l * 8 + i], lo | (hi << 16));
         uint32_t tlo = i * 64 + (2 * t) * 8 + g, thi = i * 64 + (2 * t + 1) * 8 + g;
         expect_u32("ldmatrix.trans", l * 4 + i, o[l * 8 + 4 + i], tlo | (thi << 16));
      }
   }
   finish("ldmatrix x4 and trans");
}

/* fragment address helpers in PTX: %r40 = g, %r41 = t */
static const char kFragPrologue[] = "shr.u32 %r40, %r1, 2;\nand.b32 %r41, %r1, 3;\n";

static void
load_u32_at(char *dst, const char *reg, const char *expr_reg)
{
   sprintf(dst + strlen(dst),
           "mul.wide.u32 %%rd10, %s, 1;\nadd.s64 %%rd11, %%rd1, %%rd10;\nld.global.u32 %s, [%%rd11];\n", expr_reg, reg);
}

static void
test_mma_f16(void)
{
   clear_buffer();
   uint16_t *A = (uint16_t *)map, *Bt = (uint16_t *)(map + 512), *C = (uint16_t *)(map + 768);
   float Af[16][16], Bf[16][8], Cf[16][8];
   for (unsigned r = 0; r < 16; r++)
      for (unsigned k = 0; k < 16; k++) {
         Af[r][k] = (float)((int)((r * 3 + k) % 7) - 3) * 0.5f;
         A[r * 16 + k] = f2h(Af[r][k]);
      }
   for (unsigned k = 0; k < 16; k++)
      for (unsigned n = 0; n < 8; n++) {
         Bf[k][n] = (float)((int)((k + n * 5) % 5) - 2);
         Bt[n * 16 + k] = f2h(Bf[k][n]);
         Bt[256 + n * 16 + k] = f2h((float)((int)((k * 2 + n) % 7) - 3) * 0.5f);
      }
   for (unsigned r = 0; r < 16; r++)
      for (unsigned n = 0; n < 8; n++) {
         Cf[r][n] = (float)((int)((r + n) % 3)) * 0.25f;
         C[r * 8 + n] = f2h(Cf[r][n]);
      }
   char body[4096] = "";
   strcat(body, kFragPrologue);
   /* byte offsets: a0=(g*16+2t)*2 a1=((g+8)*16+2t)*2 a2=(g*16+2t+8)*2 a3=((g+8)*16+2t+8)*2 */
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n"); /* (g*16+2t)*2 */
   strcat(body, "add.s32 %r45, %r44, 256;\nadd.s32 %r46, %r44, 16;\nadd.s32 %r47, %r44, 272;\n");
   load_u32_at(body, "%r50", "%r44");
   load_u32_at(body, "%r51", "%r45");
   load_u32_at(body, "%r52", "%r46");
   load_u32_at(body, "%r53", "%r47");
   /* b0 = 512+(g*16+2t)*2, b1 = +16 */
   strcat(body, "add.s32 %r48, %r44, 512;\nadd.s32 %r49, %r44, 528;\n");
   load_u32_at(body, "%r54", "%r48");
   load_u32_at(body, "%r55", "%r49");
   /* c0 = 768+(g*8+2t)*2, c1 = 768+((g+8)*8+2t)*2 */
   strcat(body,
          "shl.b32 %r56, %r40, 4;\nadd.s32 %r57, %r56, %r43;\nadd.s32 %r58, %r57, 768;\nadd.s32 %r59, %r57, 896;\n");
   load_u32_at(body, "%r60", "%r58");
   load_u32_at(body, "%r61", "%r59");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r62, %r63}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r60, %r61};\n");
   strcat(body, "add.s32 %r64, %r44, 1024;\nadd.s32 %r65, %r44, 1040;\n");
   load_u32_at(body, "%r66", "%r64");
   load_u32_at(body, "%r67", "%r65");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r68, %r69}, {%r50, %r51, %r52, %r53}, "
                "{%r66, %r67}, {%r63, %r62};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r70, %r71}, {%r50, %r51, %r52, %r53}, "
                "{%r66, %r67}, {%r60, %r61};\n");
   strcat(body,
          "mul.wide.u32 %rd3, %r0, 32;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v4.u32 [%rd4], {%r62, %r63, %r68, %r69};\n"
          "st.global.v2.u32 [%rd4+16], {%r70, %r71};\n");
   run_kernel("mmaf16", body, 32, 1);

   uint32_t *o = out32();
   float B2[16][8];
   for (unsigned k = 0; k < 16; k++)
      for (unsigned n = 0; n < 8; n++)
         B2[k][n] = h2f(Bt[256 + n * 16 + k]);
   uint16_t D1[16][8];
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned i = 0; i < 2; i++) {
         unsigned r = g + 8 * i;
         for (unsigned j = 0; j < 2; j++) {
            unsigned n = 2 * t + j;
            float acc = Cf[r][n];
            for (unsigned k = 0; k < 16; k++)
               acc = fmaf(Af[r][k], Bf[k][n], acc);
            uint16_t want = f2h(acc);
            uint16_t got = (o[l * 8 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.f16", l * 4 + i * 2 + j, got, want);
            D1[r][n] = want;
         }
      }
   }
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned i = 0; i < 2; i++) {
         unsigned r = g + 8 * i;
         for (unsigned j = 0; j < 2; j++) {
            unsigned n = 2 * t + j;
            float acc = h2f(D1[g + 8 * (1 - i)][n]), acc3 = Cf[r][n];
            for (unsigned k = 0; k < 16; k++) {
               acc = fmaf(Af[r][k], B2[k][n], acc);
               acc3 = fmaf(Af[r][k], B2[k][n], acc3);
            }
            uint16_t got = (o[l * 8 + 2 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.f16 chain", l * 4 + i * 2 + j, got, f2h(acc));
            got = (o[l * 8 + 4 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.f16 pair", l * 4 + i * 2 + j, got, f2h(acc3));
         }
      }
   }
   finish("mma m16n8k16 f16");
}

static void
test_mma_fp8(void)
{
   clear_buffer();
   uint8_t *A = map, *Bt = map + 512;
   uint16_t *C = (uint16_t *)(map + 768);
   static const uint8_t vals[] = {0x38, 0x40, 0xb8, 0x30, 0x00, 0x44, 0xc0, 0x28};
   float Af[16][32], Bf[32][8], Cf[16][8];
   for (unsigned r = 0; r < 16; r++)
      for (unsigned k = 0; k < 32; k++) {
         A[r * 32 + k] = vals[(r * 5 + k) % 8];
         Af[r][k] = e4m3_to_f(A[r * 32 + k]);
      }
   for (unsigned k = 0; k < 32; k++)
      for (unsigned n = 0; n < 8; n++) {
         Bt[n * 32 + k] = vals[(k + n * 3) % 8];
         Bf[k][n] = e4m3_to_f(Bt[n * 32 + k]);
         Bt[512 + n * 32 + k] = vals[(k * 3 + n + 1) % 8];
      }
   for (unsigned r = 0; r < 16; r++)
      for (unsigned n = 0; n < 8; n++) {
         Cf[r][n] = (float)((int)((r * 2 + n) % 5)) * 0.5f;
         C[r * 8 + n] = f2h(Cf[r][n]);
      }
   char body[4096] = "";
   strcat(body, kFragPrologue);
   /* a0 = g*32+4t, a1 = +256, a2 = +16, a3 = +272 */
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n");
   strcat(body, "add.s32 %r45, %r44, 256;\nadd.s32 %r46, %r44, 16;\nadd.s32 %r47, %r44, 272;\n");
   load_u32_at(body, "%r50", "%r44");
   load_u32_at(body, "%r51", "%r45");
   load_u32_at(body, "%r52", "%r46");
   load_u32_at(body, "%r53", "%r47");
   strcat(body, "add.s32 %r48, %r44, 512;\nadd.s32 %r49, %r44, 528;\n");
   load_u32_at(body, "%r54", "%r48");
   load_u32_at(body, "%r55", "%r49");
   strcat(body,
          "shl.b32 %r56, %r40, 4;\nadd.s32 %r57, %r56, %r43;\nadd.s32 %r58, %r57, 768;\nadd.s32 %r59, %r57, 896;\n");
   load_u32_at(body, "%r60", "%r58");
   load_u32_at(body, "%r61", "%r59");
   strcat(body, "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%r62, %r63}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r60, %r61};\n");
   strcat(body, "add.s32 %r64, %r44, 1024;\nadd.s32 %r65, %r44, 1040;\n");
   load_u32_at(body, "%r66", "%r64");
   load_u32_at(body, "%r67", "%r65");
   strcat(body, "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%r68, %r69}, {%r50, %r51, %r52, %r53}, "
                "{%r66, %r67}, {%r63, %r62};\n");
   strcat(body, "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%r70, %r71}, {%r50, %r51, %r52, %r53}, "
                "{%r66, %r67}, {%r60, %r61};\n");
   strcat(body,
          "mul.wide.u32 %rd3, %r0, 32;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v4.u32 [%rd4], {%r62, %r63, %r68, %r69};\n"
          "st.global.v2.u32 [%rd4+16], {%r70, %r71};\n");
   run_kernel("mmafp8", body, 32, 1);

   uint32_t *o = out32();
   uint16_t D1[16][8];
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned i = 0; i < 2; i++) {
         unsigned r = g + 8 * i;
         for (unsigned j = 0; j < 2; j++) {
            unsigned n = 2 * t + j;
            float acc = Cf[r][n];
            for (unsigned k = 0; k < 32; k++)
               acc = fmaf(Af[r][k], Bf[k][n], acc);
            uint16_t want = f2h(acc);
            uint16_t got = (o[l * 8 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.fp8", l * 4 + i * 2 + j, got, want);
            D1[r][n] = want;
         }
      }
   }
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned i = 0; i < 2; i++) {
         unsigned r = g + 8 * i;
         for (unsigned j = 0; j < 2; j++) {
            unsigned n = 2 * t + j;
            float acc = h2f(D1[g + 8 * (1 - i)][n]);
            for (unsigned k = 0; k < 32; k++)
               acc = fmaf(Af[r][k], e4m3_to_f(Bt[1024 - 512 + n * 32 + k]), acc);
            uint16_t want = f2h(acc);
            uint16_t got = (o[l * 8 + 2 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.fp8 chain", l * 4 + i * 2 + j, got, want);
            float acc3 = Cf[r][n];
            for (unsigned k = 0; k < 32; k++)
               acc3 = fmaf(Af[r][k], e4m3_to_f(Bt[512 + n * 32 + k]), acc3);
            got = (o[l * 8 + 4 + i] >> (16 * j)) & 0xffff;
            expect_u32("mma.fp8 pair", l * 4 + i * 2 + j, got, f2h(acc3));
         }
      }
   }
   finish("mma m16n8k32 e4m3");
}

static void
test_mma_fp8_chain(void)
{
   clear_buffer();
   uint8_t *A = (uint8_t *)map, *Bt = (uint8_t *)(map + 1024);
   uint16_t *C = (uint16_t *)(map + 512);
   static const uint8_t vals[8] = {0x38, 0xb8, 0x40, 0xb0, 0x30, 0xc0, 0x3c, 0x00};
   float Af[16][32], Bf[4][32][8], Cf[16][8];
   for (unsigned r = 0; r < 16; r++)
      for (unsigned k = 0; k < 32; k++) {
         A[r * 32 + k] = vals[(r * 5 + k) % 8];
         Af[r][k] = e4m3_to_f(A[r * 32 + k]);
      }
   for (unsigned t = 0; t < 4; t++)
      for (unsigned k = 0; k < 32; k++)
         for (unsigned n = 0; n < 8; n++) {
            Bt[t * 256 + n * 32 + k] = vals[(k * (t + 1) + n * 3 + t) % 8];
            Bf[t][k][n] = e4m3_to_f(Bt[t * 256 + n * 32 + k]);
         }
   for (unsigned r = 0; r < 16; r++)
      for (unsigned n = 0; n < 8; n++) {
         Cf[r][n] = (float)((int)((r * 2 + n) % 5)) * 0.5f;
         C[r * 8 + n] = f2h(Cf[r][n]);
      }
   char body[4096] = "";
   strcat(body, kFragPrologue);
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n");
   strcat(body, "add.s32 %r45, %r44, 256;\nadd.s32 %r46, %r44, 16;\nadd.s32 %r47, %r44, 272;\n");
   load_u32_at(body, "%r50", "%r44");
   load_u32_at(body, "%r51", "%r45");
   load_u32_at(body, "%r52", "%r46");
   load_u32_at(body, "%r53", "%r47");
   strcat(body,
          "shl.b32 %r56, %r40, 4;\nadd.s32 %r57, %r56, %r43;\nadd.s32 %r58, %r57, 512;\nadd.s32 %r59, %r57, 640;\n");
   load_u32_at(body, "%r60", "%r58");
   load_u32_at(body, "%r61", "%r59");
   static const char *const breg[4][2] = {{"%r54", "%r55"}, {"%r66", "%r67"}, {"%r80", "%r81"}, {"%r82", "%r83"}};
   for (unsigned t = 0; t < 4; t++) {
      sprintf(body + strlen(body), "add.s32 %%r48, %%r44, %u;\nadd.s32 %%r49, %%r44, %u;\n", 1024 + t * 256,
              1040 + t * 256);
      load_u32_at(body, breg[t][0], "%r48");
      load_u32_at(body, breg[t][1], "%r49");
   }
   static const char kMma[] = "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%s}, {%%r50, %%r51, %%r52, %%r53}, "
                              "{%s, %s}, {%s};\n";
   sprintf(body + strlen(body), kMma, "%r70, %r71", breg[0][0], breg[0][1], "%r60, %r61");
   sprintf(body + strlen(body), kMma, "%r72, %r73", breg[1][0], breg[1][1], "%r60, %r61");
   sprintf(body + strlen(body), kMma, "%r74, %r75", breg[2][0], breg[2][1], "%r70, %r71");
   sprintf(body + strlen(body), kMma, "%r76, %r77", breg[3][0], breg[3][1], "%r72, %r73");
   sprintf(body + strlen(body), kMma, "%r78, %r79", breg[0][0], breg[0][1], "%r74, %r75");
   sprintf(body + strlen(body), kMma, "%r84, %r85", breg[1][0], breg[1][1], "%r76, %r77");
   sprintf(body + strlen(body), kMma, "%r86, %r87", breg[2][0], breg[2][1], "%r60, %r61");
   sprintf(body + strlen(body), kMma, "%r88, %r89", breg[3][0], breg[3][1], "%r60, %r61");
   sprintf(body + strlen(body), kMma, "%r90, %r91", breg[1][0], breg[1][1], "%r86, %r87");
   sprintf(body + strlen(body), kMma, "%r92, %r93", breg[0][0], breg[0][1], "%r88, %r89");
   strcat(body,
          "mul.wide.u32 %rd3, %r0, 32;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v4.u32 [%rd4], {%r78, %r79, %r84, %r85};\n"
          "st.global.v4.u32 [%rd4+16], {%r90, %r91, %r92, %r93};\n");
   run_kernel("mmafp8chain", body, 32, 1);

   static const unsigned chains[4][3] = {{0, 2, 0}, {1, 3, 1}, {2, 1, 4}, {3, 0, 4}};
   uint32_t *o = out32();
   for (unsigned s = 0; s < 4; s++)
      for (unsigned l = 0; l < 32; l++) {
         unsigned g = l >> 2, t = l & 3;
         for (unsigned i = 0; i < 2; i++) {
            unsigned r = g + 8 * i;
            for (unsigned j = 0; j < 2; j++) {
               unsigned n = 2 * t + j;
               float acc = Cf[r][n];
               for (unsigned link = 0; link < 3 && chains[s][link] < 4; link++)
                  for (unsigned k = 0; k < 32; k++)
                     acc = fmaf(Af[r][k], Bf[chains[s][link]][k][n], acc);
               uint16_t got = (o[l * 8 + s * 2 + i] >> (16 * j)) & 0xffff;
               expect_u32("mma.fp8 chain", s * 128 + l * 4 + i * 2 + j, got, f2h(acc));
            }
         }
      }
   finish("mma m16n8k32 e4m3 chains");
}

static void
test_wmma(void)
{
   clear_buffer();
   uint16_t *A = (uint16_t *)map, *Bt = (uint16_t *)(map + 512), *C = (uint16_t *)(map + 1024);
   float Af[16][16], Bf[16][16], Cf[16][16];
   for (unsigned r = 0; r < 16; r++)
      for (unsigned k = 0; k < 16; k++) {
         Af[r][k] = (float)((int)((r * 3 + k) % 7) - 3) * 0.5f;
         A[r * 16 + k] = f2h(Af[r][k]);
      }
   for (unsigned k = 0; k < 16; k++)
      for (unsigned n = 0; n < 16; n++) {
         Bf[k][n] = (float)((int)((k + n * 5) % 5) - 2);
         Bt[n * 16 + k] = f2h(Bf[k][n]);
      }
   for (unsigned r = 0; r < 16; r++)
      for (unsigned n = 0; n < 16; n++) {
         Cf[r][n] = (float)((int)((r + n) % 3)) * 0.25f;
         C[r * 16 + n] = f2h(Cf[r][n]);
      }
   char body[6144] = "";
   strcat(body, kFragPrologue);
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n");
   strcat(body, "add.s32 %r45, %r44, 256;\nadd.s32 %r46, %r44, 16;\nadd.s32 %r47, %r44, 272;\n");
   load_u32_at(body, "%r50", "%r44");
   load_u32_at(body, "%r51", "%r45");
   load_u32_at(body, "%r52", "%r46");
   load_u32_at(body, "%r53", "%r47");
   /* b0 = 512+(g*16+2t)*2, b1 = +16, b2 = 512+((g+8)*16+2t)*2, b3 = +16 */
   strcat(body,
          "add.s32 %r48, %r44, 512;\nadd.s32 %r49, %r44, 528;\nadd.s32 %r70, %r44, 768;\nadd.s32 %r71, %r44, 784;\n");
   load_u32_at(body, "%r54", "%r48");
   load_u32_at(body, "%r55", "%r49");
   load_u32_at(body, "%r56", "%r70");
   load_u32_at(body, "%r57", "%r71");
   /* c0 = 1024+(g*16+2t)*2, c1 = +256 (row g+8), c2 = +16 (col +8), c3 = +272 */
   strcat(
      body,
      "add.s32 %r72, %r44, 1024;\nadd.s32 %r73, %r44, 1280;\nadd.s32 %r74, %r44, 1040;\nadd.s32 %r75, %r44, 1296;\n");
   load_u32_at(body, "%r60", "%r72");
   load_u32_at(body, "%r61", "%r73");
   load_u32_at(body, "%r76", "%r74");
   load_u32_at(body, "%r77", "%r75");
   strcat(body, "mov.u32 %r78, 0;\n");
   strcat(body, "wmma.mma.sync.aligned.row.col.m16n16k16.f16.f16 {%r62, %r63, %r64, %r65}, "
                "{%r50, %r51, %r52, %r53, %r78, %r78, %r78, %r78}, {%r54, %r55, %r56, %r57, %r78, %r78, %r78, %r78}, "
                "{%r60, %r61, %r76, %r77};\n");
   strcat(
      body,
      "mul.wide.u32 %rd3, %r0, 16;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v4.u32 [%rd4], {%r62, %r63, %r64, %r65};\n");
   run_kernel("wmma", body, 32, 1);

   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned reg = 0; reg < 4; reg++) {
         unsigned r = g + 8 * (reg & 1);
         unsigned nbase = 2 * t + 8 * (reg >> 1);
         for (unsigned j = 0; j < 2; j++) {
            unsigned n = nbase + j;
            float acc = Cf[r][n];
            for (unsigned k = 0; k < 16; k++)
               acc = fmaf(Af[r][k], Bf[k][n], acc);
            uint16_t want = f2h(acc);
            uint16_t got = (o[l * 4 + reg] >> (16 * j)) & 0xffff;
            expect_u32("wmma", l * 8 + reg * 2 + j, got, want);
         }
      }
   }
   finish("wmma m16n16k16 f16 (self-consistent layout)");
}

static void
test_mma_resident(void)
{
   clear_buffer();
   float Af[3][16][16], B0f[3][16][8], B1f[3][16][8];
   for (unsigned i = 0; i < 3; i++) {
      uint16_t *A = (uint16_t *)(map + i * 512), *B0 = (uint16_t *)(map + 2048 + i * 512), *B1 = B0 + 128;
      for (unsigned r = 0; r < 16; r++)
         for (unsigned k = 0; k < 16; k++) {
            Af[i][r][k] = (float)((int)((r * 3 + k + i) % 7) - 3) * 0.5f;
            A[r * 16 + k] = f2h(Af[i][r][k]);
         }
      for (unsigned k = 0; k < 16; k++)
         for (unsigned n = 0; n < 8; n++) {
            B0f[i][k][n] = (float)((int)((k + n * 5 + i) % 5) - 2);
            B1f[i][k][n] = (float)((int)((k * 3 + n + 2 * i) % 5) - 2);
            B0[n * 16 + k] = f2h(B0f[i][k][n]);
            B1[n * 16 + k] = f2h(B1f[i][k][n]);
         }
   }
   char body[8192] = "";
   strcat(body, kFragPrologue);
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n");
   strcat(body, "mov.b32 %r60, 0;\nmov.b32 %r61, 0;\nmov.b32 %r62, 0;\nmov.b32 %r63, 0;\nmov.b32 %r64, 0;\n"
                "mov.b32 %r65, 0;\nmov.u32 %r70, 0;\nmov.u32 %r71, 0;\n");
   strcat(body, "$L__res_loop:\n");
   strcat(body,
          "add.s32 %r45, %r44, %r71;\nadd.s32 %r46, %r45, 256;\nadd.s32 %r47, %r45, 16;\nadd.s32 %r48, %r45, 272;\n");
   load_u32_at(body, "%r50", "%r45");
   load_u32_at(body, "%r51", "%r46");
   load_u32_at(body, "%r52", "%r47");
   load_u32_at(body, "%r53", "%r48");
   strcat(
      body,
      "add.s32 %r49, %r45, 2048;\nadd.s32 %r58, %r45, 2064;\nadd.s32 %r59, %r45, 2304;\nadd.s32 %r67, %r45, 2320;\n");
   load_u32_at(body, "%r54", "%r49");
   load_u32_at(body, "%r55", "%r58");
   load_u32_at(body, "%r56", "%r59");
   load_u32_at(body, "%r57", "%r67");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r60, %r61}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r60, %r61};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r62, %r63}, {%r50, %r51, %r52, %r53}, "
                "{%r56, %r57}, {%r62, %r63};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r64, %r65}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r64, %r65};\n");
   strcat(body, "setp.eq.u32 %p1, %r70, 1;\n@%p1 mov.b32 %r66, %r60;\n@%p1 mov.b32 %r64, %r66;\n");
   strcat(body,
          "add.u32 %r70, %r70, 1;\nadd.u32 %r71, %r71, 512;\nsetp.lt.u32 %p2, %r70, 3;\n@%p2 bra $L__res_loop;\n");
   strcat(body, "mul.wide.u32 %rd3, %r0, 24;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v2.u32 [%rd4], {%r60, %r61};\n"
                "st.global.v2.u32 [%rd4+8], {%r62, %r63};\nst.global.v2.u32 [%rd4+16], {%r64, %r65};\n");
   run_kernel("mmares", body, 32, 1);

   float acc[3][16][8] = {{{0}}};
   for (unsigned i = 0; i < 3; i++) {
      for (unsigned which = 0; which < 3; which++) {
         float (*B)[8] = which == 1 ? B1f[i] : B0f[i];
         for (unsigned r = 0; r < 16; r++)
            for (unsigned n = 0; n < 8; n++) {
               float v = acc[which][r][n];
               for (unsigned k = 0; k < 16; k++)
                  v = fmaf(Af[i][r][k], B[k][n], v);
               acc[which][r][n] = h2f(f2h(v));
            }
      }
      if (i == 1)
         for (unsigned r = 0; r < 8; r++)
            for (unsigned n = 0; n < 8; n++)
               acc[2][r][n] = acc[0][r][n];
   }
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned which = 0; which < 3; which++)
         for (unsigned i = 0; i < 2; i++)
            for (unsigned j = 0; j < 2; j++) {
               uint16_t want = f2h(acc[which][g + 8 * i][2 * t + j]);
               uint16_t got = (o[l * 6 + which * 2 + i] >> (16 * j)) & 0xffff;
               expect_u32("mma.resident", l * 12 + which * 4 + i * 2 + j, got, want);
            }
   }
   finish("mma resident accumulators in a loop");
}

static void
test_mma_ldmatrix(void)
{
   clear_buffer();
   float Af[2][16][16], Bf[2][16][16];
   for (unsigned i = 0; i < 2; i++) {
      uint16_t *A = (uint16_t *)(map + i * 1024), *B = (uint16_t *)(map + i * 1024 + 512);
      for (unsigned r = 0; r < 16; r++)
         for (unsigned k = 0; k < 16; k++) {
            Af[i][r][k] = (float)((int)((r * 3 + k + i) % 7) - 3) * 0.5f;
            A[r * 16 + k] = f2h(Af[i][r][k]);
         }
      for (unsigned k = 0; k < 16; k++)
         for (unsigned n = 0; n < 16; n++) {
            Bf[i][k][n] = (float)((int)((k + n * 5 + i) % 5) - 2);
            B[n * 16 + k] = f2h(Bf[i][k][n]);
         }
   }
   char body[8192] = "";
   strcat(body, ".shared .align 16 .b8 ldm_tiles[2048];\nmov.u32 %r80, ldm_tiles;\nshl.b32 %r81, %r1, 6;\n"
                "add.s32 %r82, %r80, %r81;\nmul.wide.u32 %rd10, %r81, 1;\nadd.s64 %rd11, %rd1, %rd10;\n");
   for (unsigned c = 0; c < 4; c++)
      sprintf(body + strlen(body),
              "ld.global.v4.u32 {%%r84, %%r85, %%r86, %%r87}, [%%rd11+%u];\n"
              "st.shared.v4.u32 [%%r82+%u], {%%r84, %%r85, %%r86, %%r87};\n",
              c * 16, c * 16);
   strcat(body, "bar.sync 0;\nmov.b32 %r60, 0;\nmov.b32 %r61, 0;\nmov.b32 %r62, 0;\nmov.b32 %r63, 0;\n"
                "mov.u32 %r70, 0;\nmov.u32 %r71, %r80;\n");
   strcat(
      body,
      "$L__ldm_loop:\nshr.u32 %r88, %r1, 3;\nand.b32 %r89, %r1, 7;\nand.b32 %r90, %r88, 1;\nshr.u32 %r91, %r88, 1;\n"
      "shl.b32 %r92, %r90, 3;\nadd.u32 %r92, %r92, %r89;\nshl.b32 %r92, %r92, 5;\nshl.b32 %r93, %r91, 4;\n"
      "add.u32 %r94, %r71, %r92;\nadd.u32 %r94, %r94, %r93;\n"
      "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r50, %r51, %r52, %r53}, [%r94];\n"
      "shl.b32 %r95, %r91, 3;\nadd.u32 %r95, %r95, %r89;\nshl.b32 %r95, %r95, 5;\nshl.b32 %r96, %r90, 4;\n"
      "add.u32 %r97, %r71, %r95;\nadd.u32 %r97, %r97, %r96;\nadd.u32 %r97, %r97, 512;\n"
      "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r54, %r55, %r56, %r57}, [%r97];\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r60, %r61}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r60, %r61};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r62, %r63}, {%r50, %r51, %r52, %r53}, "
                "{%r56, %r57}, {%r62, %r63};\n");
   strcat(body,
          "add.u32 %r70, %r70, 1;\nadd.u32 %r71, %r71, 1024;\nsetp.lt.u32 %p2, %r70, 2;\n@%p2 bra $L__ldm_loop;\n");
   strcat(body, "mul.wide.u32 %rd3, %r0, 16;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v2.u32 [%rd4], {%r60, %r61};\n"
                "st.global.v2.u32 [%rd4+8], {%r62, %r63};\n");
   run_kernel("mmaldm", body, 32, 1);

   float acc[16][16] = {{0}};
   for (unsigned i = 0; i < 2; i++)
      for (unsigned r = 0; r < 16; r++)
         for (unsigned n = 0; n < 16; n++) {
            float v = acc[r][n];
            for (unsigned k = 0; k < 16; k++)
               v = fmaf(Af[i][r][k], Bf[i][k][n], v);
            acc[r][n] = h2f(f2h(v));
         }
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned which = 0; which < 2; which++)
         for (unsigned i = 0; i < 2; i++)
            for (unsigned j = 0; j < 2; j++) {
               uint16_t want = f2h(acc[g + 8 * i][8 * which + 2 * t + j]);
               uint16_t got = (o[l * 4 + which * 2 + i] >> (16 * j)) & 0xffff;
               expect_u32("mma.ldmatrix", l * 8 + which * 4 + i * 2 + j, got, want);
            }
   }
   finish("mma fed by ldmatrix in a loop");
}

static void
test_mma_ldmatrix_loop(void)
{
   clear_buffer();
   float Af[3][16][16], Bf[3][16][16];
   for (unsigned i = 0; i < 3; i++) {
      uint16_t *A = (uint16_t *)(map + i * 1024), *B = (uint16_t *)(map + i * 1024 + 512);
      for (unsigned r = 0; r < 16; r++)
         for (unsigned k = 0; k < 16; k++) {
            Af[i][r][k] = (float)((int)((r * 5 + k + 2 * i) % 7) - 3) * 0.5f;
            A[r * 16 + k] = f2h(Af[i][r][k]);
         }
      for (unsigned k = 0; k < 16; k++)
         for (unsigned n = 0; n < 16; n++) {
            Bf[i][k][n] = (float)((int)((k * 3 + n + i) % 5) - 2);
            B[n * 16 + k] = f2h(Bf[i][k][n]);
         }
   }
   char body[8192] = "";
   strcat(body, ".shared .align 16 .b8 ldm_tiles[3072];\nmov.u32 %r80, ldm_tiles;\nmul.lo.u32 %r81, %r1, 96;\n"
                "add.s32 %r82, %r80, %r81;\nmul.wide.u32 %rd10, %r81, 1;\nadd.s64 %rd11, %rd1, %rd10;\n");
   for (unsigned c = 0; c < 6; c++)
      sprintf(body + strlen(body),
              "ld.global.v4.u32 {%%r84, %%r85, %%r86, %%r87}, [%%rd11+%u];\n"
              "st.shared.v4.u32 [%%r82+%u], {%%r84, %%r85, %%r86, %%r87};\n",
              c * 16, c * 16);
   strcat(body, "bar.sync 0;\nmov.b32 %r60, 0;\nmov.b32 %r61, 0;\nmov.b32 %r62, 0;\nmov.b32 %r63, 0;\n"
                "mov.u32 %r70, 0;\nmov.u32 %r71, %r80;\n");
   strcat(body, "shr.u32 %r88, %r1, 3;\nand.b32 %r89, %r1, 7;\nand.b32 %r90, %r88, 1;\nshr.u32 %r91, %r88, 1;\n"
                "shl.b32 %r92, %r90, 3;\nadd.u32 %r92, %r92, %r89;\nshl.b32 %r92, %r92, 5;\nshl.b32 %r93, %r91, 4;\n"
                "add.u32 %r92, %r92, %r93;\n"
                "shl.b32 %r95, %r91, 3;\nadd.u32 %r95, %r95, %r89;\nshl.b32 %r95, %r95, 5;\nshl.b32 %r96, %r90, 4;\n"
                "add.u32 %r95, %r95, %r96;\nadd.u32 %r95, %r95, 512;\n");
   strcat(body,
          "add.u32 %r94, %r71, %r92;\nldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r50, %r51, %r52, %r53}, [%r94];\n");
   strcat(body, "$L__ldm_loop2:\nadd.u32 %r97, %r71, %r95;\n"
                "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r54, %r55, %r56, %r57}, [%r97];\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r60, %r61}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%r60, %r61};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r62, %r63}, {%r50, %r51, %r52, %r53}, "
                "{%r56, %r57}, {%r62, %r63};\n");
   strcat(body, "add.u32 %r70, %r70, 1;\nadd.u32 %r71, %r71, 1024;\nadd.u32 %r94, %r71, %r92;\n"
                "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r50, %r51, %r52, %r53}, [%r94];\n"
                "setp.lt.u32 %p2, %r70, 2;\n@%p2 bra $L__ldm_loop2;\n");
   strcat(body, "mul.wide.u32 %rd3, %r0, 16;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v2.u32 [%rd4], {%r60, %r61};\n"
                "st.global.v2.u32 [%rd4+8], {%r62, %r63};\n");
   run_kernel("mmaldm2", body, 32, 1);

   float acc[16][16] = {{0}};
   for (unsigned i = 0; i < 2; i++)
      for (unsigned r = 0; r < 16; r++)
         for (unsigned n = 0; n < 16; n++) {
            float v = acc[r][n];
            for (unsigned k = 0; k < 16; k++)
               v = fmaf(Af[i][r][k], Bf[i][k][n], v);
            acc[r][n] = h2f(f2h(v));
         }
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned which = 0; which < 2; which++)
         for (unsigned i = 0; i < 2; i++)
            for (unsigned j = 0; j < 2; j++) {
               uint16_t want = f2h(acc[g + 8 * i][8 * which + 2 * t + j]);
               uint16_t got = (o[l * 4 + which * 2 + i] >> (16 * j)) & 0xffff;
               expect_u32("mma.ldmatrix2", l * 8 + which * 4 + i * 2 + j, got, want);
            }
   }
   finish("mma fed by ldmatrix reloaded at the loop end");
}

static void
test_mma_f32_resident(void)
{
   clear_buffer();
   float Af[3][16][16], A2f[3][16][16], B0f[3][16][8], B1f[3][16][8];
   for (unsigned i = 0; i < 3; i++) {
      uint16_t *A = (uint16_t *)(map + i * 1024), *A2 = A + 256, *B0 = (uint16_t *)(map + 4096 + i * 512),
               *B1 = B0 + 128;
      for (unsigned r = 0; r < 16; r++)
         for (unsigned k = 0; k < 16; k++) {
            Af[i][r][k] = (float)((int)((r * 3 + k + i) % 7) - 3) * 0.5f;
            A2f[i][r][k] = (float)((int)((r + k * 5 + 2 * i) % 7) - 3) * 0.25f;
            A[r * 16 + k] = f2h(Af[i][r][k]);
            A2[r * 16 + k] = f2h(A2f[i][r][k]);
         }
      for (unsigned k = 0; k < 16; k++)
         for (unsigned n = 0; n < 8; n++) {
            B0f[i][k][n] = (float)((int)((k + n * 5 + i) % 5) - 2);
            B1f[i][k][n] = (float)((int)((k * 3 + n + 2 * i) % 5) - 2);
            B0[n * 16 + k] = f2h(B0f[i][k][n]);
            B1[n * 16 + k] = f2h(B1f[i][k][n]);
         }
   }
   char body[8192] = "";
   strcat(body, kFragPrologue);
   strcat(body, "shl.b32 %r42, %r40, 5;\nshl.b32 %r43, %r41, 2;\nadd.s32 %r44, %r42, %r43;\n");
   for (unsigned i = 10; i < 22; i++)
      sprintf(body + strlen(body), "mov.f32 %%f%u, 0f00000000;\n", i);
   strcat(body, "mov.u32 %r70, 0;\nmov.u32 %r71, 0;\nmov.u32 %r72, 0;\n$L__f32_loop:\n");
   strcat(body,
          "add.s32 %r45, %r44, %r71;\nadd.s32 %r46, %r45, 256;\nadd.s32 %r47, %r45, 16;\nadd.s32 %r48, %r45, 272;\n");
   load_u32_at(body, "%r50", "%r45");
   load_u32_at(body, "%r51", "%r46");
   load_u32_at(body, "%r52", "%r47");
   load_u32_at(body, "%r53", "%r48");
   strcat(body,
          "add.s32 %r45, %r45, 512;\nadd.s32 %r46, %r46, 512;\nadd.s32 %r47, %r47, 512;\nadd.s32 %r48, %r48, 512;\n");
   load_u32_at(body, "%r58", "%r45");
   load_u32_at(body, "%r59", "%r46");
   load_u32_at(body, "%r60", "%r47");
   load_u32_at(body, "%r61", "%r48");
   strcat(body, "add.s32 %r49, %r44, %r72;\nadd.s32 %r49, %r49, 4096;\nadd.s32 %r62, %r49, 16;\nadd.s32 %r63, %r49, "
                "256;\nadd.s32 %r64, %r49, 272;\n");
   load_u32_at(body, "%r54", "%r49");
   load_u32_at(body, "%r55", "%r62");
   load_u32_at(body, "%r56", "%r63");
   load_u32_at(body, "%r57", "%r64");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f10, %f11, %f12, %f13}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%f10, %f11, %f12, %f13};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f14, %f15, %f16, %f17}, {%r50, %r51, %r52, %r53}, "
                "{%r56, %r57}, {%f14, %f15, %f16, %f17};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f14, %f15, %f16, %f17}, {%r58, %r59, %r60, %r61}, "
                "{%r54, %r55}, {%f14, %f15, %f16, %f17};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f18, %f19, %f20, %f21}, {%r58, %r59, %r60, %r61}, "
                "{%r56, %r57}, {%f18, %f19, %f20, %f21};\n");
   strcat(body, "add.u32 %r70, %r70, 1;\nadd.u32 %r71, %r71, 1024;\nadd.u32 %r72, %r72, 512;\nsetp.lt.u32 %p2, %r70, "
                "3;\n@%p2 bra $L__f32_loop;\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f30, %f31, %f32, %f33}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%f10, %f11, %f12, %f13};\n");
   strcat(body, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f34, %f35, %f36, %f37}, {%r50, %r51, %r52, %r53}, "
                "{%r54, %r55}, {%f18, %f19, %f20, %f21};\n");
   strcat(
      body,
      "mul.wide.u32 %rd3, %r0, 80;\nadd.s64 %rd4, %rd2, %rd3;\nst.global.v4.f32 [%rd4], {%f10, %f11, %f12, %f13};\n"
      "st.global.v4.f32 [%rd4+16], {%f14, %f15, %f16, %f17};\nst.global.v4.f32 [%rd4+32], {%f18, %f19, %f20, %f21};\n"
      "st.global.v4.f32 [%rd4+48], {%f30, %f31, %f32, %f33};\nst.global.v4.f32 [%rd4+64], {%f34, %f35, %f36, %f37};\n");
   run_kernel("mmaf32res", body, 32, 1);

   float acc[5][16][8] = {{{0}}};
   for (unsigned i = 0; i < 3; i++)
      for (unsigned r = 0; r < 16; r++)
         for (unsigned n = 0; n < 8; n++) {
            float v0 = acc[0][r][n], v1 = acc[1][r][n], v2 = acc[2][r][n];
            for (unsigned k = 0; k < 16; k++)
               v0 = fmaf(Af[i][r][k], B0f[i][k][n], v0);
            for (unsigned k = 0; k < 16; k++)
               v1 = fmaf(Af[i][r][k], B1f[i][k][n], v1);
            for (unsigned k = 0; k < 16; k++)
               v1 = fmaf(A2f[i][r][k], B0f[i][k][n], v1);
            for (unsigned k = 0; k < 16; k++)
               v2 = fmaf(A2f[i][r][k], B1f[i][k][n], v2);
            acc[0][r][n] = v0;
            acc[1][r][n] = v1;
            acc[2][r][n] = v2;
         }
   for (unsigned r = 0; r < 16; r++)
      for (unsigned n = 0; n < 8; n++) {
         float v = acc[0][r][n];
         for (unsigned k = 0; k < 16; k++)
            v = fmaf(Af[2][r][k], B0f[2][k][n], v);
         acc[3][r][n] = v;
         v = acc[2][r][n];
         for (unsigned k = 0; k < 16; k++)
            v = fmaf(Af[2][r][k], B0f[2][k][n], v);
         acc[4][r][n] = v;
      }
   float *o = (float *)out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned g = l >> 2, t = l & 3;
      for (unsigned which = 0; which < 5; which++)
         for (unsigned i = 0; i < 2; i++)
            for (unsigned j = 0; j < 2; j++) {
               float want = acc[which][g + 8 * i][2 * t + j];
               float got = o[l * 20 + which * 4 + i * 2 + j];
               uint32_t gb, wb;
               memcpy(&gb, &got, 4);
               memcpy(&wb, &want, 4);
               expect_u32("mma.f32res", l * 20 + which * 4 + i * 2 + j, gb, wb);
            }
   }
   finish("mma f32 accumulators resident, half-1 unit, eager tail");
}

static void
test_tanh(void)
{
   clear_buffer();
   float *in = (float *)map;
   static const float probes[] = {0.0f, 0.5f, -0.5f, 1.0f, -2.0f, 3.5f, -7.0f, 12.0f, 0.001f, -0.1f, 20.0f, -40.0f};
   for (unsigned i = 0; i < 64; i++)
      in[i] = probes[i % (sizeof(probes) / sizeof(probes[0]))];
   run_kernel("tanh",
              "mul.wide.u32 %rd3, %r0, 4;\nadd.s64 %rd4, %rd1, %rd3;\nld.global.f32 %f0, [%rd4];\n"
              "tanh.approx.f32 %f1, %f0;\ncvt.rn.f16.f32 %rs0, %f0;\ntanh.approx.f16 %rs1, %rs0;\n"
              "cvt.u32.u16 %r2, %rs1;\nmul.wide.u32 %rd5, %r0, 16;\nadd.s64 %rd6, %rd2, %rd5;\n"
              "copysign.f32 %f2, %f0, 0f40490FDB;\ncopysign.f32 %f3, 0fBF800000, %f0;\n"
              "st.global.v4.u32 [%rd6], {%f1, %r2, %f2, %f3};\n",
              64, 1);
   uint32_t *o = out32();
   for (unsigned t = 0; t < 64; t++) {
      float want = tanhf(in[t]);
      float got32;
      memcpy(&got32, &o[t * 4], 4);
      float got16 = h2f(o[t * 4 + 1] & 0xffff);
      uint32_t wb;
      memcpy(&wb, &want, 4);
      if (fabsf(got32 - want) > 2e-3f)
         expect_u32("tanh.f32", t, o[t * 4], wb);
      if (fabsf(got16 - want) > 4e-3f)
         expect_u32("tanh.f16", t, o[t * 4 + 1] & 0xffff, f2h(want));
      float cs1 = copysignf(3.14159274f, in[t]), cs2 = copysignf(in[t], -1.0f);
      uint32_t cb1, cb2;
      memcpy(&cb1, &cs1, 4);
      memcpy(&cb2, &cs2, 4);
      expect_u32("copysign sign", t, o[t * 4 + 2], cb1);
      expect_u32("copysign value", t, o[t * 4 + 3], cb2);
   }
   finish("tanh approximations");
}

static void
test_fp8_cvt(void)
{
   clear_buffer();
   float *in = (float *)map;
   static const float probes[] = {0.0f,         1.0f,          -1.0f,      1.0625f, 1.1875f, 448.0f, 1000.0f,
                                  0.001953125f, 0.0009765625f, -0.015625f, 3.5f,    1e-9f,   7.0f,   0.2f};
   for (unsigned i = 0; i < 256; i++)
      in[i] = probes[i % (sizeof(probes) / sizeof(probes[0]))];
   run_kernel("fp8",
              "and.b32 %r2, %r0, 255;\nshl.b32 %r3, %r2, 8;\nor.b32 %r4, %r2, %r3;\ncvt.u16.u32 %rs0, %r4;\n"
              "cvt.rn.f16x2.e4m3x2 %r5, %rs0;\n"
              "mul.wide.u32 %rd3, %r0, 4;\nadd.s64 %rd4, %rd1, %rd3;\nld.global.f32 %f0, [%rd4];\n"
              "cvt.rn.satfinite.e4m3x2.f32 %rs1, %f0, %f0;\ncvt.u32.u16 %r6, %rs1;\n"
              "cvt.rn.f16x2.f32 %r7, %f0, 0f40000000;\n"
              "mul.wide.u32 %rd5, %r0, 16;\nadd.s64 %rd6, %rd2, %rd5;\n"
              "st.global.v4.u32 [%rd6], {%r5, %r6, %r7, %r0};\n",
              256, 1);
   uint32_t *o = out32();
   for (unsigned t = 0; t < 256; t++) {
      float f = e4m3_to_f(t);
      uint16_t h = f2h(f);
      if (f != f)
         h = 0x7e00 | (t & 0x80 ? 0x8000 : 0);
      uint32_t got = o[t * 4];
      uint32_t want = h | ((uint32_t)h << 16);
      if (f != f) {
         if (((got & 0x7c00) != 0x7c00) || ((got >> 16) & 0x7c00) != 0x7c00)
            expect_u32("e4m3->f16 nan", t, got, want);
      } else {
         expect_u32("e4m3->f16", t, got, want);
      }
      uint8_t e = f_to_e4m3(in[t]);
      expect_u32("f32->e4m3", t, o[t * 4 + 1], e | ((uint32_t)e << 8));
      expect_u32("cvt.f16x2.f32 order", t, o[t * 4 + 2], (uint32_t)f2h(in[t]) << 16 | 0x4000);
   }
   finish("fp8 conversions");
}

static void
test_f16x2(void)
{
   clear_buffer();
   float *in = (float *)map;
   for (unsigned i = 0; i < 128; i++)
      in[i] = (float)((int)(i % 11) - 5) * 0.375f;
   run_kernel("f16x2",
              "mul.wide.u32 %rd3, %r0, 8;\nadd.s64 %rd4, %rd1, %rd3;\nld.global.v2.f32 {%f0, %f1}, [%rd4];\n"
              "cvt.rn.f16x2.f32 %r2, %f0, %f1;\n"
              "fma.rn.f16x2 %r3, %r2, %r2, %r2;\nmul.f16x2 %r4, %r2, %r2;\nadd.f16x2 %r5, %r2, %r2;\n"
              "mov.u32 %r9, 0x3c003c00;\nmax.f16x2 %r6, %r2, %r9;\nabs.f16x2 %r7, %r2;\n"
              "ex2.approx.f16x2 %r8, %r2;\n"
              "mul.wide.u32 %rd5, %r0, 32;\nadd.s64 %rd6, %rd2, %rd5;\n"
              "st.global.v4.u32 [%rd6], {%r2, %r3, %r4, %r5};\nst.global.v4.u32 [%rd6+16], {%r6, %r7, %r8, %r0};\n",
              64, 1);
   uint32_t *o = out32();
   for (unsigned t = 0; t < 64; t++) {
      float x = in[t * 2], y = in[t * 2 + 1];
      _Float16 hx = (_Float16)x, hy = (_Float16)y;
      uint16_t bx = f2h(x), by = f2h(y);
      expect_u32("pack", t, o[t * 8], (uint32_t)bx << 16 | by);
      uint16_t fx = f2h(fmaf((float)hx, (float)hx, (float)hx)), fy = f2h(fmaf((float)hy, (float)hy, (float)hy));
      /* register halves: low = y, high = x */
      expect_u32("fma.f16x2", t, o[t * 8 + 1], (uint32_t)fx << 16 | fy);
      expect_u32("mul.f16x2", t, o[t * 8 + 2], (uint32_t)f2h((float)hx * (float)hx) << 16 | f2h((float)hy * (float)hy));
      expect_u32("add.f16x2", t, o[t * 8 + 3], (uint32_t)f2h((float)hx + (float)hx) << 16 | f2h((float)hy + (float)hy));
      expect_u32("max.f16x2", t, o[t * 8 + 4],
                 (uint32_t)f2h(fmaxf((float)hx, 1.0f)) << 16 | f2h(fmaxf((float)hy, 1.0f)));
      expect_u32("abs.f16x2", t, o[t * 8 + 5], (uint32_t)f2h(fabsf((float)hx)) << 16 | f2h(fabsf((float)hy)));
      uint32_t ex = o[t * 8 + 6];
      float gx = h2f(ex >> 16), gy = h2f(ex & 0xffff);
      float wx = exp2f((float)hx), wy = exp2f((float)hy);
      if (fabsf(gx - wx) > 0.01f * fabsf(wx) + 1e-3f || fabsf(gy - wy) > 0.01f * fabsf(wy) + 1e-3f)
         expect_u32("ex2.f16x2", t, ex, (uint32_t)f2h(wx) << 16 | f2h(wy));
   }
   finish("f16x2 arithmetic");
}

static void
test_atomics(void)
{
   clear_buffer();
   float *o = (float *)out32();
   ((uint32_t *)o)[1] = 0;
   run_kernel("atomics",
              ".shared .align 4 .f32 acc;\n"
              "setp.ne.u32 %p0, %r0, 0;\n@%p0 bra $L1;\nmov.f32 %f0, 0f00000000;\nst.shared.f32 [acc], %f0;\n$L1:\n"
              "bar.sync 0;\nmov.f32 %f1, 0f3F800000;\natom.shared.add.f32 %f2, [acc], %f1;\n"
              "atom.global.add.f32 %f3, [%rd2+4], %f1;\nbar.sync 0;\n"
              "@%p0 bra $L2;\nld.shared.f32 %f4, [acc];\nst.global.f32 [%rd2], %f4;\n$L2:\n"
              "mul.wide.u32 %rd3, %r0, 4;\nadd.s64 %rd4, %rd2, %rd3;\nadd.s64 %rd5, %rd4, 1024;\n"
              "cvt.rn.f32.u32 %f5, %r0;\nst.global.f32 [%rd5], %f5;\n",
              256, 1);
   expect_u32("atom.shared.add.f32", 0, ((uint32_t *)o)[0], 0x43800000u);
   expect_u32("atom.global.add.f32", 1, ((uint32_t *)o)[1], 0x43800000u);
   finish("float atomics");
}

static void
test_alu(void)
{
   clear_buffer();
   run_kernel(
      "alu",
      "mov.u32 %r2, 0x44332211;\nmov.u32 %r3, 0x88776655;\n"
      "prmt.b32 %r4, %r2, %r3, 0x4431;\nprmt.b32 %r5, %r2, %r3, 0xff80;\n"
      "dp2a.lo.u32.u32 %r6, 0x00030002, 0x00000405, 10;\ndp2a.hi.s32.s32 %r7, 0xfffe0002, 0xfe030000, 0;\n"
      "bfi.b32 %r8, 0x44332211, 0x88776655, 8, 16;\nbfe.u32 %r9, 0x44332211, 4, 8;\n"
      "add.rz.f32 %f0, 0f3F800000, 0f33C00000;\nmov.b32 %r10, %f0;\n"
      "add.rn.f32 %f1, 0f3F800000, 0f33C00000;\nmov.b32 %r11, %f1;\n"
      "mul.rz.f32 %f2, 0f3FC00000, 0f3F800001;\nmov.b32 %r12, %f2;\n"
      "cvt.rzi.f32.f32 %f3, 0fC0600000;\nmov.b32 %r13, %f3;\n"
      "cvt.rni.f32.f32 %f4, 0f40200000;\nmov.b32 %r14, %f4;\n"
      "cvt.rzi.ftz.u32.f32 %r15, 0f40B00000;\ncvt.rn.f32.u32 %f5, 7;\nmov.b32 %r16, %f5;\n"
      "mov.u32 %r17, 0x3c004000;\nmov.u32 %r18, 0x40003c00;\nset.gt.u32.f16x2 %r19, %r17, %r18;\n"
      "set.equ.u32.f16x2 %r20, %r17, %r17;\n"
      "cvt.rn.f16.f32 %rs0, 0f3F800000;\ncvt.f32.f16 %f6, %rs0;\nmov.b32 %r21, %f6;\n"
      "cvt.rn.f16.s32 %rs1, 3;\ncvt.u32.u16 %r22, %rs1;\n"
      "mov.b32 %r23, 0x3c003c00;\nfma.rn.f16x2 %r24, %r17, %r23, %r23;\n"
      "cvt.ftz.sat.f32.f32 %f7, 0f40000000;\nmov.b32 %r25, %f7;\n"
      "lg2.approx.f32 %f8, 0f41000000;\nmov.b32 %r26, %f8;\n"
      "rcp.approx.ftz.f32 %f9, 0f40800000;\nmov.b32 %r27, %f9;\n"
      "rsqrt.approx.f32 %f10, 0f41800000;\nmov.b32 %r28, %f10;\n"
      "st.global.v4.u32 [%rd2], {%r4, %r5, %r6, %r7};\nst.global.v4.u32 [%rd2+16], {%r8, %r9, %r10, %r11};\n"
      "st.global.v4.u32 [%rd2+32], {%r12, %r13, %r14, %r15};\nst.global.v4.u32 [%rd2+48], {%r16, %r19, %r20, %r21};\n"
      "st.global.v4.u32 [%rd2+64], {%r22, %r24, %r25, %r26};\nst.global.v4.u32 [%rd2+80], {%r27, %r28, %r0, %r0};\n",
      1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {0x55554422u, 0xffff0011u, 10u + 2 * 5 + 3 * 4, (uint32_t)(2 * 3 + 4), 0x88221155u,
                      0x21u,       0x3f800000u, 0x3f800001u,         0x3fc00001u,           0xc0400000u,
                      0x40000000u, 5u,          0x40e00000u,         0x0000ffffu,           0xffffffffu,
                      0x3f800000u, 0x4200u,     0x40004200u,         0x3f800000u,           0x40400000u,
                      0x3e800000u, 0x3e800000u};
   const char *names[] = {"prmt",        "prmt.sign",     "dp2a.lo",       "dp2a.hi",
                          "bfi",         "bfe",           "add.rz",        "add.rn",
                          "mul.rz",      "cvt.rzi",       "cvt.rni",       "cvt.rzi.u32",
                          "cvt.f32.u32", "set.gt.f16x2",  "set.equ.f16x2", "cvt.f16.f32/f32.f16",
                          "cvt.f16.s32", "fma.f16x2 imm", "cvt.sat",       "lg2",
                          "rcp",         "rsqrt"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
      if (i >= 19) {
         float g, w;
         memcpy(&g, &o[i], 4);
         memcpy(&w, &want[i], 4);
         if (fabsf(g - w) > 1e-3f * fabsf(w))
            expect_u32(names[i], i, o[i], want[i]);
      } else {
         expect_u32(names[i], i, o[i], want[i]);
      }
   }
   finish("scalar ALU");
}

static void
test_swin_ops(void)
{
   clear_buffer();
   uint16_t *in16 = (uint16_t *)map;
   for (unsigned i = 0; i < 8; i++)
      in16[i] = 0x1111 * (i + 1);
   module_prefix = ".shared .align 16 .b8 smem[256];\n";
   param_decl = ".param .align 8 .b8 p0[8]";
   char body[8192] = "";
   strcat(
      body,
      "ld.param.u8 %rs10, [p0+3];\ncvt.u32.u16 %r10, %rs10;\n"
      "ld.param.v2.u16 {%rs11, %rs12}, [p0+2];\ncvt.u32.u16 %r11, %rs11;\ncvt.u32.u16 %r12, %rs12;\n"
      "ld.param.v4.u8 {%rs13, %rs14, %rs15, %rs16}, [p0+4];\ncvt.u32.u16 %r13, %rs13;\ncvt.u32.u16 %r14, %rs16;\n"
      "mov.b16 %rs20, 0x7fff;\nsub.s16 %rs21, %rs20, -2;\ncvt.u32.u16 %r15, %rs21;\n"
      "mul.lo.s16 %rs22, %rs20, 3;\ncvt.u32.u16 %r16, %rs22;\n"
      "shl.b16 %rs24, %rs20, 4;\ncvt.u32.u16 %r17, %rs24;\n"
      "mov.b16 %rs25, 0xffff;\nmul.wide.u16 %r18, %rs25, %rs25;\n"
      "setp.eq.s16 %p1, %rs20, %rs20;\nselp.u32 %r19, 1, 0, %p1;\n"
      "abs.s32 %r20, -5;\nmov.u32 %r21, 0x80000000;\nabs.s32 %r22, %r21;\n"
      "mul.hi.s32 %r23, -3, 7;\nmov.u32 %r24, 0x40000000;\nmul.hi.s32 %r25, %r24, 4;\n"
      "div.approx.ftz.f32 %f1, 0f3F800000, 0f40800000;\nmov.b32 %r26, %f1;\n"
      "selp.f32 %f2, 0f3F800000, 0f40000000, %p1;\nmov.b32 %r27, %f2;\n"
      "mov.b32 %f3, 0x7fc00000;\nsetp.leu.ftz.f32 %p2, %f3, 0f3F800000;\nselp.u32 %r28, 1, 0, %p2;\n"
      "setp.geu.ftz.f32 %p3, 0f3F800000, %f3;\nselp.u32 %r29, 1, 0, %p3;\n"
      "setp.lt.ftz.f32 %p4, %f3, 0f3F800000;\nselp.u32 %r30, 1, 0, %p4;\n"
      "mov.b32 %r31, 0xC0004200;\ncvt.rn.satfinite.relu.e4m3x2.f16x2 %rs26, %r31;\ncvt.u32.u16 %r32, %rs26;\n"
      "cvt.rn.satfinite.e4m3x2.f16x2 %rs27, %r31;\ncvt.u32.u16 %r33, %rs27;\n"
      "mov.f64 %fd1, 0d3FE1CC0000000000;\ncvt.rn.f16.f64 %rs28, %fd1;\ncvt.u32.u16 %r34, %rs28;\n"
      "mov.b64 %rd10, 0x123456789abcdef0;\nshr.u64 %rd11, %rd10, 36;\ncvt.u32.u64 %r35, %rd11;\n"
      "and.b64 %rd12, %rd10, 0xff00ff00ff00ff00;\nshr.u64 %rd13, %rd12, 32;\ncvt.u32.u64 %r36, %rd13;\n"
      "setp.eq.s64 %p5, %rd10, %rd10;\nselp.u32 %r37, 1, 0, %p5;\n"
      "ld.global.v2.u16 {%rs30, %rs31}, [%rd1+4];\ncvt.u32.u16 %r38, %rs30;\ncvt.u32.u16 %r39, %rs31;\n"
      "mov.b16 %rs32, 0xaaaa;\nmov.b16 %rs33, 0xbbbb;\nmov.b16 %rs34, 0xcccc;\nmov.b16 %rs35, 0xdddd;\n"
      "st.global.v4.u16 [%rd2+256], {%rs32, %rs33, %rs34, %rs35};\n"
      "mul.wide.u32 %rd14, %r1, 8;\n"
      "cvt.u16.u32 %rs36, %r1;\nadd.s16 %rs37, %rs36, 100;\n"
      "st.shared.v4.u16 [smem], {%rs32, %rs33, %rs34, %rs35};\n"
      "bar.sync 0;\n"
      "ld.shared.v4.u16 {%rs40, %rs41, %rs42, %rs43}, [smem];\ncvt.u32.u16 %r40, %rs40;\ncvt.u32.u16 %r41, %rs43;\n"
      "mov.u32 %r50, 0xfffff01f;\nshfl.sync.down.b32 %r51, %r1, 8, %r50, 0xffffffff;\n"
      "mov.u32 %r52, 0x1000;\nshfl.sync.up.b32 %r53, %r1, 4, %r52, 0xffffffff;\n"
      "mov.u32 %r54, 0x101f;\nshfl.sync.idx.b32 %r55, %r1, 3, %r54, 0xffffffff;\n"
      "mov.u32 %r56, 0xffffe41f;\nshfl.sync.bfly.b32 %r57, %r1, 1, %r56, 0xffffffff;\n"
      "mov.u32 %r58, 0xfffffe1f;\nshfl.sync.down.b32 %r59, %r1, 1, %r58, 0xffffffff;\n"
      "mul.wide.u32 %rd15, %r1, 32;\nadd.s64 %rd16, %rd2, %rd15;\nadd.s64 %rd17, %rd16, 512;\n"
      "st.global.v4.u32 [%rd17], {%r51, %r53, %r55, %r57};\nst.global.v4.u32 [%rd17+16], {%r59, %r1, %r1, %r1};\n"
      "st.global.v4.u32 [%rd2], {%r10, %r11, %r12, %r13};\nst.global.v4.u32 [%rd2+16], {%r14, %r15, %r16, %r17};\n"
      "st.global.v4.u32 [%rd2+32], {%r18, %r19, %r20, %r22};\nst.global.v4.u32 [%rd2+48], {%r23, %r25, %r26, %r27};\n"
      "st.global.v4.u32 [%rd2+64], {%r28, %r29, %r30, %r32};\nst.global.v4.u32 [%rd2+80], {%r33, %r34, %r35, %r36};\n"
      "st.global.v4.u32 [%rd2+96], {%r37, %r38, %r39, %r40};\nst.global.v4.u32 [%rd2+112], {%r41, %r0, %r0, %r0};\n"
      "mov.pred %p7, 0;\nmov.pred %p8, 1;\nxor.pred %p9, %p1, %p7;\nxor.pred %p10, %p1, %p8;\nand.b32 %r63, %r1, 1;\n"
      "setp.eq.b32 %p11, %r63, 1;\nselp.u32 %r64, 1, 0, %p9;\nselp.u32 %r65, 1, 0, %p10;\nselp.u32 %r66, 1, 0, %p11;\n"
      "or.b32 %r67, %r64, %r65;\nshl.b32 %r68, %r65, 1;\nor.b32 %r67, %r67, %r68;\nshl.b32 %r69, %r66, 2;\nor.b32 "
      "%r67, %r67, %r69;\n"
      "activemask.b32 %r60;\nld.relaxed.gpu.global.L1::no_allocate.u32 %r61, [%rd1];\n"
      "setp.lt.u32 %p6, %r1, 20;\n@%p6 activemask.b32 %r62;\n@!%p6 mov.u32 %r62, 0;\n"
      "st.global.v4.u32 [%rd2+128], {%r60, %r61, %r0, %r0};\n"
      "mul.wide.u32 %rd18, %r1, 4;\nadd.s64 %rd19, %rd2, %rd18;\nst.global.u32 [%rd19+2048], %r62;\n"
      "st.global.u32 [%rd19+4096], %r67;\n");
   run_kernel("swinops", body, 32, 1);
   uint32_t *o = out32();
   uint64_t va = buffer_va;
   uint32_t want[] = {(uint32_t)((va >> 24) & 0xff),
                      (uint32_t)((va >> 16) & 0xffff),
                      (uint32_t)((va >> 32) & 0xffff),
                      (uint32_t)((va >> 32) & 0xff),
                      (uint32_t)((va >> 56) & 0xff),
                      0x8001u,
                      0x7ffdu,
                      0xfff0u,
                      0xfffe0001u,
                      1u,
                      5u,
                      0x80000000u,
                      0xffffffffu,
                      1u,
                      0x3e800000u,
                      0x3f800000u,
                      1u,
                      1u,
                      0u,
                      0x0044u,
                      0xc044u,
                      (uint32_t)f2h((float)0.5561523437500000),
                      0x1234567u,
                      0x12005600u,
                      1u,
                      0x3333u,
                      0x4444u,
                      0xaaaau,
                      0xddddu};
   const char *names[] = {"ld.param.u8",
                          "ld.param.v2.u16 lo",
                          "ld.param.v2.u16 hi",
                          "ld.param.v4.u8 b0",
                          "ld.param.v4.u8 b3",
                          "sub.s16",
                          "mul.lo.s16",
                          "shl.b16",
                          "mul.wide.u16",
                          "setp.eq.s16",
                          "abs.s32",
                          "abs.s32 min",
                          "mul.hi.s32 neg",
                          "mul.hi.s32",
                          "div.approx",
                          "selp.f32",
                          "setp.leu nan",
                          "setp.geu nan",
                          "setp.lt nan",
                          "cvt.e4m3x2.relu",
                          "cvt.e4m3x2",
                          "cvt.f16.f64",
                          "shr.u64",
                          "and.b64",
                          "setp.eq.s64",
                          "ld.global.v2.u16 a",
                          "ld.global.v2.u16 b",
                          "ld.shared.v4.u16 a",
                          "ld.shared.v4.u16 d"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
      if (i == 14) {
         float g, w;
         memcpy(&g, &o[i], 4);
         memcpy(&w, &want[i], 4);
         if (fabsf(g - w) > 1e-3f * fabsf(w))
            expect_u32(names[i], i, o[i], want[i]);
      } else {
         expect_u32(names[i], i, o[i], want[i]);
      }
   }
   expect_u32("activemask", 0, o[32], 0xffffffffu);
   expect_u32("ld.relaxed.gpu.global.L1::no_allocate", 0, o[33], 0x22221111u);
   expect_u32("activemask predicated", 0, o[512], 0x000fffffu);
   expect_u32("activemask predicated", 19, o[512 + 19], 0x000fffffu);
   expect_u32("activemask predicated", 25, o[512 + 25], 0u);
   expect_u32("pred immediates and xor", 0, o[1024], 1u);
   expect_u32("pred immediates and xor", 1, o[1024 + 1], 5u);
   uint16_t *o16 = (uint16_t *)(map + OUT_OFF + 256);
   expect_u32("st.global.v4.u16", 0, o16[0] | (o16[3] << 16), 0xddddaaaau);
   for (unsigned l = 0; l < 32; l++) {
      uint32_t *r = (uint32_t *)(map + OUT_OFF + 512 + l * 32);
      unsigned seg16 = l & 0x10;
      uint32_t down8 = (l + 8) <= (seg16 | 0xf) ? l + 8 : l;
      uint32_t up4 = (int)l - 4 >= (int)seg16 ? l - 4 : l;
      uint32_t idx3 = seg16 | 3;
      uint32_t bfly1 = l ^ 1;
      uint32_t down1 = (l + 1) <= ((l & 0x1e) | 1) ? l + 1 : l;
      expect_u32("shfl.down w16", l, r[0], down8);
      expect_u32("shfl.up w16", l, r[1], up4);
      expect_u32("shfl.idx w16", l, r[2], idx3);
      expect_u32("shfl.bfly w4", l, r[3], bfly1);
      expect_u32("shfl.down w2", l, r[4], down1);
   }
   finish("swin scalar/shuffle ops");
}

static void
test_f16_scalar(void)
{
   clear_buffer();
   char body[8192] = "";
   strcat(
      body,
      "mov.b16 %rs1, 0x3E00;\nmov.b16 %rs2, 0x4000;\nmov.b16 %rs3, 0x3C00;\n"
      "{mul.f16 %rs10, %rs1, %rs2;}\n{add.f16 %rs11, %rs1, %rs2;}\n{sub.f16 %rs12, %rs1, %rs2;}\n"
      "{fma.rn.f16 %rs13, %rs1, %rs2, %rs3;}\n{max.f16 %rs14, %rs1, %rs2;}\n{min.f16 %rs15, %rs1, %rs2;}\n"
      "{neg.f16 %rs16, %rs1;}\n{abs.f16 %rs17, %rs16;}\n"
      "cvt.u32.u16 %r10, %rs10;\ncvt.u32.u16 %r11, %rs11;\ncvt.u32.u16 %r12, %rs12;\ncvt.u32.u16 %r13, %rs13;\n"
      "cvt.u32.u16 %r14, %rs14;\ncvt.u32.u16 %r15, %rs15;\ncvt.u32.u16 %r16, %rs16;\ncvt.u32.u16 %r17, %rs17;\n"
      "mov.b32 %r20, {%rs1, %rs2};\nmov.b32 %r21, 0x38004000;\nmov.b32 %r22, 0x3C003C00;\n"
      "{mul.f16x2 %r23, %r20, %r21;}\n{add.f16x2 %r24, %r20, %r21;}\n{sub.f16x2 %r25, %r20, %r21;}\n"
      "{fma.rn.f16x2 %r26, %r20, %r21, %r22;}\n{max.f16x2 %r27, %r20, %r21;}\n{min.f16x2 %r28, %r20, %r21;}\n"
      "{neg.f16x2 %r29, %r20;}\n{abs.f16x2 %r30, %r29;}\n"
      "mov.b32 {%rs20, %rs21}, %r20;\ncvt.u32.u16 %r31, %rs20;\ncvt.u32.u16 %r32, %rs21;\n"
      "mov.f64 %fd1, 0d3F20000000000000;\n{ cvt.rn.f16.f64 %rs30, %fd1;}\ncvt.u32.u16 %r33, %rs30;\n"
      "mov.f64 %fd2, 0dBFE1CC0000000000;\n{ cvt.rn.f16.f64 %rs31, %fd2;}\ncvt.u32.u16 %r34, %rs31;\n"
      "mov.f64 %fd3, 0d3FF0000000000000;\n{ cvt.rn.f16.f64 %rs32, %fd3;}\ncvt.u32.u16 %r35, %rs32;\n"
      "mov.f64 %fd4, 0d3F10000000000000;\n{ cvt.rn.f16.f64 %rs33, %fd4;}\ncvt.u32.u16 %r36, %rs33;\n"
      "mov.f64 %fd5, 0d3EE0000000000000;\n{ cvt.rn.f16.f64 %rs34, %fd5;}\ncvt.u32.u16 %r37, %rs34;\n"
      "mov.f64 %fd6, 0d40D0000000000000;\n{ cvt.rn.f16.f64 %rs35, %fd6;}\ncvt.u32.u16 %r38, %rs35;\n"
      "mov.f64 %fd7, 0d4100000000000000;\n{ cvt.rn.f16.f64 %rs36, %fd7;}\ncvt.u32.u16 %r39, %rs36;\n"
      "{ cvt.rn.f16.f32 %rs37, 0f477FF000;}\ncvt.u32.u16 %r40, %rs37;\n"
      "{ cvt.rn.f16.f32 %rs38, 0f33800000;}\ncvt.u32.u16 %r41, %rs38;\n"
      "{ cvt.rn.f16.f32 %rs39, 0fBF9E0000;}\ncvt.u32.u16 %r42, %rs39;\n"
      "{ cvt.f32.f16 %f1, %rs1;}\nmov.b32 %r43, %f1;\n"
      "mov.b16 %rs40, 0x0080;\n{ cvt.f32.f16 %f2, %rs40;}\nmov.b32 %r44, %f2;\n"
      "{mul.f16 %rs41, %rs40, %rs2;}\ncvt.u32.u16 %r45, %rs41;\n"
      "mov.b16 %rs42, 0x7BFF;\n{add.f16 %rs43, %rs42, %rs42;}\ncvt.u32.u16 %r46, %rs43;\n"
      "mov.b32 %r47, 0x7BFF7BFF;\n{mul.f16x2 %r48, %r47, %r21;}\n"
      "mov.b32 %r49, 0xC000BE00;\n{fma.rn.f16x2.relu %r50, %r49, %r22, %r22;}\n{add.f16x2.relu %r51, %r49, %r22;}\n"
      "{mul.f16x2.relu %r52, %r49, %r22;}\n{fma.rn.relu.f16 %rs44, %rs1, %rs3, %rs3;}\ncvt.u32.u16 %r53, %rs44;\n"
      "mov.b16 %rs45, 0xBE00;\n{fma.rn.relu.f16 %rs46, %rs45, %rs3, %rs3;}\ncvt.u32.u16 %r54, %rs46;\n"
      "st.global.v4.u32 [%rd2], {%r10, %r11, %r12, %r13};\nst.global.v4.u32 [%rd2+16], {%r14, %r15, %r16, %r17};\n"
      "st.global.v4.u32 [%rd2+32], {%r23, %r24, %r25, %r26};\nst.global.v4.u32 [%rd2+48], {%r27, %r28, %r29, %r30};\n"
      "st.global.v4.u32 [%rd2+64], {%r31, %r32, %r33, %r34};\nst.global.v4.u32 [%rd2+80], {%r35, %r36, %r37, %r38};\n"
      "st.global.v4.u32 [%rd2+96], {%r39, %r40, %r41, %r42};\nst.global.v4.u32 [%rd2+112], {%r43, %r44, %r45, %r46};\n"
      "st.global.v4.u32 [%rd2+128], {%r48, %r50, %r51, %r52};\nst.global.v4.u32 [%rd2+144], {%r53, %r54, %r0, %r0};\n");
   run_kernel("f16scalar", body, 1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {0x4200u,     0x4300u,     0xB800u,     0x4400u,     0x4000u,     0x3E00u,     0xBE00u,
                      0x3E00u,     0x3C004200u, 0x41004300u, 0x3E00B800u, 0x40004400u, 0x40004000u, 0x38003E00u,
                      0xC000BE00u, 0x40003E00u, 0x3E00u,     0x4000u,     0x0800u,     0xB873u,     0x3C00u,
                      0x0400u,     0x0080u,     0x7400u,     0x7C00u,     0x7C00u,     0x0001u,     0xBCF0u,
                      0x3FC00000u, 0x37000000u, 0x0100u,     0x7C00u,     0x77FF7C00u, 0x00000000u, 0x00000000u,
                      0x00000000u, 0x4100u,     0x0000u};
   const char *names[] = {"mul.f16",
                          "add.f16",
                          "sub.f16",
                          "fma.rn.f16",
                          "max.f16",
                          "min.f16",
                          "neg.f16",
                          "abs.f16",
                          "mul.f16x2",
                          "add.f16x2",
                          "sub.f16x2",
                          "fma.rn.f16x2",
                          "max.f16x2",
                          "min.f16x2",
                          "neg.f16x2",
                          "abs.f16x2",
                          "unpack lo",
                          "unpack hi",
                          "cvt.f16.f64 2^-13",
                          "cvt.f16.f64 -0.556",
                          "cvt.f16.f64 1.0",
                          "cvt.f16.f64 2^-14",
                          "cvt.f16.f64 2^-17",
                          "cvt.f16.f64 16384",
                          "cvt.f16.f64 131072 inf",
                          "cvt.f16.f32 65520 inf",
                          "cvt.f16.f32 2^-24 denorm",
                          "cvt.f16.f32 -1.234",
                          "cvt.f32.f16 1.5",
                          "cvt.f32.f16 denorm",
                          "mul.f16 denorm*2",
                          "add.f16 overflow",
                          "mul.f16x2 overflow",
                          "fma.f16x2.relu neg",
                          "add.f16x2.relu neg",
                          "mul.f16x2.relu neg",
                          "fma.relu.f16 pos",
                          "fma.relu.f16 neg"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++)
      expect_u32(names[i], i, o[i], want[i]);
   finish("f16 scalar and packed ops");
}

static void
test_inline_blocks(void)
{
   clear_buffer();
   char body[8192] = "";
   strcat(
      body,
      "mov.f32 %f1, 0f3C8CCB50;\n"
      "{.reg .f16 low;\ncvt.rn.f16.f32 low, %f1;\nmov.b32 %r10, {low,low};}\n"
      "mov.f32 %f2, 0f40000000;\n"
      "{.reg .f16 low;\ncvt.rn.f16.f32 low, %f2;\nmov.b32 %r11, {low,low};}\n"
      "mov.b32 %r12, 0x44004400;\n"
      "{.reg.b16 hl, hu; \n.reg.b32 fl, fu; \nmov.b32 {hl, hu}, %r12; \ncvt.f32.f16 fl, hl; \ncvt.f32.f16 fu, hu; \n"
      "rsqrt.approx.ftz.f32 fl, fl; \nrsqrt.approx.ftz.f32 fu, fu; \ncvt.rn.f16.f32 hl, fl; \ncvt.rn.f16.f32 hu, fu; \n"
      "mov.b32 %r13, {hl, hu}; \n}\n"
      "mov.b32 %r14, 0x40003E00;\n"
      "{.reg .f16 low,high;\nmov.b32 {low,high}, %r14;\nmov.b16 %rs1, low;}\n"
      "{.reg .f16 low,high;\nmov.b32 {low,high}, %r14;\nmov.b16 %rs2, high;}\n"
      "cvt.u32.u16 %r15, %rs1;\ncvt.u32.u16 %r16, %rs2;\n"
      "{add.f16 %rs3,%rs1,%rs2;\n}\ncvt.u32.u16 %r17, %rs3;\n"
      "mov.b32 %r18, 0x3C003C00;\n"
      "{.reg .f16 low;\ncvt.rn.f16.f32 low, %f2;\nmov.b32 %r19, {low,low};}\n"
      "{fma.rn.f16x2 %r20,%r18,%r19,%r19;\n}\n"
      "mov.u32 %r21, 5;\nsetp.eq.s32 %p1, %r21, 5;\n"
      "@%p1 bra $L__T1;\nmov.u32 %r22, 1;\nbra.uni $L__T2;\n$L__T1:\n"
      "{.reg .f16 low;\ncvt.rn.f16.f32 low, %f1;\nmov.b32 %r22, {low,low};}\n$L__T2:\n"
      "st.global.v4.u32 [%rd2], {%r10, %r11, %r12, %r13};\nst.global.v4.u32 [%rd2+16], {%r15, %r16, %r17, %r20};\n"
      "st.global.v4.u32 [%rd2+32], {%r22, %r0, %r0, %r0};\n");
   run_kernel("inlineblocks", body, 1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {0x24662466u, 0x40004000u, 0x44004400u, 0x38003800u, 0x3E00u,
                      0x4000u,     0x4300u,     0x44004400u, 0x24662466u};
   const char *names[] = {"scoped low #1",     "scoped low #2",  "src",
                          "hl/hu rsqrt block", "low of pair",    "high of pair",
                          "add.f16 of pair",   "fma via scoped", "scoped after branch"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++)
      expect_u32(names[i], i, o[i], want[i]);
   finish("inline asm register blocks");
}

static void
test_shared_arrays(void)
{
   clear_buffer();
   char body[4096] = "";
   strcat(
      body,
      ".shared .align 8 .b8 noise[800];\n.shared .align 16 .b8 tensor[3200];\n"
      "mov.u32 %r10, tensor;\nshl.b32 %r11, %r1, 4;\nadd.s32 %r12, %r10, %r11;\n"
      "add.s32 %r13, %r1, 0x100;\nadd.s32 %r14, %r1, 0x200;\nadd.s32 %r15, %r1, 0x300;\nadd.s32 %r16, %r1, 0x400;\n"
      "st.shared.v4.u32 [%r12], {%r13, %r14, %r15, %r16};\n"
      "add.s32 %r17, %r1, 0x500;\nadd.s32 %r18, %r1, 0x600;\nadd.s32 %r19, %r1, 0x700;\nadd.s32 %r20, %r1, 0x800;\n"
      "st.shared.v4.u32 [%r12+1600], {%r17, %r18, %r19, %r20};\n"
      "mov.u32 %r21, noise;\nshl.b32 %r22, %r1, 3;\nadd.s32 %r23, %r21, %r22;\n"
      "cvt.u16.u32 %rs1, %r1;\nmov.b16 %rs2, 0x1111;\nmov.b16 %rs3, 0x2222;\nmov.b16 %rs4, 0x3333;\n"
      "st.shared.v4.u16 [%r23], {%rs1, %rs2, %rs3, %rs4};\n"
      "bar.sync 0;\n"
      "xor.b32 %r24, %r1, 5;\nshl.b32 %r25, %r24, 4;\nadd.s32 %r26, %r10, %r25;\n"
      "ld.shared.u32 %r27, [%r26];\nld.shared.u32 %r28, [%r26+4];\nld.shared.u32 %r29, [%r26+1600];\nld.shared.u32 "
      "%r30, [%r26+1612];\n"
      "shl.b32 %r31, %r24, 3;\nadd.s32 %r32, %r21, %r31;\nld.shared.v4.u16 {%rs5, %rs6, %rs7, %rs8}, [%r32];\n"
      "cvt.u32.u16 %r33, %rs5;\ncvt.u32.u16 %r34, %rs8;\n"
      "mul.wide.u32 %rd3, %r1, 32;\nadd.s64 %rd4, %rd2, %rd3;\n"
      "st.global.v4.u32 [%rd4], {%r27, %r28, %r29, %r30};\nst.global.v4.u32 [%rd4+16], {%r33, %r34, %r10, %r21};\n");
   run_kernel("sharedarrays", body, 32, 1);
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned src = l ^ 5;
      expect_u32("tensor[0]", l, o[l * 8 + 0], src + 0x100);
      expect_u32("tensor[1]", l, o[l * 8 + 1], src + 0x200);
      expect_u32("tensor+1600[0]", l, o[l * 8 + 2], src + 0x500);
      expect_u32("tensor+1600[3]", l, o[l * 8 + 3], src + 0x800);
      expect_u32("noise lane", l, o[l * 8 + 4], src);
      expect_u32("noise w", l, o[l * 8 + 5], 0x3333);
   }
   finish("two shared arrays in entry");
}

static void
test_inf_compare(void)
{
   clear_buffer();
   char body[4096] = "";
   strcat(body,
          "mov.f32 %f1, 0f3DEC7FD8;\n"
          "abs.ftz.f32 %f2, %f1;\nsetp.le.ftz.f32 %p1, %f2, 0f7F800000;\nselp.u32 %r10, 1, 0, %p1;\n"
          "setp.gt.ftz.f32 %p2, %f1, 0f45800000;\nselp.f32 %f3, 0f45800000, %f1, %p2;\nmov.b32 %r11, %f3;\n"
          "selp.f32 %f4, %f3, 0f00000000, %p1;\nmov.b32 %r12, %f4;\n"
          "setp.le.f32 %p3, %f2, 0f7F800000;\nselp.u32 %r13, 1, 0, %p3;\n"
          "mov.f32 %f5, 0f7F800000;\nsetp.le.ftz.f32 %p4, %f2, %f5;\nselp.u32 %r14, 1, 0, %p4;\n"
          "setp.ge.ftz.f32 %p5, %f5, %f2;\nselp.u32 %r15, 1, 0, %p5;\n"
          "setp.lt.ftz.f32 %p6, %f2, 0f7F800000;\nselp.u32 %r16, 1, 0, %p6;\n"
          "setp.le.ftz.f32 %p7, %f2, 0f7F7FFFFF;\nselp.u32 %r17, 1, 0, %p7;\n"
          "mov.b32 %r18, %f5;\n"
          "st.global.v4.u32 [%rd2], {%r10, %r11, %r12, %r13};\nst.global.v4.u32 [%rd2+16], {%r14, %r15, %r16, %r17};\n"
          "st.global.v4.u32 [%rd2+32], {%r18, %r0, %r0, %r0};\n");
   run_kernel("infcmp", body, 1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {1u, 0x3DEC7FD8u, 0x3DEC7FD8u, 1u, 1u, 1u, 1u, 1u, 0x7F800000u};
   const char *names[] = {"le +inf imm ftz", "min 4096",          "selp keep",
                          "le +inf imm",     "le +inf reg ftz",   "ge inf reg",
                          "lt +inf imm ftz", "le fltmax imm ftz", "inf constant bits"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++)
      expect_u32(names[i], i, o[i], want[i]);
   finish("compare against +inf");
}

static void
test_warp_shared_noblock(void)
{
   clear_buffer();
   char body[8192] = "";
   strcat(
      body,
      ".shared .align 16 .b8 smem[4096];\n"
      "mov.u32 %r10, smem;\nadd.s32 %r11, %r10, 256;\nshl.b32 %r12, %r1, 2;\nadd.s32 %r13, %r11, %r12;\n"
      "and.b32 %r14, %r1, 3;\nsetp.ne.u32 %p1, %r14, 0;\n"
      "add.s32 %r15, %r1, 0x1000;\nadd.s32 %r16, %r1, 0x2000;\n"
      "cvt.u16.u32 %rs1, %r1;\nadd.s16 %rs2, %rs1, 0x300;\nadd.s16 %rs3, %rs1, 0x400;\n"
      "@%p1 bra $L__S1;\n"
      "st.shared.u32 [%r13+-128], %r15;\nst.shared.u32 [%r13+512], %r16;\nst.shared.v2.u16 [%r13+1024], {%rs2, %rs3};\n"
      "$L__S1:\n"
      "and.b32 %r17, %r1, 1;\nsetp.ne.u32 %p2, %r17, 1;\n@%p2 bra $L__S2;\n"
      "st.shared.v2.u16 [%r13+1536], {%rs3, %rs2};\n"
      "$L__S2:\n"
      "and.b32 %r18, %r1, 0xfffffffc;\nshl.b32 %r19, %r18, 2;\nadd.s32 %r20, %r11, %r19;\n"
      "ld.shared.v2.u16 {%rs10, %rs11}, [%r20+-128];\nld.shared.u32 %r21, [%r20+512];\nld.shared.u32 %r22, "
      "[%r20+1024];\n"
      "or.b32 %r23, %r18, 1;\nshl.b32 %r24, %r23, 2;\nadd.s32 %r25, %r11, %r24;\nld.shared.v2.u16 {%rs12, %rs13}, "
      "[%r25+1536];\n"
      "cvt.u32.u16 %r26, %rs10;\ncvt.u32.u16 %r27, %rs11;\ncvt.u32.u16 %r28, %rs12;\ncvt.u32.u16 %r29, %rs13;\n"
      "mul.wide.u32 %rd3, %r1, 32;\nadd.s64 %rd4, %rd2, %rd3;\n"
      "st.global.v4.u32 [%rd4], {%r26, %r27, %r21, %r22};\nst.global.v4.u32 [%rd4+16], {%r28, %r29, %r0, %r0};\n");
   run_kernel("warpshared", body, 32, 1);
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned base = l & ~3u;
      expect_u32("u32 store, v2.u16 load lo", l, o[l * 8 + 0], (base + 0x1000) & 0xffff);
      expect_u32("u32 store, v2.u16 load hi", l, o[l * 8 + 1], (base + 0x1000) >> 16);
      expect_u32("u32 store, u32 load", l, o[l * 8 + 2], base + 0x2000);
      expect_u32("v2.u16 store, u32 load", l, o[l * 8 + 3], ((base + 0x400) << 16) | (base + 0x300));
      expect_u32("odd lane v2.u16 a", l, o[l * 8 + 4], base + 1 + 0x400);
      expect_u32("odd lane v2.u16 b", l, o[l * 8 + 5], base + 1 + 0x300);
   }
   finish("warp-synchronous shared memory without barrier");
}

static void
test_shared_negative_offsets(void)
{
   clear_buffer();
   char body[8192] = "";
   strcat(
      body,
      ".shared .align 16 .b8 smem[3200];\n"
      "mov.u32 %r10, smem;\n"
      "and.b32 %r11, %r1, 7;\nshr.u32 %r12, %r1, 3;\n"
      "mad.lo.s32 %r13, %r12, 80, %r10;\nshl.b32 %r14, %r11, 3;\nadd.s32 %r15, %r13, %r14;\nadd.s32 %r15, %r15, 320;\n"
      "cvt.u16.u32 %rs1, %r1;\nadd.s16 %rs2, %rs1, 0x500;\nadd.s16 %rs3, %rs1, 0x600;\n"
      "add.s32 %r16, %r1, 0x7000;\n"
      "st.shared.v2.u16 [%r15+-176], {%rs2, %rs3};\n"
      "st.shared.u32 [%r15+-172], %r16;\n"
      "st.shared.v2.u16 [%r15+1424], {%rs3, %rs2};\n"
      "ld.shared.v2.u16 {%rs10, %rs11}, [%r15+-176];\nld.shared.u32 %r20, [%r15+-172];\nld.shared.u32 %r21, "
      "[%r15+1424];\n"
      "xor.b32 %r22, %r1, 1;\nand.b32 %r23, %r22, 7;\nshr.u32 %r24, %r22, 3;\nmad.lo.s32 %r25, %r24, 80, "
      "%r10;\nshl.b32 %r26, %r23, 3;\n"
      "add.s32 %r27, %r25, %r26;\nadd.s32 %r27, %r27, 320;\nld.shared.u32 %r28, [%r27+-176];\nld.shared.u32 %r29, "
      "[%r27+-172];\n"
      "cvt.u32.u16 %r30, %rs10;\ncvt.u32.u16 %r31, %rs11;\n"
      "mul.wide.u32 %rd3, %r1, 32;\nadd.s64 %rd4, %rd2, %rd3;\n"
      "st.global.v4.u32 [%rd4], {%r30, %r31, %r20, %r21};\nst.global.v4.u32 [%rd4+16], {%r28, %r29, %r0, %r0};\n");
   run_kernel("sharedneg", body, 32, 1);
   uint32_t *o = out32();
   for (unsigned l = 0; l < 32; l++) {
      unsigned n = l ^ 1;
      expect_u32("v2.u16 neg offset lo", l, o[l * 8 + 0], (l + 0x500) & 0xffff);
      expect_u32("v2.u16 neg offset hi", l, o[l * 8 + 1], (l + 0x600) & 0xffff);
      expect_u32("u32 neg offset", l, o[l * 8 + 2], l + 0x7000);
      expect_u32("v2.u16 pos offset", l, o[l * 8 + 3], ((l + 0x500) << 16) | (l + 0x600));
      expect_u32("neighbour v2.u16 as u32", l, o[l * 8 + 4], ((n + 0x600) << 16) | (n + 0x500));
      expect_u32("neighbour u32", l, o[l * 8 + 5], n + 0x7000);
   }
   finish("shared stores with negative offsets");
}

static void
test_f16_exp_block(void)
{
   clear_buffer();
   char body[8192] = "";
   strcat(body,
          "mov.b16 %rs44, 0x0000;\n"
          "{.reg.b32 f, C, nZ; \n.reg.b16 h,r; \nmov.b16 h,%rs44; \ncvt.f32.f16 f,h; \nmov.b32 C, 0x3fb8aa3bU; "
          "\nmov.b32 nZ, 0x80000000U;\n"
          "fma.rn.f32 f,f,C,nZ; \nex2.approx.ftz.f32 f,f; \ncvt.rn.f16.f32 r,f; \n"
          "{.reg.b16 spc, ulp, p;\nmov.b16 spc,0X1F79U;\nmov.b16 ulp,0x9400U;\nset.eq.f16.f16 p,h, spc;\nfma.rn.f16 "
          "r,p,ulp,r;\n}\n"
          "{.reg.b16 spc, ulp, p;\nmov.b16 spc,0X25CFU;\nmov.b16 ulp,0x9400U;\nset.eq.f16.f16 p,h, spc;\nfma.rn.f16 "
          "r,p,ulp,r;\n}\n"
          "mov.b16 %rs46,r; \n}\n"
          "cvt.u32.u16 %r10, %rs46;\n"
          "mov.b16 %rs50, 0x3c00;\nmov.b16 %rs51, 0x3c00;\nmov.b16 %rs52, 0x4000;\n"
          "{set.eq.f16.f16 %rs53, %rs50, %rs51;}\n{set.eq.f16.f16 %rs54, %rs50, %rs52;}\n"
          "{set.nan.f16.f16 %rs55, %rs50, %rs51;}\n"
          "cvt.u32.u16 %r11, %rs53;\ncvt.u32.u16 %r12, %rs54;\ncvt.u32.u16 %r13, %rs55;\n"
          "mov.b16 %rs56, 0x9400;\n{fma.rn.f16 %rs57, %rs53, %rs56, %rs50;}\n{fma.rn.f16 %rs58, %rs54, %rs56, %rs50;}\n"
          "cvt.u32.u16 %r14, %rs57;\ncvt.u32.u16 %r15, %rs58;\n"
          "{.reg.b16 h,r; \nmov.b16 h,%rs50; \nmov.b16 r,%rs52; \n{.reg.b16 p;\nmov.b16 p,h;\nadd.f16 "
          "r,p,r;\n}\nmov.b16 %rs59,r; \n}\ncvt.u32.u16 %r16, %rs59;\n"
          "mov.b32 %r17, 0x3fb8aa3b;\nmov.b32 %f1, %r17;\nmov.f32 %f2, 0f3F800000;\nmov.b32 %r18, 0x80000000;\nmov.b32 "
          "%f3, %r18;\n"
          "fma.rn.f32 %f4, %f2, %f1, %f3;\nmov.b32 %r19, %f4;\nex2.approx.ftz.f32 %f5, %f4;\nmov.b32 %r20, %f5;\n"
          "st.global.v4.u32 [%rd2], {%r10, %r11, %r12, %r13};\nst.global.v4.u32 [%rd2+16], {%r14, %r15, %r16, %r19};\n"
          "st.global.v4.u32 [%rd2+32], {%r20, %r0, %r0, %r0};\n");
   run_kernel("f16exp", body, 1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {0x3c00u, 0x3c00u, 0x0000u, 0x0000u, 0x3bfeu, 0x3c00u, 0x4200u, 0x3fb8aa3bu, 0x402df854u};
   const char *names[] = {"exp block h=0", "set.eq true",       "set.eq false", "set.nan",   "fma p=1",
                          "fma p=0",       "nested scoped add", "fma f32",      "ex2 approx"};
   for (unsigned i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
      if (i == 8) {
         float g, w;
         memcpy(&g, &o[i], 4);
         memcpy(&w, &want[i], 4);
         if (fabsf(g - w) > 1e-3f * fabsf(w))
            expect_u32(names[i], i, o[i], want[i]);
      } else {
         expect_u32(names[i], i, o[i], want[i]);
      }
   }
   finish("f16 exp emulation block");
}

static void
test_const_and_params(void)
{
   clear_buffer();
   module_prefix = ".const .align 4 .b8 table[16] = {1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0};\n"
                   ".global .align 4 .f32 scale = 0f40000000;\n";
   run_kernel("cst1",
              "ld.const.v4.u32 {%r2, %r3, %r4, %r5}, [table];\nmov.u32 %r6, table;\nld.const.u32 %r7, [%r6+8];\n"
              "ld.global.f32 %f0, [scale];\nmov.b32 %r8, %f0;\n"
              "st.global.v4.u32 [%rd2], {%r2, %r3, %r4, %r5};\nst.global.v2.u32 [%rd2+16], {%r7, %r8};\n",
              1, 1);
   run_kernel("cst2",
              "mov.b64 %rd3, p0;\nld.param.u64 %rd4, [%rd3];\ncvt.u32.u64 %r9, %rd4;\nmov.u32 %r10, 77;\n"
              "st.global.v2.u32 [%rd2+24], {%r9, %r10};\n",
              1, 1);
   uint32_t *o = out32();
   uint32_t want[] = {1, 2, 3, 4, 3, 0x40000000u, (uint32_t)buffer_va, 77};
   for (unsigned i = 0; i < 8; i++)
      expect_u32("const/param", i, o[i], want[i]);
   finish("constant memory and parameter address");
}

static PFN_vkGetImageViewHandle64NVX pGetHandle64;
static PFN_vkGetImageViewHandleNVX pGetHandle32;
static VkImage image;
static VkDeviceMemory image_mem;
static uint8_t *image_map;
static VkImageView image_view;
static VkSampler sampler;
static VkDeviceSize image_row_pitch;
static VkFormat image_format = VK_FORMAT_R8G8B8A8_UNORM;

static VkBuffer staging;
static VkDeviceMemory staging_mem;
static uint8_t *staging_map;

static void
image_copy(bool to_image)
{
   VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   VkImageMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                   .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                                   .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                                   .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
                                   .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                   .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                   .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                   .image = image,
                                   .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                        NULL, 1, &barrier);
   VkBufferImageCopy region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {64, 64, 1}};
   if (to_image)
      vkCmdCopyBufferToImage(cmd, staging, image, VK_IMAGE_LAYOUT_GENERAL, 1, &region);
   else
      vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_GENERAL, staging, 1, &region);
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                        NULL, 1, &barrier);
   CHECK(vkEndCommandBuffer(cmd));
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));
}

static void
make_image(void)
{
   VkImageCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                            .imageType = VK_IMAGE_TYPE_2D,
                            .format = image_format,
                            .extent = {64, 64, 1},
                            .mipLevels = 1,
                            .arrayLayers = 1,
                            .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL,
                            .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
   CHECK(vkCreateImage(dev, &ici, NULL, &image));
   VkMemoryRequirements mr;
   vkGetImageMemoryRequirements(dev, image, &mr);
   VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                               .allocationSize = mr.size,
                               .memoryTypeIndex = find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
   CHECK(vkAllocateMemory(dev, &mai, NULL, &image_mem));
   CHECK(vkBindImageMemory(dev, image, image_mem, 0));
   image_row_pitch = 64 * (image_format == VK_FORMAT_R8G8B8A8_UNORM ? 4 : image_format == VK_FORMAT_R16_SFLOAT ? 2 : 8);

   VkBufferCreateInfo bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
                             .size = 64 * 64 * 8,
                             .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   CHECK(vkCreateBuffer(dev, &bci, NULL, &staging));
   vkGetBufferMemoryRequirements(dev, staging, &mr);
   VkMemoryAllocateInfo smai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = mr.size,
      .memoryTypeIndex =
         find_memory(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   CHECK(vkAllocateMemory(dev, &smai, NULL, &staging_mem));
   CHECK(vkBindBufferMemory(dev, staging, staging_mem, 0));
   CHECK(vkMapMemory(dev, staging_mem, 0, VK_WHOLE_SIZE, 0, (void **)&staging_map));
   image_map = staging_map;

   VkImageViewCreateInfo vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                .image = image,
                                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                .format = image_format,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   CHECK(vkCreateImageView(dev, &vci, NULL, &image_view));
   VkSamplerCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                              .magFilter = VK_FILTER_NEAREST,
                              .minFilter = VK_FILTER_NEAREST,
                              .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
   CHECK(vkCreateSampler(dev, &sci, NULL, &sampler));
   LOAD(pGetHandle64, vkGetImageViewHandle64NVX);
   LOAD(pGetHandle32, vkGetImageViewHandleNVX);

   VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   VkImageMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                   .dstAccessMask = VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_MEMORY_READ_BIT,
                                   .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                   .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                                   .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                   .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                   .image = image,
                                   .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL,
                        1, &barrier);
   CHECK(vkEndCommandBuffer(cmd));
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cmd};
   CHECK(vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE));
   CHECK(vkQueueWaitIdle(queue));
}

static uint64_t
view_handle(VkDescriptorType type, VkSampler s)
{
   VkImageViewHandleInfoNVX info = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_HANDLE_INFO_NVX,
                                    .imageView = image_view,
                                    .descriptorType = type,
                                    .sampler = s};
   return use_64bit_texturing ? pGetHandle64(dev, &info) : pGetHandle32(dev, &info);
}

static void
test_textures_mode(bool mode64)
{
   use_64bit_texturing = mode64;
   for (unsigned y = 0; y < 64; y++)
      for (unsigned x = 0; x < 64; x++) {
         uint8_t *px = image_map + y * image_row_pitch + x * 4;
         px[0] = x * 4;
         px[1] = y * 4;
         px[2] = 255 - x * 2;
         px[3] = 128;
      }
   image_copy(true);
   clear_buffer();
   uint64_t *in = (uint64_t *)map;
   in[0] = view_handle(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   in[1] = view_handle(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   run_kernel(
      "tex",
      "ld.global.u64 %rd3, [%rd1];\nld.global.u64 %rd4, [%rd1+8];\n"
      "and.b32 %r2, %r0, 7;\nshr.u32 %r3, %r0, 3;\nshl.b32 %r4, %r2, 3;\nshl.b32 %r5, %r3, 2;\n"
      "tex.base.2d.v4.f32.s32 {%f0, %f1, %f2, %f3}, [%rd3, {%r4, %r5}];\n"
      "cvt.rn.f32.s32 %f4, %r4;\nadd.f32 %f5, %f4, 0f3F000000;\nmul.f32 %f6, %f5, 0f3C800000;\n"
      "cvt.rn.f32.s32 %f7, %r5;\nadd.f32 %f8, %f7, 0f3F000000;\nmul.f32 %f9, %f8, 0f3C800000;\n"
      "tex.level.2d.v4.f32.f32 {%f10, %f11, %f12, %f13}, [%rd3, {%f6, %f9}], 0f00000000;\n"
      "mul.wide.u32 %rd5, %r0, 32;\nadd.s64 %rd6, %rd2, %rd5;\n"
      "st.global.v4.f32 [%rd6], {%f0, %f1, %f2, %f3};\nst.global.v4.f32 [%rd6+16], {%f10, %f11, %f12, %f13};\n"
      "shr.u32 %r8, %r4, 1;\nadd.s32 %r6, %r8, 32;\nsust.p.2d.v4.b32.zero [%rd4, {%r6, %r5}], {%f0, %f1, %f2, %f3};\n"
      "mov.f32 %f14, 0f3F800000;\nadd.s32 %r7, %r5, 32;\nsust.p.2d.b32.zero [%rd4, {%r6, %r7}], {%f14};\n"
      "shl.b32 %r9, %r6, 2;\nadd.s32 %r10, %r5, 2;\nmov.b16 %rs20, 0x11;\nmov.b16 %rs21, 0x22;\nmov.b16 %rs22, 0x33;\n"
      "cvt.u16.u32 %rs23, %r0;\nsust.b.2d.v4.b8.trap [%rd4, {%r9, %r10}], {%rs20, %rs21, %rs22, %rs23};\n",
      64, 1);
   image_copy(false);
   float *o = (float *)out32();
   for (unsigned t = 0; t < 64; t++) {
      unsigned x = (t & 7) * 8, y = (t >> 3) * 4;
      float want[4] = {(x * 4) / 255.0f, (y * 4) / 255.0f, (255 - x * 2) / 255.0f, 128 / 255.0f};
      for (unsigned c = 0; c < 4; c++) {
         if (fabsf(o[t * 8 + c] - want[c]) > 1e-3f)
            expect_u32("txf", t * 4 + c, (uint32_t)(o[t * 8 + c] * 255.0f + 0.5f), (uint32_t)(want[c] * 255.0f + 0.5f));
         if (fabsf(o[t * 8 + 4 + c] - want[c]) > 1e-3f)
            expect_u32("tex.level", t * 4 + c, (uint32_t)(o[t * 8 + 4 + c] * 255.0f + 0.5f),
                       (uint32_t)(want[c] * 255.0f + 0.5f));
      }
      uint8_t *px = image_map + y * image_row_pitch + (x / 2 + 32) * 4;
      expect_u32("sust.v4", t, px[0] | px[1] << 8 | px[2] << 16 | (uint32_t)px[3] << 24,
                 (x * 4) | ((y * 4) << 8) | ((255 - x * 2) << 16) | 128u << 24);
      uint8_t *px2 = image_map + (y + 32) * image_row_pitch + (x / 2 + 32) * 4;
      expect_u32("sust.scalar", t, px2[0], 255);
      uint8_t *px3 = image_map + (y + 2) * image_row_pitch + (x / 2 + 32) * 4;
      expect_u32("sust.b.v4.b8", t, px3[0] | px3[1] << 8 | px3[2] << 16 | (uint32_t)px3[3] << 24,
                 0x00332211u | (t << 24));
   }
   finish(mode64 ? "textures with 64-bit handles" : "textures with 32-bit handles");
   use_64bit_texturing = false;
}

static void
test_rgba16f_surface(void)
{
   image_format = VK_FORMAT_R16G16B16A16_SFLOAT;
   make_image();
   use_64bit_texturing = false;
   uint16_t *px = (uint16_t *)image_map;
   for (unsigned i = 0; i < 64 * 64 * 4; i++)
      px[i] = f2h(0.25f);
   image_copy(true);
   clear_buffer();
   uint64_t *in = (uint64_t *)map;
   in[0] = view_handle(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   in[1] = view_handle(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   run_kernel(
      "surf16",
      "ld.global.u64 %rd3, [%rd1];\nld.global.u64 %rd4, [%rd1+8];\n"
      "and.b32 %r2, %r0, 7;\nshr.u32 %r3, %r0, 3;\nshl.b32 %r4, %r2, 3;\nshl.b32 %r5, %r3, 2;\n"
      "cvt.rn.f32.u32 %f0, %r4;\nmul.f32 %f1, %f0, 0f3C800000;\ncvt.rn.f32.u32 %f2, %r5;\nmul.f32 %f3, %f2, "
      "0f3C800000;\n"
      "cvt.rn.f16.f32 %rs0, %f1;\ncvt.rn.f16.f32 %rs1, %f3;\nmov.b16 %rs2, 0x4000;\nmov.b16 %rs3, 0xBC00;\n"
      "sust.b.2d.v4.b16.zero [%rd4, {%r4, %r5}], {%rs0, %rs1, %rs2, %rs3};\n"
      "add.s32 %r6, %r5, 32;\nmov.f32 %f4, 0f40400000;\n"
      "sust.p.2d.v4.b32.zero [%rd4, {%r4, %r6}], {%f1, %f3, %f4, %f4};\n"
      "tex.base.2d.v4.f32.s32 {%f10, %f11, %f12, %f13}, [%rd3, {%r4, %r5}];\n"
      "mul.wide.u32 %rd5, %r0, 16;\nadd.s64 %rd6, %rd2, %rd5;\nst.global.v4.f32 [%rd6], {%f10, %f11, %f12, %f13};\n",
      64, 1);
   image_copy(false);
   for (unsigned t = 0; t < 64; t++) {
      unsigned x = (t & 7) * 8, y = (t >> 3) * 4;
      uint16_t *p = (uint16_t *)(image_map + y * image_row_pitch + (x / 8) * 8);
      expect_u32("sust.b.v4.b16 r", t, p[0], f2h(x / 64.0f));
      expect_u32("sust.b.v4.b16 g", t, p[1], f2h(y / 64.0f));
      expect_u32("sust.b.v4.b16 b", t, p[2], 0x4000);
      expect_u32("sust.b.v4.b16 a", t, p[3], 0xbc00);
      uint16_t *q = (uint16_t *)(image_map + (y + 32) * image_row_pitch + x * 8);
      expect_u32("sust.p rgba16f r", t, q[0], f2h(x / 64.0f));
      expect_u32("sust.p rgba16f b", t, q[2], f2h(3.0f));
   }
   finish("rgba16f surface stores and fetch");
}

static void
test_r16f_raw_surface(void)
{
   image_format = VK_FORMAT_R16_SFLOAT;
   make_image();
   use_64bit_texturing = false;
   uint16_t *px = (uint16_t *)image_map;
   for (unsigned i = 0; i < 64 * 64; i++)
      px[i] = 0x3c00;
   image_copy(true);
   clear_buffer();
   uint64_t *in = (uint64_t *)map;
   in[0] = view_handle(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   in[1] = view_handle(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_NULL_HANDLE);
   run_kernel(
      "surfraw16",
      "ld.global.u64 %rd3, [%rd1];\nld.global.u64 %rd4, [%rd1+8];\n"
      "and.b32 %r2, %r0, 7;\nshr.u32 %r3, %r0, 3;\nshl.b32 %r4, %r2, 1;\nshl.b32 %r5, %r3, 2;\n"
      "cvt.rn.f32.u32 %f0, %r4;\nmul.f32 %f1, %f0, 0f3C800000;\ncvt.rn.f32.u32 %f2, %r5;\nmul.f32 %f3, %f2, "
      "0f3C800000;\n"
      "cvt.rn.f16.f32 %rs0, %f1;\ncvt.rn.f16.f32 %rs1, %f3;\nmov.b16 %rs2, 0x4000;\nmov.b16 %rs3, 0xBC00;\n"
      "mov.b32 %r6, {%rs0, %rs1};\nshl.b32 %r7, %r2, 2;\n"
      "sust.b.2d.b32.zero [%rd4, {%r7, %r5}], {%r6};\n"
      "add.s32 %r8, %r5, 1;\nshl.b32 %r9, %r2, 3;\n"
      "sust.b.2d.v4.b16.zero [%rd4, {%r9, %r8}], {%rs0, %rs1, %rs2, %rs3};\n"
      "add.s32 %r10, %r5, 2;\nmov.b32 %r11, {%rs2, %rs3};\nmov.b32 %r12, {%rs1, %rs0};\n"
      "sust.b.2d.v2.b32.zero [%rd4, {%r9, %r10}], {%r11, %r12};\n"
      "tex.base.2d.v4.f32.s32 {%f10, %f11, %f12, %f13}, [%rd3, {%r4, %r5}];\n"
      "mul.wide.u32 %rd5, %r0, 16;\nadd.s64 %rd6, %rd2, %rd5;\nst.global.v4.f32 [%rd6], {%f10, %f11, %f12, %f13};\n",
      64, 1);
   image_copy(false);
   for (unsigned t = 0; t < 64; t++) {
      unsigned x = (t & 7) * 2, y = (t >> 3) * 4;
      uint16_t *p = (uint16_t *)(image_map + y * image_row_pitch) + x;
      expect_u32("sust.b.b32 r16 lo", t, p[0], f2h(x / 64.0f));
      expect_u32("sust.b.b32 r16 hi", t, p[1], f2h(y / 64.0f));
      uint16_t *q = (uint16_t *)(image_map + (y + 1) * image_row_pitch) + (t & 7) * 4;
      expect_u32("sust.b.v4.b16 r16 0", t, q[0], f2h(x / 64.0f));
      expect_u32("sust.b.v4.b16 r16 1", t, q[1], f2h(y / 64.0f));
      expect_u32("sust.b.v4.b16 r16 2", t, q[2], 0x4000);
      expect_u32("sust.b.v4.b16 r16 3", t, q[3], 0xbc00);
      uint16_t *r = (uint16_t *)(image_map + (y + 2) * image_row_pitch) + (t & 7) * 4;
      expect_u32("sust.b.v2.b32 r16 0", t, r[0], 0x4000);
      expect_u32("sust.b.v2.b32 r16 1", t, r[1], 0xbc00);
      expect_u32("sust.b.v2.b32 r16 2", t, r[2], f2h(y / 64.0f));
      expect_u32("sust.b.v2.b32 r16 3", t, r[3], f2h(x / 64.0f));
   }
   finish("r16f raw surface stores");
}

static void
test_module_globals(void)
{
   clear_buffer();
   module_prefix = ".global .align 16 .b8 tbl[32] = {1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0, 0, 0, 128, 63};\n"
                   ".global .align 4 .u32 counter;\n.const .align 4 .f32 cf[2] = {0f40000000, 0f40400000};\n";
   run_kernel("modglobals",
              "mov.u64 %rd10, tbl;\nld.global.u32 %r1, [%rd10+4];\nld.global.u32 %r2, [tbl+8];\n"
              "add.s64 %rd11, %rd10, 16;\nld.global.f32 %f1, [%rd11];\n"
              "atom.global.add.u32 %r3, [counter], 1;\n"
              "mov.u64 %rd12, cf;\nld.const.f32 %f2, [%rd12+4];\nld.const.f32 %f3, [cf];\n"
              "mul.wide.u32 %rd13, %r0, 24;\nadd.s64 %rd14, %rd2, %rd13;\n"
              "st.global.v4.u32 [%rd14], {%r1, %r2, %r3, %f1};\nst.global.v2.u32 [%rd14+16], {%f2, %f3};\n",
              32, 1);
   uint32_t *o = out32();
   uint32_t seen = 0;
   for (unsigned t = 0; t < 32; t++) {
      expect_u32("global table via address", t, o[t * 6], 2);
      expect_u32("global table direct", t, o[t * 6 + 1], 3);
      expect_u32("global table float", t, o[t * 6 + 3], 0x3f800000);
      expect_u32("const via address", t, o[t * 6 + 4], 0x40400000);
      expect_u32("const direct", t, o[t * 6 + 5], 0x40000000);
      if (o[t * 6 + 2] < 32)
         seen |= 1u << o[t * 6 + 2];
   }
   expect_u32("global counter atomics", 0, seen, 0xffffffffu);
   module_prefix = "";
   finish("module globals and constants by address");
}

static void
test_null_guards(void)
{
   make_image();
   use_64bit_texturing = false;
   clear_buffer();
   uint64_t *in = (uint64_t *)map;
   in[0] = view_handle(VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, sampler);
   in[1] = 0;
   in[2] = 0;
   run_kernel("nullguards",
              "ld.global.u64 %rd3, [%rd1];\nld.global.u64 %rd4, [%rd1+8];\nld.global.u64 %rd5, [%rd1+16];\n"
              "mov.u32 %r10, 1;\nmov.u32 %r11, 1;\nmov.f32 %f10, 0f3F800000;\n"
              "setp.eq.s64 %p1, %rd4, 0;\n@%p1 bra $L__ng_skip1;\n"
              "ld.global.u32 %r10, [%rd4+64];\nred.release.gpu.add.s32 [%rd4+128], 1;\n"
              "$L__ng_skip1:\n"
              "setp.eq.s64 %p2, %rd5, 0;\n@%p2 bra $L__ng_skip2;\n"
              "mov.f32 %f0, 0f3F000000;\nmov.f32 %f1, 0f3F000000;\nmov.f32 %f2, 0f00000000;\n"
              "tex.level.2d.v4.f32.f32 {%f10, %f11, %f12, %f13}, [%rd5, {%f0, %f1}], %f2;\n"
              "mov.u32 %r11, 2;\n"
              "$L__ng_skip2:\n"
              "setp.ne.s64 %p3, %rd3, 0;\nmov.u32 %r12, 0;\n@!%p3 bra $L__ng_skip3;\n"
              "mov.f32 %f0, 0f3F000000;\nmov.f32 %f1, 0f3F000000;\nmov.f32 %f2, 0f00000000;\n"
              "tex.level.2d.v4.f32.f32 {%f20, %f21, %f22, %f23}, [%rd3, {%f0, %f1}], %f2;\n"
              "mov.u32 %r12, 3;\n"
              "$L__ng_skip3:\n"
              "mul.wide.u32 %rd6, %r0, 16;\nadd.s64 %rd7, %rd2, %rd6;\n"
              "st.global.v4.u32 [%rd7], {%r10, %r11, %r12, %f10};\n",
              64, 1);
   uint32_t *o = out32();
   for (unsigned t = 0; t < 64; t++) {
      expect_u32("null pointer guard", t, o[t * 4], 1);
      expect_u32("null handle guard", t, o[t * 4 + 1], 1);
      expect_u32("valid handle path", t, o[t * 4 + 2], 3);
      expect_u32("null handle tex result untouched", t, o[t * 4 + 3], 0x3f800000);
   }
   finish("null pointer and handle guards");
}

static void
test_textures(void)
{
   make_image();
   test_textures_mode(false);
   test_textures_mode(true);
}

static int
compile_only(const char *path, const char *entry, uint32_t block)
{
   FILE *f = fopen(path, "rb");
   if (!f) {
      perror(path);
      return 1;
   }
   fseek(f, 0, SEEK_END);
   long size = ftell(f);
   fseek(f, 0, SEEK_SET);
   char *data = malloc(size + 1);
   if (fread(data, 1, size, f) != (size_t)size)
      return 1;
   data[size] = 0;
   fclose(f);

   struct timespec t0, t1, t2;
   clock_gettime(CLOCK_MONOTONIC, &t0);
   VkCuModuleNVX module;
   VkCuModuleCreateInfoNVX mci = {.sType = VK_STRUCTURE_TYPE_CU_MODULE_CREATE_INFO_NVX,
                                  .dataSize = size + 1,
                                  .pData = data};
   CHECK(pCreateModule(dev, &mci, NULL, &module));
   VkCuFunctionNVX function;
   VkCuFunctionCreateInfoNVX fci = {.sType = VK_STRUCTURE_TYPE_CU_FUNCTION_CREATE_INFO_NVX,
                                    .module = module,
                                    .pName = entry};
   CHECK(pCreateFunction(dev, &fci, NULL, &function));
   clock_gettime(CLOCK_MONOTONIC, &t1);

   static uint8_t params[4096];
   const void *extras[] = {CU_LAUNCH_PARAM_BUFFER_POINTER, params, CU_LAUNCH_PARAM_BUFFER_SIZE,
                           &(size_t){sizeof(params)}, CU_LAUNCH_PARAM_END};
   VkCuLaunchInfoNVX info = {.sType = VK_STRUCTURE_TYPE_CU_LAUNCH_INFO_NVX,
                             .function = function,
                             .gridDimX = 1,
                             .gridDimY = 1,
                             .gridDimZ = 1,
                             .blockDimX = block,
                             .blockDimY = 1,
                             .blockDimZ = 1,
                             .extraCount = 5,
                             .pExtras = extras};
   VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                                  .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, &info);
   CHECK(vkEndCommandBuffer(cmd));
   clock_gettime(CLOCK_MONOTONIC, &t2);
   printf("%s: ptx_to_nir %.2fs, pipeline %.2fs\n", entry, (t1.tv_sec - t0.tv_sec) + (t1.tv_nsec - t0.tv_nsec) / 1e9,
          (t2.tv_sec - t1.tv_sec) + (t2.tv_nsec - t1.tv_nsec) / 1e9);
   info.blockDimY = 1;
   info.blockDimX = block == 256 ? 128 : 256;
   clock_gettime(CLOCK_MONOTONIC, &t1);
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, &info);
   CHECK(vkEndCommandBuffer(cmd));
   clock_gettime(CLOCK_MONOTONIC, &t2);
   printf("%s: second pipeline (other block size) %.2fs\n", entry,
          (t2.tv_sec - t1.tv_sec) + (t2.tv_nsec - t1.tv_nsec) / 1e9);
   info.blockDimX = block;
   clock_gettime(CLOCK_MONOTONIC, &t1);
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, &info);
   CHECK(vkEndCommandBuffer(cmd));
   clock_gettime(CLOCK_MONOTONIC, &t2);
   printf("%s: repeat of first pipeline %.2fs\n", entry, (t2.tv_sec - t1.tv_sec) + (t2.tv_nsec - t1.tv_nsec) / 1e9);
   pDestroyFunction(dev, function, NULL);
   CHECK(pCreateFunction(dev, &fci, NULL, &function));
   info.function = function;
   clock_gettime(CLOCK_MONOTONIC, &t1);
   CHECK(vkBeginCommandBuffer(cmd, &bi));
   pLaunch(cmd, &info);
   CHECK(vkEndCommandBuffer(cmd));
   clock_gettime(CLOCK_MONOTONIC, &t2);
   printf("%s: new function object, same kernel (in-memory cache) %.2fs\n", entry,
          (t2.tv_sec - t1.tv_sec) + (t2.tv_nsec - t1.tv_nsec) / 1e9);
   pDestroyFunction(dev, function, NULL);
   pDestroyModule(dev, module, NULL);
   free(data);
   return 0;
}

int
main(int argc, char **argv)
{
   setup();
   if (argc >= 4 && strcmp(argv[1], "--compile") == 0)
      return compile_only(argv[2], argv[3], argc >= 5 ? atoi(argv[4]) : 128);
   test_warp();
   test_movmatrix();
   test_ldmatrix();
   test_mma_f16();
   test_mma_fp8();
   test_mma_fp8_chain();
   test_wmma();
   test_mma_resident();
   test_mma_ldmatrix();
   test_mma_ldmatrix_loop();
   test_mma_f32_resident();
   test_fp8_cvt();
   test_tanh();
   test_module_globals();
   test_null_guards();
   test_f16x2();
   test_atomics();
   test_alu();
   test_swin_ops();
   test_f16_scalar();
   test_inline_blocks();
   test_shared_arrays();
   test_inf_compare();
   test_warp_shared_noblock();
   test_shared_negative_offsets();
   test_f16_exp_block();
   test_const_and_params();
   test_textures();
   test_rgba16f_surface();
   test_r16f_raw_surface();
   printf(failures ? "%d test(s) FAILED\n" : "all ok\n", failures);
   return failures != 0;
}
