/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_emit_nir.h"
#include <stdarg.h>
#include "util/macros.h"
#include "util/u_printf.h"
#include "ctn_declarations.h"
#include "ctn_expressions.h"
#include "ctn_types.h"
#include "nir_builder.h"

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
ctn_builder_push_scope(struct ctn_ast_to_ir_ctx *ctx)
{
   u_symbol_table_push_scope(ctx->variables);
   u_symbol_table_push_scope(ctx->enum_constants);
}

static void
ctn_builder_pop_scope(struct ctn_ast_to_ir_ctx *ctx)
{
   u_symbol_table_pop_scope(ctx->variables);
   u_symbol_table_pop_scope(ctx->enum_constants);
}

struct ctn_ast_case_instructions {
   struct exec_node node;
   struct nir_if *condition;
};

static void ctn_emit_compound_statement(struct ctn_ast_statement_build_ctx *ctx,
                                        struct ctn_ast_compound_statement *statement);
static void ctn_emit_statement(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *statement);

static void
ctn_emit_switch(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_selection_statement *sel)
{
   struct ctn_value cond_val = ctn_emit_expression(ctx, sel->condition, true);
   struct ctn_def switch_def = ctn_get_rvalue(ctx, sel->condition, &cond_val);
   nir_variable *enter_default =
      nir_local_variable_create(ctx->cur_impl->nir, glsl_bool_type(), "__switch_enter_default");

   if (!ctn_types_compatible(ctn_long(ctx->ir_ctx->ir, 1, false), switch_def.type))
      ctn_err(sel, "Switch statements must be on integers, got %s", switch_def.type->name);

   nir_store_var(ctx->nir_b, enter_default, nir_imm_true(ctx->nir_b), 0x1);

   struct ctn_ast_statement_build_ctx body_ctx = {
      .ir_ctx = ctx->ir_ctx,
      .cur_impl = ctx->cur_impl,
      .cur_func = ctx->cur_func,
      .nir_b = ctx->nir_b,
      .switch_def = &switch_def,
      .enter_default = enter_default,
   };
   ctn_builder_push_scope(ctx->ir_ctx);
   ctn_emit_statement(&body_ctx, sel->then_statement);
   if (body_ctx.case_if)
      ctn_err(sel, "Every switch case must be terminated by a break;");
   ctn_builder_pop_scope(ctx->ir_ctx);

   ctx->nir_b = body_ctx.nir_b;
}

