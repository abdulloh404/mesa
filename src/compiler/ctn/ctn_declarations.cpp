/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_declarations.h"
#include "ctn_expressions.h"
#include "ctn_emit_nir.h"
#include "ctn_types.h"
#include "nir_builder.h"

struct ctn_ast_declaration_build_ctx {
   struct ctn_ast_node *decl_node;
   struct ctn_ast_to_ir_ctx *ir_ctx;
   ctn_function_impl *cur_impl;
   struct ctn_type *cur_func;
   struct ctn_type *type;
   const char *name;
   struct ctn_ast_expression *init_expr;
   struct ctn_def specialized_size;
   uint32_t bitcount;
   uint64_t array_elems;
   bool is_typedef = false;

   bool is_entrypoint;
   bool is_intrinsic;
   bool is_alu;
   uint64_t nir_op_index;

   void (*declaration_build_cb)(struct ctn_ast_declaration_build_ctx *ctx);
   void *declaration_build_data;
};

static void ctn_emit_declaration(struct ctn_ast_declaration_build_ctx *ctx, struct ctn_ast_declaration *decl);

struct ctn_var_build_ctx {
   struct exec_list *ctn_list;
   nir_function_impl *nir_locals;
   nir_shader *nir_globals;
   nir_builder *init_builder;
};

static void
ctn_emit_nir_function_decl(struct ctn_ast_declaration_build_ctx *ctx)
{
   nir_function *fun = nir_function_create(ctx->ir_ctx->ir->shader, ctx->name);
   ctx->type->function.is_entrypoint = ctx->is_entrypoint;
   ctx->type->function.is_nir_intrin = ctx->is_intrinsic;
   ctx->type->function.is_nir_alu = ctx->is_alu;
   ctx->type->function.nir_op_index = ctx->nir_op_index;
   fun->is_entrypoint = ctx->is_entrypoint;

   uint32_t num_params = 0;
   if (ctx->type->function.return_type != &ctx->ir_ctx->ir->void_type)
      ++num_params;
   foreach_list_typed (struct ctn_function_parameter, param, param_link, &ctx->type->function.parameters)
      ++num_params;

   fun->num_params = num_params;
   fun->params = rzalloc_array(ctx->ir_ctx->ir->shader, nir_parameter, fun->num_params);
   uint32_t param_idx = 0;
   if (ctx->type->function.return_type != &ctx->ir_ctx->ir->void_type) {
      fun->params[0].type = ctn_pointer_to(ctx->ir_ctx->ir, ctx->type->function.return_type)->nir;
      fun->params[0].bit_size = nir_get_ptr_bitsize(ctx->ir_ctx->ir->shader);
      fun->params[0].num_components = 1;
      fun->params[0].is_return = true;
      fun->params[0].name = ralloc_strdup(ctx->ir_ctx->ir->shader, "__return");
      ++param_idx;
   }
   foreach_list_typed (struct ctn_function_parameter, param, param_link, &ctx->type->function.parameters) {
      /* composites/arrays get a deref ptr */
      if (param->type->type_kind == CTN_TYPE_KIND_COMPOSITE || param->type->type_kind == CTN_TYPE_KIND_ARRAY) {
         fun->params[param_idx].type = glsl_uint64_t_type();
         fun->params[param_idx].bit_size = 64;
         fun->params[param_idx].num_components = 1;
      } else {
         fun->params[param_idx].type = param->type->nir;
         fun->params[param_idx].bit_size = param->type->size / param->type->num_components * 8;
         fun->params[param_idx].num_components = param->type->num_components;
         if (param->type->type_kind == CTN_TYPE_KIND_INTEGER && param->type->basic.is_bool)
            fun->params[param_idx].bit_size = 1;
      }
      fun->params[param_idx].is_return = false;
      fun->params[param_idx].name = ralloc_strdup(ctx->ir_ctx->ir->shader, param->name);
      param->nir_index = param_idx;
      ++param_idx;
   }

   ctx->type->name = ctn_strdup(ctx->ir_ctx->ir, ctx->name);
   exec_list_push_tail(&ctx->ir_ctx->ir->functions, &ctx->type->node);
}

