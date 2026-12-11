/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <stdarg.h>
#include "util/macros.h"
#include "ctn_declarations.h"
#include "ctn_emit_nir.h"
#include "ctn_types.h"

struct ctn_ast_parse_error {
   struct ctn_ast_location loc;
   char *message;
};

NORETURN void PRINTFLIKE(2, 3) ctn_err(const struct ctn_ast_node *at, const char *format, ...)
{
   struct ctn_ast_parse_error err;
   va_list args;

   if (at)
      err.loc = at->location;

   va_start(args, format);
   vasprintf(&err.message, format, args);
   va_end(args);

   throw err;
}

static void
ctn_emit_function_definition(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_function_definition *def)
{
   struct ctn_type *function_type = ctn_emit_function_declaration_for_definition(ctx, def);

   struct ctn_function_impl *impl = ctn_alloc<struct ctn_function_impl>(ctx->ir);
   impl->function = function_type;
   function_type->function.impl = impl;

   nir_function *fun = NULL;
   nir_foreach_function (tmp, ctx->ir->shader) {
      if (!strcmp(tmp->name, function_type->name)) {
         fun = tmp;
         break;
      }
   }

   assert(!strcmp(fun->name, function_type->name));
}

static void
ctn_emit_global_ast_node(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_node *node)
{
   switch (node->type) {
   case CTN_AST_NODE_TYPE_DECLARATION:
      ctn_emit_global_declaration(ctx, (struct ctn_ast_declaration *)node);
      break;
   case CTN_AST_NODE_TYPE_FUNCTION_DEFINITION:
      ctn_emit_function_definition(ctx, (struct ctn_ast_function_definition *)node);
      break;
   default:
      break;
   }
}

int
ctn_ast_to_nir(struct ctn_ast_program *ast, struct ctn_nir_program *ir)
{
   struct ctn_ast_to_ir_ctx ctx = {
      .ast = ast,
      .ir = ir,
      .variables = u_symbol_table_ctor(),
      .enum_constants = u_symbol_table_ctor(),
      .typedefs = u_symbol_table_ctor(),
      .structs = u_symbol_table_ctor(),
   };

   for (ctn_ast_node_chain *chain = ast->code; chain; chain = chain->next) {
      try {
         ctn_emit_global_ast_node(&ctx, chain->ast);
      } catch (struct ctn_ast_parse_error err) {
         ctn_ast_print_error(&err.loc, err.message);
         return 1;
      }
   }

   return 0;
}
