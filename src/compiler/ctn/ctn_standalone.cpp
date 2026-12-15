/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <cstdio>
#include "util/compress.h"
#include "ctn_emit_nir.h"
#include "ctn_parse.h"
#include "ctn_parser_defs.h"
#include "ctn_nir_passes.h"
#include "nir_serialize.h"

extern int _ctn_debug;

void
write_binary(nir_shader *shader, bool write_hex, FILE *out)
{
   void *uncompressed_data;
   size_t uncompressed_size;
   uint8_t *compressed_data;
   size_t compressed_size;
   struct blob out_blob;

   blob_init(&out_blob);
   nir_serialize(&out_blob, shader, false);
   blob_finish_get_buffer(&out_blob, &uncompressed_data, &uncompressed_size);

   compressed_size = util_compress_max_compressed_len(uncompressed_size);
   compressed_data = (uint8_t *)malloc(compressed_size + 8);

   memcpy(compressed_data, &uncompressed_size, sizeof(size_t));
   compressed_size = util_compress_deflate((const uint8_t *)uncompressed_data, uncompressed_size,
                                           compressed_data + 8, compressed_size);

   if (write_hex) {
      for (size_t i = 0; i < compressed_size + 8; ++i)
         fprintf(out, "0x%x,", ((uint8_t *)compressed_data)[i]);
   } else {
      fwrite(compressed_data, compressed_size + 8, 1, out);
   }

   free(uncompressed_data);
   free(compressed_data);
}

int
main(int argc, char **argv)
{
   _ctn_debug = 0;

   const char *in = NULL;
   const char *out = NULL;
   bool write_hex = false;

   for (int i = 0; i < argc; ++i) {
      if (!strcmp(argv[i], "-o")) {
         out = argv[i + 1];
         ++i;
         continue;
      }
      if (!strcmp(argv[i], "-h")) {
         write_hex = true;
         continue;
      }
      in = argv[i];
   }

   struct ctn_ast_program prog;
   prog.symbols = u_symbol_table_ctor();

   struct ctn_parse_state state;
   state.input = fopen(in, "r");
   if (!state.input) {
      fprintf(stderr, "Could not open %s\n", in);
      return 2;
   }
   state.ctx = linear_context(NULL);
   state.program = &prog;
   _ctn_lexer_lex_init(&state.yyscanner);
   _ctn_lexer_set_extra(&state, state.yyscanner);
   int parse_ret = _ctn_parse(&state);
   _ctn_lexer_lex_destroy(state.yyscanner);

   if (parse_ret)
      return parse_ret;

   if (!out)
      ctn_ast_print(state.program->code, stderr);

   struct ctn_nir_program ir_prog;
   ctn_nir_program_init(&ir_prog);

   parse_ret = ctn_ast_to_nir(&prog, &ir_prog);
   if (parse_ret)
      return 1;

   ir_prog.shader->constant_data = ralloc_size(ir_prog.shader, ir_prog.shader->constant_data_size);

   ctn_nir_fixup_deref_modes(ir_prog.shader);
   nir_validate_shader(ir_prog.shader, "after initial parsing");

   ctn_postprocess_nir(ir_prog.shader);

   if (!out)
      nir_print_shader(ir_prog.shader, stderr);

   if (out) {
      FILE *f = fopen(out, write_hex ? "w" : "wb");
      if (!f) {
         fprintf(stderr, "Could not open %s\n", out);
         return 2;
      }
      write_binary(ir_prog.shader, write_hex, f);
      fclose(f);
   }

   linear_free_context(state.ctx);
   ralloc_free(ir_prog.shader);

   return 0;
}