static void
ctn_emit_var_declaration(struct ctn_ast_declaration_build_ctx *ctx)
{
   ctx->type->nir = ctn_type_to_nir(ctx->type);
   if (!ctx->name)
      return;

   struct ctn_var_build_ctx *var_ctx = (struct ctn_var_build_ctx *)ctx->declaration_build_data;
   if (ctx->is_typedef) {
      if (u_symbol_table_add_symbol(ctx->ir_ctx->typedefs, ctx->name, ctx->type) < 0)
         ctn_err(ctx->decl_node, "Redeclaration of symbol %s", ctx->name);
      return;
   }
   if (ctx->type->type_kind == CTN_TYPE_KIND_FUNCTION) {
      ctn_emit_nir_function_decl(ctx);
      return;
   }

   if (ctx->type->type_kind == CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER)
      ctn_err(ctx->decl_node, "Cannot declare variable with forward-declared type %s", ctx->type->name);
   if (var_ctx->nir_locals && ctx->specialized_size.nir)
      ctn_err(ctx->decl_node, "Cannot build local variable with specialized-size array");

   if (!ctx->type->size && !ctx->specialized_size.nir)
      ctn_err(ctx->decl_node, "Invalid variable declaration type %s", ctx->type->name);

   if (ctx->type->type_kind == CTN_TYPE_KIND_COMPOSITE && ctx->type->storage_class != CTN_STORAGE_CLASS_UNKNOWN) {
      foreach_list_typed (struct ctn_composite_member, member, member_link, &ctx->type->composite.members) {
         struct ctn_type *qualified_type = ctn_type_dup(ctx->ir_ctx->ir, member->type);
         qualified_type->unqualified_equivalent = member->type;
         qualified_type->storage_class = ctx->type->storage_class;
         member->type = qualified_type;
      }
   }

   if (ctx->type->type_kind == CTN_TYPE_KIND_ARRAY && ctx->type->storage_class != CTN_STORAGE_CLASS_UNKNOWN) {
      struct ctn_type *qualified_type = ctn_type_dup(ctx->ir_ctx->ir, ctx->type->array.elem_type);
      qualified_type->unqualified_equivalent = ctx->type->array.elem_type;
      qualified_type->storage_class = ctx->type->storage_class;
      ctx->type->array.elem_type = qualified_type;
   }

   nir_variable_mode var_mode;
   if (ctx->type->type_kind == CTN_TYPE_KIND_POINTER) {
      var_mode = var_ctx->nir_locals ? nir_var_function_temp : nir_var_shader_temp;
   } else if (ctx->type->storage_class == CTN_STORAGE_CLASS_PUSH_CONST) {
      if (var_ctx->nir_locals)
         ctn_err(ctx->decl_node, "Push constants must be globals");
      var_mode = nir_var_mem_push_const;
   } else if (ctx->type->storage_class == CTN_STORAGE_CLASS_CONSTANT) {
      if (var_ctx->nir_locals)
         ctn_err(ctx->decl_node, "Constants must be globals");
      var_mode = nir_var_mem_constant;
      ctx->ir_ctx->ir->shader->constant_data_size += ctx->type->size;
   } else if (ctx->type->storage_class == CTN_STORAGE_CLASS_SHARED) {
      if (var_ctx->nir_locals)
         ctn_err(ctx->decl_node, "Shared variables must be globals");
      var_mode = nir_var_mem_shared;
   } else if (ctx->type->storage_class == CTN_STORAGE_CLASS_GLOBAL) {
      ctn_err(ctx->decl_node, "Cannot declare global memory variables");
   } else {
      var_mode = var_ctx->nir_locals ? nir_var_function_temp : nir_var_shader_temp;
   }

   struct ctn_variable *var = ctn_alloc<struct ctn_variable>(ctx->ir_ctx->ir);
   var->type = ctx->type;
   exec_list_push_tail(var_ctx->ctn_list, &var->node);
   if (var_ctx->nir_locals)
      var->nir = nir_local_variable_create(var_ctx->nir_locals, var->type->nir, ctx->name);
   else
      var->nir = nir_variable_create(var_ctx->nir_globals, var_mode, var->type->nir, ctx->name);
   if (u_symbol_table_add_symbol(ctx->ir_ctx->variables, var->nir->name, var) < 0)
      ctn_err(ctx->decl_node, "Redeclaration of symbol %s", ctx->name);

   if (ctx->specialized_size.nir) {
      nir_deref_instr *deref = nir_build_deref_var(var_ctx->init_builder, var->nir);
      nir_decl_array_length(ctx->ir_ctx->global_init_builder, &deref->def, ctx->specialized_size.nir);
   }
   if (ctx->init_expr)
      ctn_init_variable(ctx->ir_ctx, var_ctx->init_builder, ctx->cur_impl, var, ctx->init_expr);
}

