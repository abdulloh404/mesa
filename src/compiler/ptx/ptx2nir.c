/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compiler/glsl_types.h"
#include "nir.h"
#include "util/os_file.h"

#include "ptx.h"

static void
usage(const char *prog)
{
   fprintf(stderr, "usage: %s [OPTIONS] FILE\n", prog);
   fprintf(stderr, "FILE is a CUDA fatbin, a cubin or PTX text.\n");
   fprintf(stderr, "    -e, --entry ENTRY  compile ENTRY instead of the first entry point\n");
   fprintf(stderr, "    -l, --list         list the entry points and their parameters\n");
   fprintf(stderr, "    -O, --opt          run basic NIR optimizations before printing\n");
   fprintf(stderr, "    -H, --hw FEATURES  comma separated list of %s\n", ptx_hw_feature_names());
   fprintf(stderr, "    -w, --wave N       subgroup size (default 64)\n");
}

static void
optimize(nir_shader *nir)
{
   bool progress;
   do {
      progress = false;
      NIR_PASS(progress, nir, nir_opt_copy_prop);
      NIR_PASS(progress, nir, nir_opt_algebraic);
      NIR_PASS(progress, nir, nir_opt_constant_folding);
      NIR_PASS(progress, nir, nir_opt_cse);
      NIR_PASS(progress, nir, nir_opt_dce);
   } while (progress);
}

int
main(int argc, char **argv)
{
   const char *entry = NULL;
   bool list = false;
   bool opt = false;
   uint32_t hw_features = 0;
   unsigned wave = 64;

   static const struct option options[] = {
      {"entry", required_argument, 0, 'e'},
      {"list", no_argument, 0, 'l'},
      {"opt", no_argument, 0, 'O'},
      {"hw", required_argument, 0, 'H'},
      {"wave", required_argument, 0, 'w'},
      {"help", no_argument, 0, 'h'},
      {0, 0, 0, 0},
   };

   int c;
   while ((c = getopt_long(argc, argv, "e:lOH:w:h", options, NULL)) != -1) {
      switch (c) {
      case 'e':
         entry = optarg;
         break;
      case 'H':
         hw_features = ptx_hw_features_from_string(optarg);
         break;
      case 'w':
         wave = atoi(optarg);
         break;
      case 'l':
         list = true;
         break;
      case 'O':
         opt = true;
         break;
      default:
         usage(argv[0]);
         return 1;
      }
   }

   if (optind != argc - 1) {
      usage(argv[0]);
      return 1;
   }

   size_t size;
   char *data = os_read_file(argv[optind], &size);
   if (!data) {
      fprintf(stderr, "%s: %s\n", argv[optind], strerror(errno));
      return 1;
   }

   char *text;
   size_t len;
   uint32_t sm;
   enum ptx_fatbin_status status = ptx_fatbin_extract(data, size, &text, &len, &sm);
   free(data);
   if (status != PTX_FATBIN_OK) {
      fprintf(stderr, "%s: %s\n", argv[optind], ptx_fatbin_status_string(status));
      return 1;
   }

   struct ptx_module *mod = ptx_module_parse(text, len);
   free(text);
   if (!mod)
      return 1;

   int ret = 0;
   if (list) {
      for (unsigned i = 0; i < ptx_module_num_entries(mod); i++) {
         printf("%s\n", ptx_module_entry_name(mod, i));
         for (unsigned p = 0; p < ptx_entry_num_params(mod, i); p++) {
            const struct ptx_param_info *info = ptx_entry_param(mod, i, p);
            printf("  %s %u %u %u\n", info->name, info->offset, info->size, info->align);
         }
      }
      ptx_module_destroy(mod);
      return 0;
   }

   if (!entry) {
      if (ptx_module_num_entries(mod) == 0) {
         fprintf(stderr, "no entry points\n");
         ptx_module_destroy(mod);
         return 1;
      }
      entry = ptx_module_entry_name(mod, 0);
   }

   glsl_type_singleton_init_or_ref();

   struct nir_shader_compiler_options nir_opts = {0};
   struct ptx_to_nir_options ptx_opts = {
      .hw_features = hw_features,
      .subgroup_size = wave,
   };
   nir_shader *nir = ptx_to_nir(mod, entry, &ptx_opts, &nir_opts);
   if (nir) {
      if (opt)
         optimize(nir);
      nir_print_shader(nir, stdout);
      ralloc_free(nir);
   } else {
      ret = 1;
   }

   ptx_module_destroy(mod);
   glsl_type_singleton_decref();
   return ret;
}
