/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <cstdio>
#include "ctn_parse.h"
#include "ctn_parser_defs.h"

void
_ctn_error(YYLTYPE *yylloc, struct ctn_parse_state *state, const char *msg)
{
   ctn_ast_print_error(yylloc, msg);
}

void
ctn_parse_register_typedef_symbols(struct ctn_parse_state *state, struct ctn_ast_declaration *decl)
{
   const char *identifier = ctn_ast_declared_identifier(decl->declarator);

   if (!identifier)
      return;

   bool is_typedef = false;
   for (struct ctn_ast_type_specifier *spec = decl->declaration; spec; spec = spec->next) {
      /* Proper checks for whether this is *actually* a valid typedef are done during IR generation.
       * For finding out typedef names we just care whether this is some kind of typedef-looking thing.
       */
      if (spec->kind == CTN_AST_TYPE_SPECIFIER_KIND_STORAGE_CLASS &&
          spec->specifier.storage_class == CTN_AST_STORAGE_CLASS_TYPEDEF) {
         is_typedef = true;
         break;
      }
   }

   if (!is_typedef)
      return;

   u_symbol_table_add_symbol(state->program->symbols, identifier, decl);
}