static void
ctn_emit_struct_member_declaration(struct ctn_ast_declaration_build_ctx *ctx)
{
   ctx->type->nir = ctn_type_to_nir(ctx->type);

   if (ctx->type == &ctx->ir_ctx->ir->void_type || ctx->type == &ctx->ir_ctx->ir->any_type)
      ctn_err(ctx->decl_node, "Invalid struct member declaration type");
   if (ctx->type->type_kind == CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER)
      ctn_err(ctx->decl_node, "Cannot build member with forward-declared type %s", ctx->type->name);
   if (ctx->specialized_size.nir)
      ctn_err(ctx->decl_node, "Cannot build member with specialized-size array");

   struct ctn_type *struct_type = (struct ctn_type *)ctx->declaration_build_data;
   struct ctn_composite_member *member = ctn_alloc<struct ctn_composite_member>(ctx->ir_ctx->ir);
   member->type = ctx->type;
   member->name = ctx->name;
   if (ctx->bitcount != UINT32_MAX)
      member->bit_count = ctx->bitcount;
   else
      member->bit_count = 0;
   exec_list_push_tail(&struct_type->composite.members, &member->member_link);
}

static void
ctn_emit_function_parameter_declaration(struct ctn_ast_declaration_build_ctx *ctx)
{
   if (ctx->type->type_kind == CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER)
      ctn_err(ctx->decl_node, "Cannot build parameter with forward-declared type %s", ctx->type->name);
   if (ctx->type->type_kind == CTN_TYPE_KIND_FUNCTION)
      ctn_err(ctx->decl_node, "Cannot build parameter with function type %s", ctx->type->name);
   ctx->type->nir = ctn_type_to_nir(ctx->type);
   struct ctn_type *function_type = (struct ctn_type *)ctx->declaration_build_data;
   struct ctn_function_parameter *param = ctn_alloc<struct ctn_function_parameter>(ctx->ir_ctx->ir);
   param->type = ctx->type;
   param->name = ctx->name;
   exec_list_push_tail(&function_type->function.parameters, &param->param_link);
}

