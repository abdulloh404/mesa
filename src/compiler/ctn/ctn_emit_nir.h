/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <new>
#include "util/macros.h"
#include "ctn_ast.h"
#include "ctn_types.h"
#include "nir.h"

struct ctn_nir_program {
   struct exec_list functions;
   struct exec_list globals;
   nir_shader *shader;

   struct ctn_type void_type;
   struct ctn_type any_type;
   struct ctn_type bool_type[4];
   struct ctn_type half_type[4];
   struct ctn_type float_type[4];
   struct ctn_type double_type[4];
   struct ctn_type char_type[4][2];
   struct ctn_type short_type[4][2];
   struct ctn_type int_type[4][2];
   struct ctn_type long_type[4][2];
};

struct ctn_ast_to_ir_ctx {
   struct ctn_ast_program *ast;
   struct ctn_nir_program *ir;

   struct ctn_function_impl *global_init_impl;
   struct nir_builder *global_init_builder;

   struct u_symbol_table *variables;
   struct u_symbol_table *enum_constants;
   struct u_symbol_table *typedefs;
   struct u_symbol_table *structs;
};

struct ctn_ast_statement_build_ctx {
   struct ctn_ast_to_ir_ctx *ir_ctx;
   ctn_function_impl *cur_impl;
   struct ctn_type *cur_func;
   nir_builder *nir_b;
   struct ctn_def *switch_def;
   nir_variable *enter_default;
   nir_if *case_if;
   bool in_case_cf;
   bool statements_in_case;
};

NORETURN void PRINTFLIKE(2, 3) ctn_err(const struct ctn_ast_node *at, const char *format, ...);

template <typename T>
T *
ctn_alloc(struct ctn_nir_program *prog)
{
   return new (rzalloc_size(prog->shader, sizeof(T))) T{};
}

static inline char *
ctn_strdup(struct ctn_nir_program *prog, const char *str)
{
   return ralloc_strdup(prog->shader, str);
}

void ctn_nir_program_init(struct ctn_nir_program *program);
