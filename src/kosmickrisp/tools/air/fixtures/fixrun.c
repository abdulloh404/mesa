/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Runs one compute SPIR-V module once and writes its output buffer.
 *
 *   fixrun loader icd spv groups_x out_bytes out_file [in_file ...]
 *
 * Set 0: binding 0 = output (out_bytes, filled with 0xA5 before the dispatch,
 * or 0 with FIXRUN_ZERO=1), bindings 1.. = one buffer per input file at its
 * exact size, so robustBufferAccess2 bounds are the file size.
 * FIXRUN_UBO=<mask>: bit i makes binding i a uniform buffer.
 * FIXRUN_CACHE_SAVE=<file>: create the pipeline through an empty
 * VkPipelineCache and write its data to <file>.
 * FIXRUN_CACHE_LOAD=<file>: create it through a cache made from <file>.
 * Run the two cache modes as separate processes, so the second one only sees
 * the serialized data (this is how the AIR pipeline-cache path is tested).
 * The caller's environment decides MESA_KK_AIR and friends. Exit 0 only if
 * every Vulkan call succeeded and the output was written.
 */

#include "vk_compute.h"

#define MAX_IN 6

int
main(int argc, char **argv)
{
   if (argc < 7 || argc - 7 > MAX_IN) {
      fprintf(stderr, "usage: fixrun loader icd spv groups_x out_bytes "
                      "out_file [in ...]\n");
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
      fprintf(stderr, "FIXRUN: bad spv %s\n", argv[3]);
      return 1;
   }
   if (!load_vulkan_symbols(argv[1]))
      return 1;
   struct vk_context ctx = {0};
   if (!init_vulkan_context(&ctx, argv[2]))
      return 1;

   g_ubo_mask = getenv("FIXRUN_UBO")
                   ? (uint32_t)strtoul(getenv("FIXRUN_UBO"), NULL, 0)
                   : 0;
   struct vk_buffer bufs[1 + MAX_IN] = {0};
   struct vk_buffer *bp[1 + MAX_IN];
   if (!create_buffer(&ctx, out_bytes, &bufs[0]))
      return 1;
   memset(bufs[0].mapped, getenv("FIXRUN_ZERO") ? 0 : 0xA5, out_bytes);
   bp[0] = &bufs[0];
   for (unsigned i = 0; i < nin; i++) {
      size_t n;
      void *data = read_file(argv[7 + i], &n);
      if (!data || !create_buffer(&ctx, n, &bufs[1 + i])) {
         fprintf(stderr, "FIXRUN: bad input %s\n", argv[7 + i]);
         return 1;
      }
      memcpy(bufs[1 + i].mapped, data, n);
      free(data);
      bp[1 + i] = &bufs[1 + i];
   }

   const char *csave = getenv("FIXRUN_CACHE_SAVE");
   const char *cload = getenv("FIXRUN_CACHE_LOAD");
   if (csave || cload) {
      size_t n = 0;
      void *init = cload ? read_file(cload, &n) : NULL;
      if (cload && !init) {
         fprintf(stderr, "FIXRUN: bad cache file %s\n", cload);
         return 1;
      }
      VkPipelineCacheCreateInfo ci = {
         .sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
         .initialDataSize = n,
         .pInitialData = init,
      };
      if (pvkCreatePipelineCache(ctx.device, &ci, NULL, &g_pipeline_cache) !=
          VK_SUCCESS) {
         fprintf(stderr, "FIXRUN: vkCreatePipelineCache failed\n");
         return 1;
      }
      free(init);
      fprintf(stderr, "FIXRUN cache %s %zu bytes\n",
              cload ? "loaded" : "empty", n);
   }

   struct pipeline_fixture fix = {0};
   if (!create_compute_pipeline(&ctx, spv, spv_size, 1 + nin, &fix))
      return 1;
   if (csave) {
      size_t n = 0;
      void *d = NULL;
      FILE *cf = NULL;
      if (pvkGetPipelineCacheData(ctx.device, g_pipeline_cache, &n, NULL) !=
             VK_SUCCESS ||
          !(d = malloc(n)) ||
          pvkGetPipelineCacheData(ctx.device, g_pipeline_cache, &n, d) !=
             VK_SUCCESS ||
          !(cf = fopen(csave, "wb")) || fwrite(d, 1, n, cf) != n ||
          fclose(cf)) {
         fprintf(stderr, "FIXRUN: cannot save cache %s\n", csave);
         return 1;
      }
      free(d);
      fprintf(stderr, "FIXRUN cache saved %zu bytes\n", n);
   }
   if (g_pipeline_cache != VK_NULL_HANDLE)
      pvkDestroyPipelineCache(ctx.device, g_pipeline_cache, NULL);

   bind_buffers(&ctx, &fix, bp, 1 + nin);
   if (!dispatch_compute(&ctx, &fix, groups))
      return 1;

   FILE *o = fopen(argv[6], "wb");
   if (!o || fwrite(bufs[0].mapped, 1, out_bytes, o) != out_bytes ||
       fclose(o)) {
      fprintf(stderr, "FIXRUN: cannot write %s\n", argv[6]);
      return 1;
   }
   destroy_pipeline_fixture(&ctx, &fix);
   for (unsigned i = 0; i < 1 + nin; i++)
      destroy_buffer(&ctx, &bufs[i]);
   cleanup_vulkan_context(&ctx);
   free(spv);
   return g_failures ? 1 : 0;
}