static void
ctn_emit_type_from_specifiers(struct ctn_ast_declaration_build_ctx *ctx, struct ctn_ast_type_specifier *spec)
{
   bool is_basic = false;
   struct {
      bool is_unsigned = false;
      bool is_explicit_signed = false;
      int num_components = 1;
      enum ctn_basic_typename basic_type = CTN_BASIC_TYPE_NONE;
      /* How many times we encountered the "long" keyword */
      uint32_t num_longs = 0;
   } basic_info;
   struct ctn_ast_struct_specifier *struct_info = NULL;
   enum ctn_type_qualifier_flags qualifiers = CTN_TYPE_QUALIFIER_NONE;
   enum ctn_storage_class storage_class = CTN_STORAGE_CLASS_UNKNOWN;

   for (; spec; spec = spec->next) {
      switch (spec->kind) {
      case CTN_AST_TYPE_SPECIFIER_KIND_STORAGE_CLASS:
         /* todo checks */
         if (spec->specifier.storage_class != CTN_AST_STORAGE_CLASS_TYPEDEF &&
             storage_class != CTN_STORAGE_CLASS_UNKNOWN)
            ctn_err(spec, "Conflicting storage classes");

         switch (spec->specifier.storage_class) {
         case CTN_AST_STORAGE_CLASS_TYPEDEF:
            ctx->is_typedef = true;
            break;
         case CTN_AST_STORAGE_CLASS_STATIC:
            break;
         case CTN_AST_STORAGE_CLASS_GLOBAL:
            storage_class = CTN_STORAGE_CLASS_GLOBAL;
            break;
         case CTN_AST_STORAGE_CLASS_SHARED:
            storage_class = CTN_STORAGE_CLASS_SHARED;
            break;
         case CTN_AST_STORAGE_CLASS_PUSH_CONST:
            storage_class = CTN_STORAGE_CLASS_PUSH_CONST;
            break;
         case CTN_AST_STORAGE_CLASS_CONSTANT:
            storage_class = CTN_STORAGE_CLASS_CONSTANT;
            break;
         case CTN_AST_STORAGE_CLASS_TEMP:
            storage_class = CTN_STORAGE_CLASS_TEMP;
            break;
         case CTN_AST_STORAGE_CLASS_EXTERN:
            break;
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_ATTRIBUTE:
         /* todo checks */
         switch (spec->specifier.attrib_info.attrib) {
         case CTN_AST_ATTRIBUTE_COMPUTE_ENTRYPOINT:
            ctx->is_entrypoint = true;
            break;
         case CTN_AST_ATTRIBUTE_NIR_INTRINSIC:
            ctx->is_intrinsic = true;
            if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, spec->specifier.attrib_info.value,
                                                      &ctx->nir_op_index))
               ctn_err(spec, "NIR intrinsic attribute is not a constant expression");
            break;
         case CTN_AST_ATTRIBUTE_NIR_ALU:
            ctx->is_alu = true;
            if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, spec->specifier.attrib_info.value,
                                                      &ctx->nir_op_index))
               ctn_err(spec, "NIR ALU attribute is not a constant expression");
            break;
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_STRUCT:
         struct_info = &spec->specifier.struct_info;
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_NAME:
         ctx->type = (struct ctn_type *)u_symbol_table_find_symbol(ctx->ir_ctx->typedefs, spec->specifier.identifier);
         if (!ctx->type)
            ctn_err(spec, "unknown typedef name??? internal error");
         if (ctx->type->type_kind == CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER) {
            struct ctn_type *resolved =
               (struct ctn_type *)u_symbol_table_find_symbol(ctx->ir_ctx->structs, ctx->type->name);
            if (resolved)
               ctx->type = resolved;
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_QUALIFIER:
         switch (spec->specifier.qualifier) {
         case CTN_AST_TYPE_QUALIFIER_CONST:
            if (qualifiers & CTN_AST_TYPE_QUALIFIER_CONST) {
               ctn_err(spec, "Qualifiers specified twice");
            }
            qualifiers = (enum ctn_type_qualifier_flags)(qualifiers | CTN_TYPE_QUALIFIER_CONST);
            break;
         case CTN_AST_TYPE_QUALIFIER_RESTRICT:
            if (qualifiers & CTN_AST_TYPE_QUALIFIER_RESTRICT) {
               ctn_err(spec, "Qualifiers specified twice");
            }
            qualifiers = (enum ctn_type_qualifier_flags)(qualifiers | CTN_TYPE_QUALIFIER_RESTRICT);
            break;
         case CTN_AST_TYPE_QUALIFIER_VOLATILE:
            if (qualifiers & CTN_AST_TYPE_QUALIFIER_VOLATILE) {
               ctn_err(spec, "Qualifiers specified twice");
            }
            qualifiers = (enum ctn_type_qualifier_flags)(qualifiers | CTN_TYPE_QUALIFIER_VOLATILE);
            break;
         case CTN_AST_TYPE_QUALIFIER_INLINE:
            break;
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_BASIC:
         /* todo checks */
         is_basic = true;
         if (spec->specifier.basic_type.num_components > 1) {
            if (basic_info.num_components > 1 && basic_info.num_components != spec->specifier.basic_type.num_components)
               ctn_err(spec, "Conflicting component counts");
            basic_info.num_components = spec->specifier.basic_type.num_components;
         }
         switch (spec->specifier.basic_type.name) {
         case CTN_BASIC_TYPE_SIGNED:
            basic_info.is_explicit_signed = true;
            break;
         case CTN_BASIC_TYPE_UNSIGNED:
            basic_info.is_unsigned = true;
            break;
         case CTN_BASIC_TYPE_LONG:
            ++basic_info.num_longs;
            basic_info.basic_type = spec->specifier.basic_type.name;
            break;
         default:
            basic_info.basic_type = spec->specifier.basic_type.name;
            break;
         }
         break;
      case CTN_AST_TYPE_SPECIFIER_KIND_ENUM:
         if (spec->specifier.enum_info.enumerators) {
            uint64_t value = 0;
            for (struct ctn_ast_enumerator *enumerator = spec->specifier.enum_info.enumerators; enumerator;
                 enumerator = enumerator->next) {
               if (enumerator->value_expr) {
                  if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, enumerator->value_expr, &value))
                     ctn_err(spec, "Enum value is not constant");
               }
               uint64_t *val_storage = ctn_alloc<uint64_t>(ctx->ir_ctx->ir);
               *val_storage = value;
               if (u_symbol_table_add_symbol(ctx->ir_ctx->enum_constants, enumerator->identifier, val_storage) < 0)
                  ctn_err(ctx->decl_node, "Redeclaration of symbol %s", ctx->name);
               ++value;
            }
         }
         is_basic = true;
         basic_info.basic_type = CTN_BASIC_TYPE_INT;
         basic_info.is_unsigned = true;
         break;
      }
   }

   if (is_basic) {
      if (basic_info.basic_type == CTN_BASIC_TYPE_NONE || basic_info.basic_type == CTN_BASIC_TYPE_INT)
         basic_info.basic_type = basic_info.num_longs ? CTN_BASIC_TYPE_LONG : CTN_BASIC_TYPE_INT;

      switch (basic_info.basic_type) {
      case CTN_BASIC_TYPE_VOID:
         ctx->type = &ctx->ir_ctx->ir->void_type;
         break;
      case CTN_BASIC_TYPE_CHAR:
         ctx->type = ctn_char(ctx->ir_ctx->ir, basic_info.num_components, !basic_info.is_unsigned);
         break;
      case CTN_BASIC_TYPE_SHORT:
         ctx->type = ctn_short(ctx->ir_ctx->ir, basic_info.num_components, !basic_info.is_unsigned);
         break;
      case CTN_BASIC_TYPE_INT:
         ctx->type = ctn_int(ctx->ir_ctx->ir, basic_info.num_components, !basic_info.is_unsigned);
         break;
      case CTN_BASIC_TYPE_LONG:
         ctx->type = ctn_long(ctx->ir_ctx->ir, basic_info.num_components, !basic_info.is_unsigned);
         break;
      case CTN_BASIC_TYPE_HALF:
         ctx->type = ctn_half(ctx->ir_ctx->ir, basic_info.num_components);
         break;
      case CTN_BASIC_TYPE_FLOAT:
         ctx->type = ctn_float(ctx->ir_ctx->ir, basic_info.num_components);
         break;
      case CTN_BASIC_TYPE_DOUBLE:
         ctx->type = ctn_double(ctx->ir_ctx->ir, basic_info.num_components);
         break;
      case CTN_BASIC_TYPE_BOOL:
         ctx->type = ctn_bool(ctx->ir_ctx->ir, basic_info.num_components);
         break;
      case CTN_BASIC_TYPE_ANY:
         ctx->type = &ctx->ir_ctx->ir->any_type;
         break;
      default:
         assert(false);
         break;
      }
   }

   if (struct_info && struct_info->members) {
      ctx->type = ctn_alloc<struct ctn_type>(ctx->ir_ctx->ir);
      ctx->type->name =
         struct_info->identifier ? ctn_strdup(ctx->ir_ctx->ir, struct_info->identifier) : "<anonymous struct>";
      ctx->type->type_kind = CTN_TYPE_KIND_COMPOSITE;
      ctx->type->num_components = 1;
      exec_list_make_empty(&ctx->type->composite.members);

      struct ctn_ast_declaration_build_ctx struct_ctx = {
         .ir_ctx = ctx->ir_ctx,
         .cur_impl = ctx->cur_impl,
         .cur_func = ctx->cur_func,
         .bitcount = UINT32_MAX,
         .declaration_build_cb = ctn_emit_struct_member_declaration,
         .declaration_build_data = ctx->type,
      };
      for (struct ctn_ast_declaration_chain *member = struct_info->members; member; member = member->next)
         ctn_emit_declaration(&struct_ctx, member);

      uint32_t offset = 0;
      uint32_t max_align = 0;
      uint32_t glsl_type_index = 0;
      uint32_t bitfield_offset = 0;
      uint32_t bits_in_bitfield_unit = 0;
      foreach_list_typed (struct ctn_composite_member, member, member_link, &ctx->type->composite.members) {
         if (member->bit_count) {
            if (!bits_in_bitfield_unit) {
               /* first bitfield member */
               max_align = MAX2(member->type->align, max_align);
               offset = align(offset, member->type->align);
               bits_in_bitfield_unit = member->type->size * 8;
            } else if (bits_in_bitfield_unit != member->type->size * 8) {
               ctn_err(ctx->decl_node, "Bitfields of mixed-size types are not supported");
            }

            member->offset = offset;
            member->glsl_index = glsl_type_index;
            member->bit_offset = bitfield_offset;
            bitfield_offset += member->bit_count;
            if (bitfield_offset >= bits_in_bitfield_unit) {
               offset += member->type->size;
               bitfield_offset %= bits_in_bitfield_unit;
               ++glsl_type_index;
            }
            continue;
         } else if (bitfield_offset && bitfield_offset < bits_in_bitfield_unit) {
            /* this is a non-bitfield member after bitfield members, insert padding */
            offset += bits_in_bitfield_unit / 8;
            bitfield_offset = 0;
            bits_in_bitfield_unit = 0;
            ++glsl_type_index;
         }

         max_align = MAX2(member->type->align, max_align);
         offset = align(offset, member->type->align);
         member->offset = struct_info->is_union ? 0 : offset;
         member->glsl_index = glsl_type_index++;
         if (struct_info->is_union)
            offset = MAX2(offset, member->type->size);
         else
            offset += member->type->size;
      }

      if (!struct_info->is_union && bitfield_offset && bitfield_offset < bits_in_bitfield_unit) {
         /* padding if struct ended with a partial bitfield */
         offset += bits_in_bitfield_unit / 8;
      }

      ctx->type->align = max_align;
      ctx->type->size = ctx->type->index_stride = align(offset, max_align);

      if (struct_info->identifier) {
         if (u_symbol_table_add_symbol(ctx->ir_ctx->structs, struct_info->identifier, ctx->type))
            ctn_err(ctx->decl_node, "Redeclaration of symbol %s", ctx->name);
      }
   } else if (struct_info) {
      ctx->type = (struct ctn_type *)u_symbol_table_find_symbol(ctx->ir_ctx->structs, struct_info->identifier);
      if (!ctx->type) {
         ctx->type = ctn_alloc<struct ctn_type>(ctx->ir_ctx->ir);
         ctx->type->name = ctn_strdup(ctx->ir_ctx->ir, struct_info->identifier);
         ctx->type->type_kind = CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER;
      }
   }

   struct ctn_type *unqualified = ctx->type;
   if (qualifiers != CTN_TYPE_QUALIFIER_NONE) {
      if (ctx->type->qualifiers & qualifiers) {
         ctn_err(ctx->decl_node, "Qualifiers specified twice");
      }
      ctx->type = ctn_type_dup(ctx->ir_ctx->ir, ctx->type);
      ctx->type->qualifiers = (enum ctn_type_qualifier_flags)(ctx->type->qualifiers | qualifiers);
      ctx->type->unqualified_equivalent = unqualified;
   }

   if (storage_class != CTN_STORAGE_CLASS_UNKNOWN) {
      ctx->type = ctn_type_dup(ctx->ir_ctx->ir, ctx->type);
      ctx->type->storage_class = storage_class;
      ctx->type->unqualified_equivalent = unqualified;
   }
}

