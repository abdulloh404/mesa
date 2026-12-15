/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "ctn_emit_nir.h"

/**
 * Result of some expression.
 *
 * Values are either l-values or r-values.
 * r-values always use a ctn_def, and their type corresponds to
 * the def's type (except for swizzles, whose types may have a different
 * number of components).
 * l-values can either use a ctn_variable, or a ctn_def. An l-value with
 * a ctn_def represents a dereference of a pointer, therefore the ctn_def
 * must always be of pointer type.
 */
struct ctn_value {
   bool is_lvalue;
   bool is_var;
   /* If this is a lvalue reference to a bitfield value, its bit offset */
   uint32_t bit_offset;
   /* If this is a lvalue reference to a bitfield value, its bit count */
   uint32_t bit_count;
   /* If this is a lvalue reference to a component of a vector, its index */
   struct ctn_def component_idx;
   /* Number of valid swizzle components. Only set on swizzled vectors, which are rvalues */
   uint32_t swizzle_comps;
   /* Swizzle components */
   unsigned int swizzle[NIR_MAX_VEC_COMPONENTS];
   union {
      struct ctn_def def;
      struct ctn_variable *var;
   };
};

bool ctn_ast_constant_evaluate_expression(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_expression *expr,
                                          uint64_t *dst);
struct ctn_value ctn_emit_expression(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_expression *expr,
                                     bool chain);
struct ctn_def ctn_emit_condition(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_expression *condition);
void ctn_init_variable(struct ctn_ast_to_ir_ctx *ir_ctx, nir_builder *b, struct ctn_function_impl *func,
                       struct ctn_variable *var, struct ctn_ast_expression *init_expr);

/**
 * Converts the given value to an r-value. If the value is already an r-value, no-op.
 * Otherwise, a load from the variable or dereferenced pointer is emitted.
 * 
 * If value cannot be converted to an r-value (for example for struct or array types),
 * throws an error.
 */
struct ctn_def ctn_get_rvalue(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc,
                               struct ctn_value *value);

/**
 * Stores the value of rhs in lhs. If lhs is not an lvalue, throws an error with loc as the error
 * location.
 */
struct ctn_value ctn_assign_values(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc,
                                   struct ctn_value *lhs, struct ctn_value *rhs, bool allow_assign_to_const);

struct ctn_type *ctn_typeof_value(struct ctn_ast_to_ir_ctx *ctx, const struct ctn_value *val);