static void
ctn_emit_statement(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *statement)
{
   if (ctx->switch_def && !ctx->case_if && statement->type != CTN_AST_NODE_TYPE_CASE_STATEMENT &&
       statement->type != CTN_AST_NODE_TYPE_COMPOUND_STATEMENT) {
      ctn_err(statement, "case breaks must be followed by the next case statement");
   }
   if (ctx->case_if && statement->type != CTN_AST_NODE_TYPE_CASE_STATEMENT)
      ctx->statements_in_case = true;

   switch (statement->type) {
   case CTN_AST_NODE_TYPE_COMPOUND_STATEMENT:
      ctn_builder_push_scope(ctx->ir_ctx);
      ctn_emit_compound_statement(ctx, (struct ctn_ast_compound_statement *)statement);
      ctn_builder_pop_scope(ctx->ir_ctx);
      break;
   case CTN_AST_NODE_TYPE_DECLARATION:
      ctn_emit_local_declaration(ctx->ir_ctx, ctx->nir_b, ctx->cur_impl, (struct ctn_ast_declaration *)statement);
      break;
   case CTN_AST_NODE_TYPE_EXPRESSION: {
      ctn_emit_expression(ctx, (struct ctn_ast_expression *)statement, true);
      break;
   }
   case CTN_AST_NODE_TYPE_SELECTION_STATEMENT: {
      struct ctn_ast_selection_statement *sel = (struct ctn_ast_selection_statement *)statement;

      if (sel->is_switch) {
         ctn_emit_switch(ctx, sel);
         break;
      }

      struct ctn_def condition = ctn_emit_condition(ctx, sel->condition);

      struct ctn_ast_statement_build_ctx body_ctx = {
         .ir_ctx = ctx->ir_ctx,
         .cur_impl = ctx->cur_impl,
         .cur_func = ctx->cur_func,
         .nir_b = ctx->nir_b,
         .in_case_cf = !!ctx->case_if,
      };
      ctn_builder_push_scope(ctx->ir_ctx);
      nir_if *node = nir_push_if(ctx->nir_b, condition.nir);

      switch (sel->control) {
      case CTN_AST_SELECTION_CONTROL_NONE:
         node->control = nir_selection_control_none;
         break;
      case CTN_AST_SELECTION_CONTROL_FLATTEN:
         node->control = nir_selection_control_flatten;
         break;
      case CTN_AST_SELECTION_CONTROL_BRANCH:
         node->control = nir_selection_control_flatten;
         break;
      case CTN_AST_SELECTION_CONTROL_DIVERGENT_ALWAYS_TAKEN:
         node->control = nir_selection_control_divergent_always_taken;
         break;
      }

      ctn_emit_statement(&body_ctx, sel->then_statement);
      ctn_builder_pop_scope(ctx->ir_ctx);
      if (sel->else_statement) {
         node = nir_push_else(ctx->nir_b, node);
         ctn_builder_push_scope(ctx->ir_ctx);
         ctn_emit_statement(&body_ctx, sel->else_statement);
         ctn_builder_pop_scope(ctx->ir_ctx);
      }
      nir_pop_if(ctx->nir_b, node);
      break;
   }
   case CTN_AST_NODE_TYPE_CASE_STATEMENT: {
      struct ctn_ast_case_statement *case_stmt = (struct ctn_ast_case_statement *)statement;
      if (!ctx->switch_def)
         ctn_err(statement, "Case statement outside of switch");

      if (ctx->case_if) {
         if (ctx->statements_in_case)
            ctn_err(statement, "Switch fallthrough is not supported");

         /* we're parsing multiple stacked case statements, like so:
          * switch (n) {
          *    case 100:
          *    case 101: // <- we're here
          * }
          * Craft a ieq %n, 101 and OR it with the if-condition of the previous case.
          */

         if (!ctx->enter_default)
            ctn_err(statement, "Default case must be last");

         nir_builder condition_b = nir_builder_create(ctx->nir_b->impl);
         condition_b.cursor = nir_before_cf_node(&ctx->case_if->cf_node);

         nir_def *prev_condition = ctx->case_if->condition.ssa;

         if (case_stmt->case_expr) {
            uint64_t case_val;
            if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, case_stmt->case_expr, &case_val))
               ctn_err(statement, "Switch case values must be constant");

            nir_def *new_condition = nir_ieq_imm(&condition_b, ctx->switch_def->nir, case_val);

            nir_src_rewrite(&ctx->case_if->condition, nir_ior(&condition_b, prev_condition, new_condition));
         } else {
            nir_src_rewrite(&ctx->case_if->condition,
                            nir_ior(&condition_b, prev_condition, nir_load_var(&condition_b, ctx->enter_default)));
            ctx->enter_default = NULL;
         }
      } else {
         if (!ctx->enter_default)
            ctn_err(statement, "Default case must be last");

         ctx->statements_in_case = false;
         ctx->in_case_cf = false;

         if (case_stmt->case_expr) {
            uint64_t case_val;
            if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, case_stmt->case_expr, &case_val))
               ctn_err(statement, "Switch case values must be constant");
            ctx->case_if = nir_push_if(ctx->nir_b, nir_ieq_imm(ctx->nir_b, ctx->switch_def->nir, case_val));
            nir_store_var(ctx->nir_b, ctx->enter_default, nir_imm_false(ctx->nir_b), 0x1);
         } else {
            ctx->case_if = nir_push_if(ctx->nir_b, nir_load_var(ctx->nir_b, ctx->enter_default));
            ctx->enter_default = NULL;
         }
      }

      if (case_stmt->substatement)
         ctn_emit_statement(ctx, case_stmt->substatement);
      break;
   }
   case CTN_AST_NODE_TYPE_ITERATION_STATEMENT: {
      struct ctn_ast_iteration_statement *iter = (struct ctn_ast_iteration_statement *)statement;

      ctn_builder_push_scope(ctx->ir_ctx);
      if (iter->init) {
         ctn_emit_statement(ctx, iter->init);
      }

      nir_loop *loop = nir_push_loop(ctx->nir_b);
      nir_loop_add_continue_construct(loop);

      switch (iter->control) {
      case CTN_AST_LOOP_CONTROL_NONE:
         loop->control = nir_loop_control_none;
         break;
      case CTN_AST_LOOP_CONTROL_UNROLL:
         loop->control = nir_loop_control_unroll;
         break;
      case CTN_AST_LOOP_CONTROL_LOOP:
         loop->control = nir_loop_control_dont_unroll;
         break;
      }

      struct ctn_ast_statement_build_ctx body_ctx = {
         .ir_ctx = ctx->ir_ctx,
         .cur_impl = ctx->cur_impl,
         .cur_func = ctx->cur_func,
         .nir_b = ctx->nir_b,
         .in_case_cf = !!ctx->case_if,
      };
      if (!iter->condition_after_body)
         nir_break_if(ctx->nir_b, nir_inot(ctx->nir_b, ctn_emit_condition(ctx, iter->condition_expr).nir));
      ctn_emit_statement(&body_ctx, iter->body);
      if (iter->condition_after_body)
         nir_break_if(ctx->nir_b, nir_inot(ctx->nir_b, ctn_emit_condition(ctx, iter->condition_expr).nir));
      if (iter->iteration_expr) {
         nir_push_continue(ctx->nir_b, loop);
         ctn_emit_statement(&body_ctx, iter->iteration_expr);
      }
      nir_pop_loop(ctx->nir_b, loop);
      ctn_builder_pop_scope(ctx->ir_ctx);
      break;
   }
   case CTN_AST_NODE_TYPE_JUMP_STATEMENT: {
      struct ctn_ast_jump_statement *jump = (struct ctn_ast_jump_statement *)statement;
      switch (jump->jump_type) {
      case CTN_AST_JUMP_TYPE_BREAK:
         if (ctx->switch_def) {
            if (!ctx->case_if)
               ctn_err(jump, "Case break outside case");
            nir_pop_if(ctx->nir_b, ctx->case_if);
            ctx->case_if = NULL;
         } else {
            nir_jump(ctx->nir_b, nir_jump_break);
         }
         break;
      case CTN_AST_JUMP_TYPE_CONTINUE: {
         nir_jump(ctx->nir_b, nir_jump_continue);
         break;
      }
      case CTN_AST_JUMP_TYPE_RETURN: {
         if (jump->return_expr) {
            struct ctn_value return_val = ctn_emit_expression(ctx, jump->return_expr, true);
            struct ctn_type *retval_type = ctn_typeof_value(ctx->ir_ctx, &return_val);

            if (!ctn_types_compatible(ctx->cur_impl->function->function.return_type, retval_type))
               ctn_err(statement, "Cannot convert return %s from function returning %s", retval_type->name,
                       ctx->cur_impl->function->function.return_type->name);

            nir_deref_instr *ret_deref =
               nir_build_deref_cast(ctx->nir_b, nir_load_param(ctx->nir_b, 0), nir_var_function_temp,
                                    ctx->cur_func->function.return_type->nir, 8);

            struct ctn_value ret_param_val = {
               .is_lvalue = true,
               .def =
                  {
                     .nir = &ret_deref->def,
                     .type = ctn_pointer_to(ctx->ir_ctx->ir, ctx->cur_func->function.return_type),
                  },
            };

            ctn_assign_values(ctx, statement, &ret_param_val, &return_val, true);
         } else if (ctx->cur_impl->function->function.return_type != &ctx->ir_ctx->ir->void_type) {
            ctn_err(statement, "Returning nothing from non-void function");
         }

         nir_jump(ctx->nir_b, nir_jump_return);

         if (ctx->switch_def && !ctx->in_case_cf) {
            if (!ctx->case_if)
               ctn_err(jump, "Case break outside case");
            nir_pop_if(ctx->nir_b, ctx->case_if);
            ctx->case_if = NULL;
         }
         break;
      }
      }
      break;
   }
   case CTN_AST_NODE_TYPE_PRINTF_STATEMENT: {
      struct ctn_ast_printf_statement *print = (struct ctn_ast_printf_statement *)statement;
      ctx->nir_b->shader->info.uses_printf = true;

      ctx->nir_b->shader->printf_info_count++;
      ctx->nir_b->shader->printf_info = reralloc(ctx->nir_b->shader, ctx->nir_b->shader->printf_info, u_printf_info,
                                                 ctx->nir_b->shader->printf_info_count);

      u_printf_info *info = &ctx->nir_b->shader->printf_info[ctx->nir_b->shader->printf_info_count - 1];

      uint32_t argc = 0;
      for (struct ctn_ast_expression *arg = print->params; arg; arg = arg->next)
         ++argc;

      *info = (u_printf_info){
         .num_args = argc,
         .arg_sizes = ralloc_array(ctx->nir_b->shader, unsigned, argc),
         .string_size = (unsigned int)strlen(print->fmt) + 1,
         .strings = ralloc_strdup(ctx->nir_b->shader, print->fmt),
      };

      for (char *newl = strstr(info->strings, "\\n"); newl; newl = strstr(newl, "\\n")) {
         *newl = '\n';
         memmove(newl + 1, newl + 2, strlen(newl + 2) + 1);
         --info->string_size;
      }

      uint32_t info_index = ctx->nir_b->shader->printf_info_count;

      if (argc) {
         nir_def **arg_defs = new nir_def *[argc];
         glsl_struct_field *fields = new glsl_struct_field[argc];
         int next_offset = 0;
         struct ctn_ast_expression *arg_expr = print->params;
         for (uint32_t i = 0; i < argc; i++) {
            struct ctn_def arg;
            struct ctn_value arg_res = ctn_emit_expression(ctx, arg_expr, false);
            arg = ctn_get_rvalue(ctx, arg_expr, &arg_res);

            fields[i].type = arg.type->nir;
            fields[i].name = "";
            fields[i].offset = next_offset;
            info->arg_sizes[i] = arg.type->size;

            /* Match u_printf_impl, which 4-aligns each argument as it reads. */
            next_offset += arg.type->size;
            next_offset = align(next_offset, 4);
            arg_defs[i] = arg.nir;
            arg_expr = arg_expr->next;
         }

         nir_variable *packed_args = nir_local_variable_create(
            ctx->nir_b->impl, glsl_struct_type(fields, argc, "packed_args", false), "packed_args");
         nir_deref_instr *var_deref = nir_build_deref_var(ctx->nir_b, packed_args);
         for (uint32_t i = 0; i < argc; i++) {
            nir_deref_instr *arg_deref = nir_build_deref_struct(ctx->nir_b, var_deref, i);
            nir_store_deref(ctx->nir_b, arg_deref, arg_defs[i], BITFIELD_MASK(NIR_MAX_VEC_COMPONENTS));
         }

         nir_printf(ctx->nir_b, &var_deref->def, info_index);

         delete[] fields;
         delete[] arg_defs;
      } else {
         nir_printf(ctx->nir_b, nir_undef(ctx->nir_b, 1, 32), info_index);
      }
      break;
   }
   default:
      assert(false);
   }
}