static void
ctn_emit_declarator(struct ctn_ast_declaration_build_ctx *ctx, struct ctn_ast_declarator *decl)
{
   if (!decl) {
      ctx->name = NULL;
      ctx->declaration_build_cb(ctx);
   }
   for (struct ctn_ast_declarator *declarator = decl; declarator; declarator = declarator->next) {
      ctx->bitcount = UINT32_MAX;
      if (declarator->initializer_expr) {
         ctx->init_expr = declarator->initializer_expr;
      }
      if (declarator->bitcount_expr) {
         uint64_t bitcountval;
         if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, declarator->bitcount_expr, &bitcountval))
            ctn_err(declarator, "Bit Count value is not constant");
         ctx->bitcount = bitcountval;
      }

      switch (declarator->decl_type) {
      case CTN_AST_DECLARATOR_TYPE_IDENTIFIER: {
         ctx->name = declarator->identifier;
         if (ctx->bitcount != UINT32_MAX && ctx->bitcount > ctx->type->size * 8)
            ctn_err(declarator, "Bit count exceeds number of bits in type");
         ctx->declaration_build_cb(ctx);
         break;
      }
      case CTN_AST_DECLARATOR_TYPE_POINTER: {
         struct ctn_ast_declaration_build_ctx pointee_ctx = *ctx;
         pointee_ctx.type = ctn_pointer_to(ctx->ir_ctx->ir, ctx->type);
         for (struct ctn_ast_type_specifier *qualifier = declarator->pointer.qualifiers; qualifier;
              qualifier = qualifier->next)
            ctn_emit_type_from_specifiers(&pointee_ctx, qualifier);
         ctn_emit_declarator(&pointee_ctx, declarator->pointer.pointee);
         break;
      }
      case CTN_AST_DECLARATOR_TYPE_ARRAY: {
         struct ctn_ast_declaration_build_ctx array_ctx = *ctx;
         uint64_t num_elems = 0;
         bool specialized_size = false;

         if (declarator->array.size_expr) {
            if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, declarator->array.size_expr, &num_elems)) {
               struct ctn_ast_statement_build_ctx size_stmt_ctx = {
                  .ir_ctx = ctx->ir_ctx,
                  .cur_impl = ctx->cur_impl,
                  .cur_func = ctx->cur_func,
                  .nir_b = ctx->ir_ctx->global_init_builder,
               };
               struct ctn_value res = ctn_emit_expression(&size_stmt_ctx, declarator->array.size_expr, false);
               struct ctn_def def = ctn_get_rvalue(&size_stmt_ctx, declarator->array.size_expr, &res);
               if (!ctn_types_compatible(ctn_long(ctx->ir_ctx->ir, 1, false), def.type))
                  ctn_err(declarator->array.size_expr, "Array size expression not of integer type");

               array_ctx.specialized_size = def;
               specialized_size = true;
            }
         } else {
            num_elems = 0;
         }

         array_ctx.type = ctn_array_of(ctx->ir_ctx->ir, specialized_size, num_elems, ctx->type);
         if (ctx->type->storage_class != CTN_STORAGE_CLASS_UNKNOWN) {
            struct ctn_type *unqualified = array_ctx.type;
            unqualified->array.elem_type = ctx->type->unqualified_equivalent;

            array_ctx.type = ctn_type_dup(ctx->ir_ctx->ir, unqualified);
            array_ctx.type->storage_class = ctx->type->storage_class;
            array_ctx.type->unqualified_equivalent = unqualified;
         }
         ctn_emit_declarator(&array_ctx, declarator->pointer.pointee);
         break;
      }
      case CTN_AST_DECLARATOR_TYPE_FUNCTION: {
         ctx->type->nir = ctn_type_to_nir(ctx->type);

         struct ctn_type *function_type = ctn_alloc<struct ctn_type>(ctx->ir_ctx->ir);
         function_type->name = "function";
         function_type->size = function_type->align = function_type->index_stride = 0;
         function_type->type_kind = CTN_TYPE_KIND_FUNCTION;
         function_type->function.return_type = ctx->type;
         function_type->function.impl = NULL;
         exec_list_make_empty(&function_type->function.parameters);
         ctx->type = function_type;

         struct ctn_ast_declaration_build_ctx function_ctx = *ctx;
         function_ctx.declaration_build_cb = ctn_emit_function_parameter_declaration;
         function_ctx.declaration_build_data = ctx->type;
         for (struct ctn_ast_declaration_chain *param = declarator->function.params; param; param = param->next)
            ctn_emit_declaration(&function_ctx, param);

         function_ctx = *ctx;
         ctn_emit_declarator(&function_ctx, declarator->function.child);
         break;
      }
      default:
         break;
      }
   }
}

