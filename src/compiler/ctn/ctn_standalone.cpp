/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <cstdio>
#include "ctn_parse.h"
#include "ctn_parser_defs.h"

extern int _ctn_debug;

int
main(int argc, char **argv)
{
   _ctn_debug = 0;

   const char *in = argv[1];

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

   ctn_ast_print(state.program->code, stderr);

   linear_free_context(state.ctx);
   return 0;
}