static void
ctn_emit_compound_statement(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_compound_statement *statement)
{
   for (struct ctn_ast_node_chain *stmt = statement->subchain; stmt; stmt = stmt->next)
      ctn_emit_statement(ctx, stmt->ast);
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

   ctn_builder_push_scope(ctx);

   nir_function_impl *nir_impl = nir_function_impl_create(fun);
   impl->nir = nir_impl;

   nir_builder b = nir_builder_create(nir_impl);
   b.cursor = nir_before_impl(nir_impl);
   if (ctx->ast->preserve_inf)
      b.fp_math_ctrl |= nir_fp_preserve_inf;
   if (ctx->ast->preserve_nan)
      b.fp_math_ctrl |= nir_fp_preserve_nan;

   uint32_t param_idx = function_type->function.return_type != &ctx->ir->void_type ? 1 : 0;
   foreach_list_typed (struct ctn_function_parameter, param, param_link, &function_type->function.parameters) {
      if (!param->name) {
         ++param_idx;
         continue;
      }

      nir_variable *var = nir_local_variable_create(impl->nir, param->type->nir, param->name);
      struct ctn_variable *ctn_var = ctn_alloc<struct ctn_variable>(ctx->ir);
      ctn_var->nir = var;
      ctn_var->type = param->type;
      nir_deref_instr *var_deref = nir_build_deref_var(&b, var);
      nir_def *value = nir_load_param(&b, param_idx);
      if (param->type->type_kind == CTN_TYPE_KIND_COMPOSITE || param->type->type_kind == CTN_TYPE_KIND_ARRAY) {
         nir_deref_instr *param_deref = nir_build_deref_cast(&b, value, ctn_deref_modes_for_type(param->type),
                                                             param->type->nir, param->type->index_stride);
         nir_copy_deref(&b, var_deref, param_deref);
      } else {
         nir_store_deref(&b, var_deref, value, (1u << value->bit_size) - 1);
      }
      u_symbol_table_add_symbol(ctx->variables, param->name, ctn_var);
      ++param_idx;
   }

   if (fun->is_entrypoint)
      nir_call(&b, ctx->global_init_builder->impl->function);

   struct ctn_ast_statement_build_ctx stmt_ctx = {
      .ir_ctx = ctx,
      .cur_impl = impl,
      .cur_func = function_type,
      .nir_b = &b,
   };
   ctn_emit_compound_statement(&stmt_ctx, def->definition);
   ctn_builder_pop_scope(ctx);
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

   struct ctn_type *global_init_fn = ctn_alloc<struct ctn_type>(ir);
   global_init_fn->type_kind = CTN_TYPE_KIND_FUNCTION;
   global_init_fn->name = "__global_init_func";
   global_init_fn->function.return_type = &ctx.ir->void_type;
   exec_list_make_empty(&global_init_fn->function.parameters);

   struct ctn_function_impl *global_init_impl = ctn_alloc<struct ctn_function_impl>(ir);
   global_init_impl->function = global_init_fn;
   global_init_fn->function.impl = global_init_impl;
   nir_function *nir_global_init = nir_function_create(ir->shader, "__global_init_func");
   nir_function_impl *nir_impl = nir_function_impl_create(nir_global_init);
   global_init_impl->nir = nir_impl;

   nir_builder global_init_builder = nir_builder_create(nir_impl);
   if (ast->preserve_inf)
      global_init_builder.fp_math_ctrl |= nir_fp_preserve_inf;
   if (ast->preserve_nan)
      global_init_builder.fp_math_ctrl |= nir_fp_preserve_nan;

   global_init_builder.cursor = nir_before_impl(nir_impl);
   ctx.global_init_builder = &global_init_builder;
   ctx.global_init_impl = global_init_impl;

   exec_list_push_tail(&ir->functions, &global_init_fn->node);

   for (ctn_ast_node_chain *chain = ast->code; chain; chain = chain->next) {
      try {
         ctn_emit_global_ast_node(&ctx, chain->ast);
      } catch (struct ctn_ast_parse_error err) {
         ctn_ast_print_error(&err.loc, err.message);
         return 1;
      }
   }

   if (ast->wg_size_x_expr) {
      uint64_t size;
      if (!ctn_ast_constant_evaluate_expression(&ctx, ast->wg_size_x_expr, &size))
         ctn_err(ast->wg_size_x_expr, "Workgroup size expression is not constant-evaluatable");
      ir->shader->info.workgroup_size[0] = size;
   }
   if (ast->wg_size_y_expr) {
      uint64_t size;
      if (!ctn_ast_constant_evaluate_expression(&ctx, ast->wg_size_y_expr, &size))
         ctn_err(ast->wg_size_y_expr, "Workgroup size expression is not constant-evaluatable");
      ir->shader->info.workgroup_size[1] = size;
   }
   if (ast->wg_size_z_expr) {
      uint64_t size;
      if (!ctn_ast_constant_evaluate_expression(&ctx, ast->wg_size_z_expr, &size))
         ctn_err(ast->wg_size_z_expr, "Workgroup size expression is not constant-evaluatable");
      ir->shader->info.workgroup_size[2] = size;
   }
   return 0;
}