static void
ctn_emit_declaration(struct ctn_ast_declaration_build_ctx *ctx, struct ctn_ast_declaration *decl)
{
   ctn_emit_type_from_specifiers(ctx, decl->declaration);
   ctn_emit_declarator(ctx, decl->declarator);
}

void
ctn_emit_local_declaration(struct ctn_ast_to_ir_ctx *ctx, struct nir_builder *b, struct ctn_function_impl *impl,
                           struct ctn_ast_declaration *decl)
{
   struct ctn_var_build_ctx var_ctx = {
      .ctn_list = &impl->locals,
      .nir_locals = impl->nir,
      .init_builder = b,
   };

   struct ctn_ast_declaration_build_ctx build_ctx = {
      .decl_node = decl,
      .ir_ctx = ctx,
      .cur_impl = impl,
      .cur_func = impl->function,
      .declaration_build_cb = ctn_emit_var_declaration,
      .declaration_build_data = &var_ctx,
   };

   ctn_emit_declaration(&build_ctx, decl);
}

void
ctn_emit_global_declaration(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_declaration *decl)
{
   struct ctn_var_build_ctx var_ctx = {
      .ctn_list = &ctx->ir->globals,
      .nir_globals = ctx->ir->shader,
      .init_builder = ctx->global_init_builder,
   };

   struct ctn_ast_declaration_build_ctx build_ctx = {
      .decl_node = decl,
      .ir_ctx = ctx,
      .cur_impl = ctx->global_init_impl,
      .bitcount = UINT32_MAX,
      .declaration_build_cb = ctn_emit_var_declaration,
      .declaration_build_data = &var_ctx,
   };

   ctn_emit_declaration(&build_ctx, decl);
}

