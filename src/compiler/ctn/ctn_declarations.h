/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "ctn_ast.h"
#include "ctn_types.h"

void ctn_emit_local_declaration(struct ctn_ast_to_ir_ctx *ctx, struct nir_builder *b, struct ctn_function_impl *impl,
                                struct ctn_ast_declaration *decl);
void ctn_emit_global_declaration(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_declaration *decl);
struct ctn_type *ctn_type_from_abstract_declaration(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_declaration *decl);
struct ctn_type *ctn_emit_function_declaration_for_definition(struct ctn_ast_to_ir_ctx *ctx,
                                                              struct ctn_ast_function_definition *def);
