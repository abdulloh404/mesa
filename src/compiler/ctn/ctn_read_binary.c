/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "stddef.h"

#include "util/compress.h"
#include "ctn.h"
#include "nir.h"
#include "nir_serialize.h"

nir_shader *
ctn_nir_from_binary(const uint8_t *binary_data, size_t binary_size, unsigned int default_workgroup_size[3],
                    void *constant_data, size_t constant_data_size)
{
   size_t uncompressed_size;
   memcpy(&uncompressed_size, binary_data, sizeof(size_t));
   binary_data += 8;

   void *uncompressed_blob = malloc(uncompressed_size);
   if (!util_compress_inflate(binary_data, binary_size - 8, uncompressed_blob, uncompressed_size)) {
      return NULL;
   }

   struct blob_reader reader;
   blob_reader_init(&reader, uncompressed_blob, uncompressed_size);
   nir_shader *nir = nir_deserialize(NULL, NULL, &reader);
   free(uncompressed_blob);

   if (nir->info.workgroup_size[0] == 0) {
      nir->info.workgroup_size[0] = default_workgroup_size[0];
      nir->info.workgroup_size[1] = default_workgroup_size[1];
      nir->info.workgroup_size[2] = default_workgroup_size[2];
   }

   assert(nir->constant_data_size == constant_data_size);
   memcpy(nir->constant_data, constant_data, constant_data_size);
   NIR_PASS(_, nir, nir_opt_constant_folding);
   NIR_PASS(_, nir, nir_lower_decl_array_length);

   return nir;
}