static void
ctn_emit_function_definition_decl(struct ctn_ast_declaration_build_ctx *ctx)
{
   struct ctn_type **type = (struct ctn_type **)ctx->declaration_build_data;
   assert(ctx->type->type_kind == CTN_TYPE_KIND_FUNCTION);
   ctn_emit_nir_function_decl(ctx);
   *type = ctx->type;
}

struct ctn_type *
ctn_emit_function_declaration_for_definition(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_function_definition *def)
{
   struct ctn_type *function_type;

   struct ctn_ast_declaration_build_ctx build_ctx = {
      .decl_node = def,
      .ir_ctx = ctx,
      .declaration_build_cb = ctn_emit_function_definition_decl,
      .declaration_build_data = &function_type,
   };

   ctn_emit_declaration(&build_ctx, def->declaration);

   return function_type;
}

static void
ctn_emit_abstract_type(struct ctn_ast_declaration_build_ctx *ctx)
{
   ctx->type->nir = ctn_type_to_nir(ctx->type);
   struct ctn_type **dst = (struct ctn_type **)ctx->declaration_build_data;
   *dst = ctx->type;
}

struct ctn_type *
ctn_type_from_abstract_declaration(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_declaration *decl)
{
   struct ctn_type *dst;

   struct ctn_ast_declaration_build_ctx build_ctx = {
      .ir_ctx = ctx,
      .cur_impl = NULL,
      .cur_func = NULL,
      .declaration_build_cb = ctn_emit_abstract_type,
      .declaration_build_data = &dst,
   };

   ctn_emit_declaration(&build_ctx, decl);

   return dst;
}
