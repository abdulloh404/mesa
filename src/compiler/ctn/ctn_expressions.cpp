/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_expressions.h"
#include <stdarg.h>
#include "util/compiler.h"
#include "util/macros.h"
#include "ctn_emit_nir.h"
#include "ctn_types.h"
#include "ctn_declarations.h"
#include "nir_builder.h"

static struct ctn_value ctn_ast_store_to_value(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc,
                                                    struct ctn_value *store_to, struct ctn_def *store_from);

static nir_def *
ctn_emit_bitfield_load(nir_builder *b, struct ctn_value *load_from)
{
   nir_deref_instr *deref = nir_def_as_deref(load_from->def.nir);
   assert(deref->deref_type == nir_deref_type_struct);

   nir_def *member_value = nir_load_deref(b, deref);
   if (load_from->bit_offset + load_from->bit_count <= member_value->bit_size) {
      return nir_ubitfield_extract_imm(b, member_value, load_from->bit_offset, load_from->bit_count);
   } else {
      nir_deref_instr *next_member =
         nir_build_deref_struct(b, nir_def_as_deref(deref->parent.ssa), deref->strct.index + 1);
      nir_def *next_member_value = nir_load_deref(b, next_member);

      uint32_t low_bit_count = member_value->bit_size - load_from->bit_offset;
      uint32_t high_bit_count = load_from->bit_count - low_bit_count;

      nir_def *low_part = nir_ushr_imm(b, member_value, load_from->bit_offset);
      nir_def *high_part = nir_iand_imm(b, next_member_value, high_bit_count);
      return nir_ior(b, low_part, nir_ishl_imm(b, high_part, low_bit_count));
   }
}

static void
ctn_emit_bitfield_store(nir_builder *b, struct ctn_value *store_to, nir_def *val)
{
   nir_deref_instr *deref = nir_def_as_deref(store_to->def.nir);
   assert(deref->deref_type == nir_deref_type_struct);

   nir_def *member_value = nir_load_deref(b, deref);
   if (store_to->bit_offset + store_to->bit_count <= member_value->bit_size) {
      nir_def *result = nir_bitfield_insert_imm(b, member_value, val, store_to->bit_offset, store_to->bit_count);
      nir_store_deref(b, deref, result, 0x1);
   } else {
      nir_deref_instr *next_member =
         nir_build_deref_struct(b, nir_def_as_deref(deref->parent.ssa), deref->strct.index + 1);
      nir_def *next_member_value = nir_load_deref(b, next_member);

      uint32_t low_bit_count = member_value->bit_size - store_to->bit_offset;
      uint32_t high_bit_count = store_to->bit_count - low_bit_count;

      nir_def *low_bits = nir_iand_imm(b, val, (1u << low_bit_count) - 1);
      nir_def *high_bits = nir_ishr_imm(b, val, low_bit_count);
      nir_def *low_result = nir_bitfield_insert_imm(b, member_value, low_bits, store_to->bit_offset, low_bit_count);
      nir_def *high_result = nir_bitfield_insert_imm(b, next_member_value, high_bits, 0, high_bit_count);
      nir_store_deref(b, deref, low_result, 0x1);
      nir_store_deref(b, next_member, high_result, 0x1);
   }
}

struct ctn_def
ctn_get_rvalue(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc, struct ctn_value *value)
{
   struct ctn_def dst;
   if (!value->is_lvalue) {
      if (value->swizzle_comps) {
         dst.type = ctn_to_components(ctx->ir_ctx->ir, value->def.type, value->swizzle_comps);
         dst.nir = nir_swizzle(ctx->nir_b, value->def.nir, value->swizzle, value->swizzle_comps);
         return dst;
      }
      return value->def;
   }

   assert(!value->swizzle_comps);

   if (value->is_var) {
      assert(!value->bit_count);

      if (value->var->type->type_kind == CTN_TYPE_KIND_COMPOSITE)
         ctn_err(loc, "Cannot build rvalue of type %s", value->var->type->name);

      if (value->var->type->type_kind == CTN_TYPE_KIND_ARRAY) {
         nir_deref_instr *deref = nir_build_deref_var(ctx->nir_b, value->var->nir);
         deref = nir_build_deref_array_imm(ctx->nir_b, deref, 0);
         dst.nir = &deref->def;
         dst.type = ctn_pointer_to(ctx->ir_ctx->ir, value->var->type->array.elem_type);
      } else {
         dst.nir = nir_load_var(ctx->nir_b, value->var->nir);
         dst.type = value->var->type;
      }
   } else if (value->bit_count) {
      assert(!value->component_idx.nir && !value->swizzle_comps);
      dst.nir = ctn_emit_bitfield_load(ctx->nir_b, value);
      dst.type = value->def.type->pointer.pointee;
   } else {
      assert(value->def.type->type_kind == CTN_TYPE_KIND_POINTER);

      if (value->def.type->pointer.pointee->type_kind == CTN_TYPE_KIND_COMPOSITE ||
          value->def.type->pointer.pointee->size == 0)
         ctn_err(loc, "Cannot build rvalue of type %s", value->def.type->pointer.pointee->name);

      nir_deref_instr *deref = nir_def_as_deref(value->def.nir);

      if (value->def.type->pointer.pointee->type_kind == CTN_TYPE_KIND_ARRAY) {
         deref = nir_build_deref_array_imm(ctx->nir_b, deref, 0);
         dst.nir = &deref->def;
         dst.type = ctn_pointer_to(ctx->ir_ctx->ir, value->def.type->pointer.pointee->array.elem_type);
      } else {
         dst.nir = nir_load_deref(ctx->nir_b, deref);
         dst.type = value->def.type->pointer.pointee;

         if (dst.type->type_kind == CTN_TYPE_KIND_POINTER) {
            nir_variable_mode modes = ctn_deref_modes_for_type(dst.type);
            nir_deref_instr *cast = nir_build_deref_cast(ctx->nir_b, dst.nir, modes, dst.type->pointer.pointee->nir,
                                                         dst.type->pointer.pointee->index_stride);
            dst.nir = &cast->def;
         }
      }
   }

   if (value->component_idx.nir) {
      dst.type = ctn_to_components(ctx->ir_ctx->ir, dst.type, 1);
      dst.nir = nir_vector_extract(ctx->nir_b, dst.nir, value->component_idx.nir);
   }

   return dst;
}

struct ctn_type *
ctn_typeof_value(struct ctn_ast_to_ir_ctx *ctx, const struct ctn_value *val)
{
   if (val->is_var)
      return val->var->type;
   else if (val->is_lvalue)
      return val->def.type->pointer.pointee;
   else if (val->swizzle_comps)
      return ctn_to_components(ctx->ir, val->def.type, val->swizzle_comps);
   else if (val->component_idx.nir)
      return ctn_to_components(ctx->ir, val->def.type, 1);
   else
      return val->def.type;
}

struct ctn_value
ctn_assign_values(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc, struct ctn_value *lhs,
                 struct ctn_value *rhs, bool allow_assign_to_const)
{
   struct ctn_value result = {};

   if (!lhs->is_lvalue)
      ctn_err(loc, "cannot assign to rvalue");

   struct ctn_type *lhs_type = ctn_typeof_value(ctx->ir_ctx, lhs);
   struct ctn_type *rhs_type = ctn_typeof_value(ctx->ir_ctx, rhs);

   if (!allow_assign_to_const && (lhs_type->qualifiers & CTN_TYPE_QUALIFIER_CONST))
      ctn_err(loc, "cannot assign to const");

   bool use_copy_deref = false;
   if (rhs->is_lvalue && !rhs->component_idx.nir && !rhs->swizzle_comps) {
      if (!ctn_types_compatible(lhs_type, rhs_type))
         ctn_err(loc, "Cannot assign %s to %s", rhs_type->name, lhs_type->name);
      use_copy_deref = rhs_type->type_kind == CTN_TYPE_KIND_COMPOSITE || rhs_type->type_kind == CTN_TYPE_KIND_ARRAY;
   }

   if (use_copy_deref) {
      nir_deref_instr *lhs_deref =
         lhs->is_var ? nir_build_deref_var(ctx->nir_b, lhs->var->nir) : nir_def_as_deref(lhs->def.nir);
      nir_deref_instr *rhs_deref =
         rhs->is_var ? nir_build_deref_var(ctx->nir_b, rhs->var->nir) : nir_def_as_deref(rhs->def.nir);
      nir_copy_deref(ctx->nir_b, lhs_deref, rhs_deref);
      result = *lhs;
   } else {
      struct ctn_def rhs_def = ctn_get_rvalue(ctx, loc, rhs);
      result = ctn_ast_store_to_value(ctx, loc, lhs, &rhs_def);
   }
   return result;
}

static struct ctn_def
ctn_do_typecast(struct ctn_nir_program *prog, struct ctn_ast_node *loc, struct nir_builder *b,
                struct ctn_type *dst_type, struct ctn_def src)
{
   struct ctn_def dst;
   dst.type = dst_type;

   uint32_t dst_bit_size = (dst_type->size / dst_type->num_components) * 8;

   if (ctn_types_same(dst_type, src.type) ||
       (dst_type->type_kind == CTN_TYPE_KIND_INTEGER && dst_type->size == 8 && dst_type->num_components == 1 &&
        src.type->type_kind == CTN_TYPE_KIND_POINTER)) {
      dst.nir = nir_mov(b, src.nir);
   } else if (dst_type->type_kind == CTN_TYPE_KIND_POINTER && src.type->type_kind == CTN_TYPE_KIND_ARRAY &&
              ctn_types_same(dst_type->pointer.pointee, src.type->array.elem_type)) {
      nir_deref_instr *deref = nir_def_as_deref(src.nir);
      deref = nir_build_deref_array_imm(b, deref, 0);
      dst.nir = &deref->def;
   } else if ((dst_type->type_kind == CTN_TYPE_KIND_INTEGER && dst_type->basic.is_bool &&
               src.type->type_kind == CTN_TYPE_KIND_POINTER)) {
      dst.nir = nir_i2b(b, src.nir);
   } else {
      dst.nir = NULL;
      if (dst_type->type_kind == CTN_TYPE_KIND_INTEGER && src.type->type_kind == CTN_TYPE_KIND_INTEGER) {
         if (dst_type->basic.is_bool)
            dst.nir = nir_i2b(b, src.nir);
         else if (src.type->basic.is_bool)
            dst.nir = nir_b2iN(b, src.nir, dst_bit_size);
         else if (src.type->basic.is_signed)
            dst.nir = nir_i2iN(b, src.nir, dst_bit_size);
         else
            dst.nir = nir_u2uN(b, src.nir, dst_bit_size);
      } else if (dst_type->type_kind == CTN_TYPE_KIND_FLOAT && src.type->type_kind == CTN_TYPE_KIND_INTEGER) {
         if (src.type->basic.is_signed)
            dst.nir = nir_i2fN(b, src.nir, dst_bit_size);
         else
            dst.nir = nir_u2fN(b, src.nir, dst_bit_size);
      } else if (dst_type->type_kind == CTN_TYPE_KIND_INTEGER && src.type->type_kind == CTN_TYPE_KIND_FLOAT) {
         if (dst_type->basic.is_bool)
            dst.nir = nir_i2b(b, src.nir);
         else if (src.type->basic.is_signed)
            dst.nir = nir_f2iN(b, src.nir, dst_bit_size);
         else
            dst.nir = nir_f2uN(b, src.nir, dst_bit_size);
      } else if (dst_type->type_kind == CTN_TYPE_KIND_FLOAT && src.type->type_kind == CTN_TYPE_KIND_FLOAT) {
         dst.nir = nir_f2fN(b, src.nir, dst_bit_size);
      }

      if (dst_type->num_components != src.type->num_components) {
         if (dst_type->type_kind == CTN_TYPE_KIND_INTEGER && dst_type->basic.is_bool &&
             src.type->type_kind == CTN_TYPE_KIND_INTEGER && src.type->basic.is_bool && dst_type->num_components == 1) {
            nir_def *result = nir_channel(b, dst.nir ? dst.nir : src.nir, 0);
            for (unsigned i = 1; i < src.nir->num_components; ++i)
               result = nir_iand(b, result, nir_channel(b, dst.nir ? dst.nir : src.nir, i));
            dst.nir = result;
         } else {
            if (src.type->num_components != 1)
               ctn_err(loc, "Cannot convert from %s to %s", src.type->name, dst_type->name);
            unsigned swizzle[NIR_MAX_VEC_COMPONENTS] = {0};
            dst.nir = nir_swizzle(b, dst.nir ? dst.nir : src.nir, swizzle, dst_type->num_components);
         }
      }

      if ((dst_type->type_kind == CTN_TYPE_KIND_POINTER && src.type->type_kind == CTN_TYPE_KIND_INTEGER) ||
          (dst_type->type_kind == CTN_TYPE_KIND_POINTER && src.type->type_kind == CTN_TYPE_KIND_POINTER)) {
         nir_deref_instr *cast =
            nir_build_deref_cast(b, src.nir, ctn_deref_modes_for_type(dst_type), dst_type->pointer.pointee->nir,
                                 dst_type->pointer.pointee->index_stride);
         dst.nir = &cast->def;
      } else if (!dst.nir) {
         ctn_err(loc, "Cannot convert from %s to %s", src.type->name, dst_type->name);
      }
   }
   return dst;
}

static void
ctn_zero_initialize_type(struct ctn_ast_statement_build_ctx *stmt_ctx, nir_deref_instr *deref, struct ctn_type *type)
{
   switch (type->type_kind) {
   case CTN_TYPE_KIND_INTEGER:
      if (type->basic.is_bool) {
         nir_store_deref(stmt_ctx->nir_b, deref, nir_imm_false(stmt_ctx->nir_b), (1u << type->num_components) - 1);
         break;
      }
      FALLTHROUGH;
   case CTN_TYPE_KIND_POINTER:
   case CTN_TYPE_KIND_FLOAT:
      nir_store_deref(stmt_ctx->nir_b, deref,
                      nir_imm_zero(stmt_ctx->nir_b, type->num_components, type->size / type->num_components * 8),
                      (1u << type->num_components) - 1);
      break;
   case CTN_TYPE_KIND_COMPOSITE:
      foreach_list_typed (struct ctn_composite_member, member, member_link, &type->composite.members) {
         ctn_zero_initialize_type(stmt_ctx, nir_build_deref_struct(stmt_ctx->nir_b, deref, member->glsl_index),
                                  member->type);
      }
      break;
   case CTN_TYPE_KIND_ARRAY:
      for (uint64_t i = 0; i < type->array.elems; ++i) {
         ctn_zero_initialize_type(stmt_ctx, nir_build_deref_array_imm(stmt_ctx->nir_b, deref, i),
                                  type->array.elem_type);
      }
      break;
   default:
      assert(false);
   }
}

static void
ctn_emit_designated_init(struct ctn_ast_statement_build_ctx *stmt_ctx,
                         struct ctn_ast_designated_initializer_expression *expr, nir_deref_instr *dst_deref,
                         struct ctn_type *type)
{
   if (type->type_kind != CTN_TYPE_KIND_COMPOSITE && type->type_kind != CTN_TYPE_KIND_ARRAY &&
       type->num_components == 1)
      ctn_err(expr, "Cannot use designated initializer on type %s", type->name);

   if (type->num_components > 1 || type->type_kind == CTN_TYPE_KIND_ARRAY) {
      nir_def **vec_defs = new nir_def *[type->num_components];
      uint32_t comp_index = 0;
      for (struct ctn_ast_designated_initializer_expression *comp = expr; comp;
           comp = (struct ctn_ast_designated_initializer_expression *)comp->next) {
         if (type->type_kind == CTN_TYPE_KIND_ARRAY && comp_index >= type->array.elems)
            ctn_err(expr, "Too many elements in designated initializer");
         if (type->type_kind != CTN_TYPE_KIND_ARRAY && comp_index >= type->num_components)
            ctn_err(expr, "Too many elements in designated initializer");
         if (comp->target_member_name)
            ctn_err(expr, "Cannot have member names in array/vector designated initializer");

         if (comp->initializer->expr_type == CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER) {
            /* If this is hit, we're trying to init a component of a vector type (aka scalar) for which a
             * designated initializer isn't valid.
             */
            if (type->type_kind != CTN_TYPE_KIND_ARRAY)
               ctn_err(expr, "Cannot use nested designated intializer for type %s", type->name);
            nir_deref_instr *deref = nir_build_deref_array_imm(stmt_ctx->nir_b, dst_deref, comp_index);
            ctn_emit_designated_init(stmt_ctx, (struct ctn_ast_designated_initializer_expression *)comp->initializer,
                                     deref, type->array.elem_type);
            ++comp_index;
            continue;
         }

         struct ctn_value init_res = ctn_emit_expression(stmt_ctx, comp->initializer, true);

         if (type->type_kind == CTN_TYPE_KIND_ARRAY) {
            struct ctn_type *init_type = ctn_typeof_value(stmt_ctx->ir_ctx, &init_res);

            if (!ctn_types_compatible(type->array.elem_type, init_type))
               ctn_err(comp->initializer, "Cannot convert designated initializer type %s to %s", init_type->name,
                       type->array.elem_type->name);
            nir_deref_instr *deref = nir_build_deref_array_imm(stmt_ctx->nir_b, dst_deref, comp_index);

            struct ctn_value assign_lhs = {
               .is_lvalue = true,
               .def =
                  {
                     .nir = &deref->def,
                     .type = ctn_pointer_to(stmt_ctx->ir_ctx->ir, type->array.elem_type),
                  },
            };

            ctn_assign_values(stmt_ctx, comp->initializer, &assign_lhs, &init_res, true);
         } else {
            struct ctn_def init_def = ctn_get_rvalue(stmt_ctx, comp->initializer, &init_res);
            if (!ctn_types_compatible(ctn_to_components(stmt_ctx->ir_ctx->ir, type, 1), init_def.type))
               ctn_err(comp->initializer, "Cannot convert designated initializer type %s to %s", init_def.type->name,
                       ctn_to_components(stmt_ctx->ir_ctx->ir, type, 1)->name);
            vec_defs[comp_index] = init_def.nir;
         }
         ++comp_index;
      }

      if (type->num_components > 1) {
         for (uint32_t i = comp_index; i < type->num_components; ++i)
            vec_defs[i] = nir_imm_zero(stmt_ctx->nir_b, 1, type->size / type->num_components * 8);
         nir_store_deref(stmt_ctx->nir_b, dst_deref, nir_vec(stmt_ctx->nir_b, vec_defs, type->num_components),
                         (1u << type->num_components) - 1);
      }
   } else {
      struct ctn_composite_member *ir_member =
         exec_node_data_head(struct ctn_composite_member, &type->composite.members, member_link);
      for (struct ctn_ast_designated_initializer_expression *member = expr; member;
           member = (struct ctn_ast_designated_initializer_expression *)member->next) {
         if (member->target_member_name) {
            for (struct ctn_ast_designated_initializer_expression *other =
                    (struct ctn_ast_designated_initializer_expression *)member->next;
                 other; other = (struct ctn_ast_designated_initializer_expression *)other->next) {
               if (!other->target_member_name)
                  ctn_err(other, "Cannot mix member-name and unnamed designated initializers");
               if (!strcmp(member->target_member_name, other->target_member_name))
                  ctn_err(other, "Duplicate members in designated initializer");
            }

            ir_member = ctn_find_composite_member(type, member->target_member_name);
            if (!ir_member)
               ctn_err(member, "Unknown member in designated initializer");
         } else if (member->next &&
                    ((struct ctn_ast_designated_initializer_expression *)member->next)->target_member_name) {
            ctn_err(member->next, "Cannot mix named and unnamed designated initializers");
         }

         if (member->initializer->expr_type == CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER) {
            nir_deref_instr *deref = nir_build_deref_struct(stmt_ctx->nir_b, dst_deref, ir_member->glsl_index);
            ctn_emit_designated_init(stmt_ctx, (struct ctn_ast_designated_initializer_expression *)member->initializer,
                                     deref, ir_member->type);
            ir_member = exec_node_data_next(struct ctn_composite_member, ir_member, member_link);
            continue;
         }

         struct ctn_value init_res = ctn_emit_expression(stmt_ctx, member->initializer, true);
         nir_deref_instr *deref = nir_build_deref_struct(stmt_ctx->nir_b, dst_deref, ir_member->glsl_index);
         struct ctn_value bitfield_result = {
            .is_lvalue = true,
            .is_var = false,
            .bit_offset = ir_member->bit_offset,
            .bit_count = ir_member->bit_count,
            .def =
               {
                  .nir = &deref->def,
                  .type = ctn_pointer_to(stmt_ctx->ir_ctx->ir, ir_member->type),
               },
         };

         ctn_assign_values(stmt_ctx, member->initializer, &bitfield_result, &init_res, true);
         ir_member = exec_node_data_next(struct ctn_composite_member, ir_member, member_link);
      }
   }
}

struct ctn_def
ctn_emit_condition(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_expression *condition)
{
   struct ctn_value cond_res = ctn_emit_expression(ctx, condition, true);
   struct ctn_def cond = ctn_get_rvalue(ctx, condition, &cond_res);

   cond = ctn_do_typecast(ctx->ir_ctx->ir, condition, ctx->nir_b, ctn_bool(ctx->ir_ctx->ir, 1), cond);
   return cond;
}

static struct ctn_value
ctn_ast_store_to_value(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc,
                        struct ctn_value *store_to, struct ctn_def *store_from)
{
   struct ctn_value dst = {};
   struct ctn_type *dst_type;
   ctn_def stored_val = *store_from;

   assert(store_to->is_lvalue);
   assert(store_to->swizzle_comps == 0);

   if (store_to->component_idx.nir) {
      nir_def *val;
      if (store_to->is_var) {
         dst_type = ctn_to_components(ctx->ir_ctx->ir, store_to->var->type, 1);

         val = nir_load_var(ctx->nir_b, store_to->var->nir);
      } else {
         dst_type = ctn_to_components(ctx->ir_ctx->ir, store_to->def.type->pointer.pointee, 1);

         val = nir_load_deref(ctx->nir_b, nir_def_as_deref(store_to->def.nir));
      }

      if (!ctn_types_compatible(dst_type, stored_val.type))
         ctn_err(loc, "Cannot store %s to %s", stored_val.type->name, dst_type->name);
      if (ctn_should_promote_types(dst_type, stored_val.type))
         stored_val = ctn_do_typecast(ctx->ir_ctx->ir, loc, ctx->nir_b, dst_type, stored_val);

      stored_val.nir = nir_vector_insert(ctx->nir_b, val, stored_val.nir, store_to->component_idx.nir);
      dst.component_idx = store_to->component_idx;
   } else {
      if (store_to->is_var)
         dst_type = store_to->var->type;
      else
         dst_type = store_to->def.type->pointer.pointee;
   }

   if (!ctn_types_compatible(dst_type, stored_val.type))
      ctn_err(loc, "Cannot store %s to %s", stored_val.type->name, dst_type->name);
   if (ctn_should_promote_types(dst_type, stored_val.type))
      stored_val = ctn_do_typecast(ctx->ir_ctx->ir, loc, ctx->nir_b, dst_type, stored_val);

   if (store_to->is_var) {
      nir_store_var(ctx->nir_b, store_to->var->nir, stored_val.nir, (1u << stored_val.nir->num_components) - 1);
      dst.is_lvalue = true;
      dst.is_var = true;
      dst.var = store_to->var;
   } else if (store_to->bit_count) {
      ctn_emit_bitfield_store(ctx->nir_b, store_to, stored_val.nir);

      dst.is_lvalue = true;
      dst.is_var = false;
      dst.def = store_to->def;
   } else {
      nir_store_deref(ctx->nir_b, nir_def_as_deref(store_to->def.nir), stored_val.nir,
                      (1u << stored_val.nir->num_components) - 1);
      dst.is_lvalue = true;
      dst.is_var = false;
      dst.def = store_to->def;
   }
   return dst;
}

static struct ctn_value
ctn_emit_primary_expr(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_primary_expression *expr)
{
   struct ctn_value result = {};

   switch (expr->primary_type) {
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_IDENTIFIER: {
      uint64_t *enum_value;
      enum_value = (uint64_t *)u_symbol_table_find_symbol(ctx->ir_ctx->enum_constants, expr->primary_expr.identifier);
      if (enum_value) {
         nir_def *def = nir_imm_int(ctx->nir_b, *enum_value);

         result.is_lvalue = false;
         result.is_var = false;
         result.def.nir = def;
         result.def.type = ctn_int(ctx->ir_ctx->ir, 1, false);
         return result;
      }
      struct ctn_variable *var;
      var = (struct ctn_variable *)u_symbol_table_find_symbol(ctx->ir_ctx->variables, expr->primary_expr.identifier);
      if (!var)
         ctn_err(expr, "Unknown identifier %s", expr->primary_expr.identifier);
      result.is_lvalue = true;
      result.is_var = true;
      result.var = var;
      break;
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_INT: {
      nir_def *def = nir_imm_int(ctx->nir_b, expr->primary_expr.literal_integer);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_int(ctx->ir_ctx->ir, 1, true);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_UINT: {
      nir_def *def = nir_imm_int(ctx->nir_b, expr->primary_expr.literal_integer);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_int(ctx->ir_ctx->ir, 1, false);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_LONG: {
      nir_def *def = nir_imm_int64(ctx->nir_b, expr->primary_expr.literal_integer);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_long(ctx->ir_ctx->ir, 1, true);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_ULONG: {
      nir_def *def = nir_imm_int64(ctx->nir_b, expr->primary_expr.literal_integer);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_long(ctx->ir_ctx->ir, 1, false);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_HALF: {
      nir_def *def = nir_imm_float16(ctx->nir_b, expr->primary_expr.literal_float);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_half(ctx->ir_ctx->ir, 1);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_FLOAT: {
      nir_def *def = nir_imm_float(ctx->nir_b, expr->primary_expr.literal_float);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_float(ctx->ir_ctx->ir, 1);
      return result;
   }
   case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_DOUBLE: {
      nir_def *def = nir_imm_double(ctx->nir_b, expr->primary_expr.literal_float);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = def;
      result.def.type = ctn_double(ctx->ir_ctx->ir, 1);
      return result;
   }
   }
   default:
      assert(false);
   }

   return result;
}

static struct ctn_value
ctn_emit_unary_op(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_unary_op_expression *expr)
{
   struct ctn_value result = {};
   struct ctn_def rval;

   struct ctn_value target_val = ctn_emit_expression(ctx, expr->target, true);
   if (expr->op != CTN_AST_UNARY_OP_ADDRESS && expr->op != CTN_AST_UNARY_OP_MEMBER_ACCESS) {
      rval = ctn_get_rvalue(ctx, expr->target, &target_val);
   }

   switch (expr->op) {
   case CTN_AST_UNARY_OP_ADDRESS: {
      if (!target_val.is_lvalue)
         ctn_err(expr, "Cannot take address of rvalue");
      if (target_val.is_var) {
         nir_deref_instr *instr = nir_build_deref_var(ctx->nir_b, target_val.var->nir);
         result.is_lvalue = false;
         result.is_var = false;
         result.def.type = ctn_pointer_to(ctx->ir_ctx->ir, target_val.var->type);
         result.def.nir = &instr->def;
      } else {
         result = target_val;
         result.is_lvalue = false;
      }
      return result;
   }
   case CTN_AST_UNARY_OP_DEREF: {
      nir_deref_instr *cast =
         nir_build_deref_cast(ctx->nir_b, rval.nir, ctn_deref_modes_for_type(rval.type),
                              rval.type->pointer.pointee->nir, rval.type->pointer.pointee->index_stride);
      rval.nir = &cast->def;
      result.is_lvalue = true;
      result.is_var = false;
      result.def = rval;
      return result;
   }
   case CTN_AST_UNARY_OP_NOT:
   case CTN_AST_UNARY_OP_LOGICAL_NOT: {
      result.is_lvalue = false;
      result.is_var = false;
      result.def.type = rval.type;
      result.def.nir = nir_inot(ctx->nir_b, rval.nir);
      return result;
   }
   case CTN_AST_UNARY_OP_MINUS: {
      result.is_lvalue = false;
      result.is_var = false;
      result.def.type = rval.type;
      if (rval.type->type_kind == CTN_TYPE_KIND_FLOAT)
         result.def.nir = nir_fneg(ctx->nir_b, rval.nir);
      else
         result.def.nir = nir_ineg(ctx->nir_b, rval.nir);
      return result;
   }
   case CTN_AST_UNARY_OP_PLUS: {
      result.is_lvalue = false;
      result.is_var = false;
      result.def = rval;
      return result;
   }
   case CTN_AST_UNARY_OP_INCREMENT:
   case CTN_AST_UNARY_OP_DECREMENT: {
      nir_def *imm =
         nir_imm_intN_t(ctx->nir_b, expr->op == CTN_AST_UNARY_OP_INCREMENT ? 1ll : -1ll, rval.nir->bit_size);
      if (rval.type->type_kind != CTN_TYPE_KIND_INTEGER) {
         if (rval.type->type_kind == CTN_TYPE_KIND_POINTER)
            imm = nir_imul_imm_nuw(ctx->nir_b, imm, rval.type->pointer.pointee->index_stride);
         else
            ctn_err(expr, "Cannot apply increment/decrement operator on type %s", rval.type->name);
      } else if (rval.type->num_components > 1) {
         unsigned swizzle[NIR_MAX_VEC_COMPONENTS] = {0};
         imm = nir_swizzle(ctx->nir_b, imm, swizzle, rval.type->num_components);
      }

      struct ctn_def def;
      def.type = rval.type;
      def.nir = nir_iadd(ctx->nir_b, rval.nir, imm);
      result = ctn_ast_store_to_value(ctx, expr, &target_val, &def);
      if (expr->parameters.incdec.postfix) {
         result.is_lvalue = false;
         result.is_var = false;
         result.def = rval;
      }
      return result;
   }
   case CTN_AST_UNARY_OP_TYPECAST: {
      struct ctn_type *dst = ctn_type_from_abstract_declaration(ctx->ir_ctx, expr->parameters.cast.target_type);
      struct ctn_def res = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, dst, rval);
      result.is_lvalue = false;
      result.is_var = false;
      result.def = res;
      break;
   }
   case CTN_AST_UNARY_OP_SIZEOF: {
      struct ctn_type *dst = ctn_type_from_abstract_declaration(ctx->ir_ctx, expr->parameters.cast.target_type);
      result.is_lvalue = false;
      result.is_var = false;
      result.def.type = ctn_long(ctx->ir_ctx->ir, 1, false);
      result.def.nir = nir_imm_int64(ctx->nir_b, dst->size);
      break;
   }
   case CTN_AST_UNARY_OP_MEMBER_ACCESS: {
      ctn_type *target_type = ctn_typeof_value(ctx->ir_ctx, &target_val);
      bool is_vector = target_type->num_components > 1;

      if (is_vector) {
         const char *xyzw_swizzle = "xyzw";
         const char *long_swizzles = "abcdefghijklmnop";

         result.swizzle_comps = strlen(expr->parameters.member_access.member_identifier);
         if (result.swizzle_comps >= NIR_MAX_VEC_COMPONENTS)
            ctn_err(expr, "Swizzle too long");

         for (uint32_t i = 0; i < result.swizzle_comps; ++i) {
            char component_id = expr->parameters.member_access.member_identifier[i];
            unsigned int comp_index = 0;
            for (; comp_index < NIR_MAX_VEC_COMPONENTS; ++comp_index) {
               if (comp_index < 4 && component_id == xyzw_swizzle[comp_index])
                  break;
               if (component_id == long_swizzles[comp_index])
                  break;
            }

            if (comp_index >= NIR_MAX_VEC_COMPONENTS)
               ctn_err(expr, "Unrecognized swizzle letter \'%c\'", component_id);

            result.swizzle[i] = comp_index;
         }

         /* For now, swizzles are rvalues only and assigning to swizzles is not supported. */
         result.is_lvalue = false;
         result.is_var = false;
         result.def = ctn_get_rvalue(ctx, expr->target, &target_val);
         return result;
      }

      if (!target_val.is_lvalue) {
         ctn_err(expr, "Cannot reference member of non-composite type %s", target_val.def.type->name);
      }

      struct ctn_def struct_def;
      if (target_val.is_var) {
         nir_deref_instr *deref = nir_build_deref_var(ctx->nir_b, target_val.var->nir);

         struct_def.type = ctn_pointer_to(ctx->ir_ctx->ir, target_val.var->type);
         struct_def.nir = &deref->def;
      } else {
         struct_def = target_val.def;
      }

      if (struct_def.type->type_kind != CTN_TYPE_KIND_POINTER ||
          struct_def.type->pointer.pointee->type_kind != CTN_TYPE_KIND_COMPOSITE)
         ctn_err(expr, "Cannot reference member of non-composite type %s", struct_def.type->name);

      struct ctn_composite_member *member = NULL;
      foreach_list_typed (struct ctn_composite_member, candidate, member_link,
                          &struct_def.type->pointer.pointee->composite.members) {
         if (strcmp(candidate->name, expr->parameters.member_access.member_identifier))
            continue;
         member = candidate;
         break;
      }

      if (!member)
         ctn_err(expr, "Attempting to reference nonexistent member \"%s\"",
                 expr->parameters.member_access.member_identifier);

      nir_deref_instr *instr = nir_build_deref_struct(ctx->nir_b, nir_def_as_deref(struct_def.nir), member->glsl_index);
      result.is_lvalue = true;
      result.is_var = false;
      if (member->bit_count) {
         result.bit_offset = member->bit_offset;
         result.bit_count = member->bit_count;
      }
      result.def.type = ctn_pointer_to(ctx->ir_ctx->ir, member->type);
      result.def.nir = &instr->def;
      break;
   }
   }
   return result;
}

static struct ctn_type *
ctn_check_pointer_op(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_node *loc, struct ctn_def *lhs,
                     struct ctn_def *rhs, enum ctn_ast_binary_op op)
{
   if (lhs->type->type_kind != CTN_TYPE_KIND_POINTER && rhs->type->type_kind != CTN_TYPE_KIND_POINTER)
      return NULL;

   switch (op) {
   case CTN_AST_BINARY_OP_EQUALS:
   case CTN_AST_BINARY_OP_NOT_EQUALS:
      break;
   case CTN_AST_BINARY_OP_ADD:
   case CTN_AST_BINARY_OP_SUBTRACT:
      if (lhs->type->type_kind == CTN_TYPE_KIND_POINTER && rhs->type->type_kind == CTN_TYPE_KIND_POINTER)
         ctn_err(loc, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);
      break;
   case CTN_AST_BINARY_OP_ADD_ASSIGN:
   case CTN_AST_BINARY_OP_SUBTRACT_ASSIGN:
      if (lhs->type->type_kind != CTN_TYPE_KIND_POINTER || rhs->type->type_kind == CTN_TYPE_KIND_POINTER)
         ctn_err(loc, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);
      break;
   default:
      ctn_err(loc, "Unsupported operation on pointers");
   }

   struct ctn_type *result_type = NULL;

   struct ctn_type *uint64_type = ctn_long(ctx->ir_ctx->ir, 1, false);
   if (lhs->type->type_kind != CTN_TYPE_KIND_POINTER) {
      if (!ctn_types_compatible(uint64_type, lhs->type))
         ctn_err(loc, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);

      if (ctn_should_promote_types(uint64_type, lhs->type))
         *lhs = ctn_do_typecast(ctx->ir_ctx->ir, loc, ctx->nir_b, uint64_type, *lhs);
      if (rhs->type->pointer.pointee->index_stride > 0 && op != CTN_AST_BINARY_OP_EQUALS &&
          op != CTN_AST_BINARY_OP_NOT_EQUALS)
         lhs->nir = nir_imul_imm(ctx->nir_b, lhs->nir, rhs->type->pointer.pointee->index_stride);

      result_type = rhs->type;
   }

   if (rhs->type->type_kind != CTN_TYPE_KIND_POINTER) {
      if (!ctn_types_compatible(uint64_type, rhs->type))
         ctn_err(loc, "Cannot perform operation with operands %s and %s", rhs->type->name, rhs->type->name);

      if (ctn_should_promote_types(uint64_type, rhs->type))
         *rhs = ctn_do_typecast(ctx->ir_ctx->ir, loc, ctx->nir_b, uint64_type, *rhs);
      if (lhs->type->pointer.pointee->index_stride > 0 && op != CTN_AST_BINARY_OP_EQUALS &&
          op != CTN_AST_BINARY_OP_NOT_EQUALS)
         rhs->nir = nir_imul_imm(ctx->nir_b, rhs->nir, lhs->type->pointer.pointee->index_stride);

      result_type = lhs->type;
   }

   if (op == CTN_AST_BINARY_OP_EQUALS || op == CTN_AST_BINARY_OP_NOT_EQUALS)
      result_type = ctn_bool(ctx->ir_ctx->ir, 1);

   return result_type;
}

struct ctn_binop_type_info {
   struct ctn_type *result;
   struct ctn_type *op_type;
};

static struct ctn_binop_type_info
ctn_ast_prepare_binop(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_binary_op_expression *expr,
                      struct ctn_def *lhs, struct ctn_def *rhs)
{
   struct ctn_type *result_type = ctn_check_pointer_op(ctx, expr, lhs, rhs, expr->op);
   if (result_type)
      return {result_type, result_type};

   switch (expr->op) {
   case CTN_AST_BINARY_OP_MULTIPLY:
   case CTN_AST_BINARY_OP_DIVIDE:
   case CTN_AST_BINARY_OP_REMAINDER:
   case CTN_AST_BINARY_OP_ADD:
   case CTN_AST_BINARY_OP_SUBTRACT:
   case CTN_AST_BINARY_OP_LSHIFT:
   case CTN_AST_BINARY_OP_RSHIFT:
   case CTN_AST_BINARY_OP_BITAND:
   case CTN_AST_BINARY_OP_BITXOR:
   case CTN_AST_BINARY_OP_BITOR:
      if (ctn_types_compatible(lhs->type, rhs->type) && lhs->type->type_kind != CTN_TYPE_KIND_ANY) {
         if (ctn_should_promote_types(lhs->type, rhs->type))
            *rhs = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, lhs->type, *rhs);
         return {lhs->type, lhs->type};
      } else if (ctn_types_compatible(rhs->type, lhs->type) && rhs->type->type_kind != CTN_TYPE_KIND_ANY) {
         if (ctn_should_promote_types(rhs->type, lhs->type))
            *lhs = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, rhs->type, *lhs);
         return {rhs->type, rhs->type};
      } else {
         ctn_err(expr, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);
      }
      break;
   case CTN_AST_BINARY_OP_LESS:
   case CTN_AST_BINARY_OP_GREATER:
   case CTN_AST_BINARY_OP_LESS_EQUAL:
   case CTN_AST_BINARY_OP_GREATER_EQUAL:
   case CTN_AST_BINARY_OP_EQUALS:
   case CTN_AST_BINARY_OP_NOT_EQUALS:
   case CTN_AST_BINARY_OP_LOGICAL_AND:
   case CTN_AST_BINARY_OP_LOGICAL_OR:
      if (ctn_types_compatible(lhs->type, rhs->type) && lhs->type->type_kind != CTN_TYPE_KIND_ANY) {
         if (ctn_should_promote_types(lhs->type, rhs->type))
            *rhs = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, lhs->type, *rhs);
         return {ctn_bool(ctx->ir_ctx->ir, lhs->type->num_components), lhs->type};
      } else if (ctn_types_compatible(rhs->type, lhs->type) && rhs->type->type_kind != CTN_TYPE_KIND_ANY) {
         if (ctn_should_promote_types(rhs->type, lhs->type))
            *lhs = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, rhs->type, *lhs);
         return {ctn_bool(ctx->ir_ctx->ir, rhs->type->num_components), rhs->type};
      } else {
         ctn_err(expr, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);
      }
      break;
   case CTN_AST_BINARY_OP_MULTIPLY_ASSIGN:
   case CTN_AST_BINARY_OP_DIVIDE_ASSIGN:
   case CTN_AST_BINARY_OP_REMAINDER_ASSIGN:
   case CTN_AST_BINARY_OP_ADD_ASSIGN:
   case CTN_AST_BINARY_OP_SUBTRACT_ASSIGN:
   case CTN_AST_BINARY_OP_LSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_RSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_BITAND_ASSIGN:
   case CTN_AST_BINARY_OP_BITXOR_ASSIGN:
   case CTN_AST_BINARY_OP_BITOR_ASSIGN:
      if (ctn_types_compatible(lhs->type, rhs->type) && lhs->type->type_kind != CTN_TYPE_KIND_ANY) {
         if (ctn_should_promote_types(lhs->type, rhs->type))
            *rhs = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, lhs->type, *rhs);
         return {lhs->type, lhs->type};
      }
      ctn_err(expr, "Cannot perform operation with operands %s and %s", lhs->type->name, rhs->type->name);
   default:
      break;
   }
   assert(false);
   return {NULL, NULL};
}

static nir_def *
ctn_emit_binary_nir_op(nir_builder *b, enum ctn_ast_binary_op op, struct ctn_type *type, struct ctn_def *lhs,
                       struct ctn_def *rhs)
{
   assert(type->type_kind == CTN_TYPE_KIND_INTEGER || type->type_kind == CTN_TYPE_KIND_POINTER ||
          type->type_kind == CTN_TYPE_KIND_FLOAT);
   bool integer = type->type_kind == CTN_TYPE_KIND_INTEGER || type->type_kind == CTN_TYPE_KIND_POINTER;
   bool is_signed = type->type_kind == CTN_TYPE_KIND_INTEGER && type->basic.is_signed;
   switch (op) {
   case CTN_AST_BINARY_OP_MULTIPLY_ASSIGN:
   case CTN_AST_BINARY_OP_MULTIPLY:
      if (integer)
         return nir_imul(b, lhs->nir, rhs->nir);
      else
         return nir_fmul(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_DIVIDE_ASSIGN:
   case CTN_AST_BINARY_OP_DIVIDE:
      if (integer) {
         if (is_signed)
            return nir_idiv(b, lhs->nir, rhs->nir);
         else
            return nir_udiv(b, lhs->nir, rhs->nir);
      } else {
         return nir_fdiv(b, lhs->nir, rhs->nir);
      }
   case CTN_AST_BINARY_OP_REMAINDER_ASSIGN:
   case CTN_AST_BINARY_OP_REMAINDER:
      if (integer)
         return nir_irem(b, lhs->nir, rhs->nir);
      else
         return nir_frem(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_ADD_ASSIGN:
   case CTN_AST_BINARY_OP_ADD:
      if (integer)
         return nir_iadd(b, lhs->nir, rhs->nir);
      else
         return nir_fadd(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_SUBTRACT_ASSIGN:
   case CTN_AST_BINARY_OP_SUBTRACT:
      if (integer)
         return nir_isub(b, lhs->nir, rhs->nir);
      else
         return nir_fsub(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_LSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_LSHIFT:
      return nir_ishl(b, lhs->nir, nir_i2i32(b, rhs->nir));
   case CTN_AST_BINARY_OP_RSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_RSHIFT:
      if (is_signed)
         return nir_ishr(b, lhs->nir, nir_u2u32(b, rhs->nir));
      else
         return nir_ushr(b, lhs->nir, nir_u2u32(b, rhs->nir));
   case CTN_AST_BINARY_OP_LESS:
      if (integer) {
         if (is_signed)
            return nir_ilt(b, lhs->nir, rhs->nir);
         else
            return nir_ult(b, lhs->nir, rhs->nir);
      } else {
         return nir_flt(b, lhs->nir, rhs->nir);
      }
   case CTN_AST_BINARY_OP_GREATER:
      if (integer) {
         if (is_signed)
            return nir_ilt(b, rhs->nir, lhs->nir);
         else
            return nir_ult(b, rhs->nir, lhs->nir);
      } else {
         return nir_flt(b, rhs->nir, lhs->nir);
      }
   case CTN_AST_BINARY_OP_LESS_EQUAL:
      if (integer) {
         if (is_signed)
            return nir_ige(b, rhs->nir, lhs->nir);
         else
            return nir_uge(b, rhs->nir, lhs->nir);
      } else {

         return nir_fge(b, rhs->nir, lhs->nir);
      }
   case CTN_AST_BINARY_OP_GREATER_EQUAL:
      if (integer) {
         if (is_signed)
            return nir_ige(b, lhs->nir, rhs->nir);
         else
            return nir_uge(b, lhs->nir, rhs->nir);
      } else {
         return nir_fge(b, lhs->nir, rhs->nir);
      }
   case CTN_AST_BINARY_OP_EQUALS:
      if (integer)
         return nir_ieq(b, lhs->nir, rhs->nir);
      else
         return nir_feq(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_NOT_EQUALS:
      if (integer)
         return nir_ine(b, lhs->nir, rhs->nir);
      else
         return nir_fneu(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_BITAND_ASSIGN:
   case CTN_AST_BINARY_OP_BITAND:
      return nir_iand(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_BITXOR_ASSIGN:
   case CTN_AST_BINARY_OP_BITXOR:
      return nir_ixor(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_BITOR_ASSIGN:
   case CTN_AST_BINARY_OP_BITOR:
      return nir_ior(b, lhs->nir, rhs->nir);
   case CTN_AST_BINARY_OP_LOGICAL_AND:
      return nir_i2b(b, nir_iand(b, lhs->nir, rhs->nir));
   case CTN_AST_BINARY_OP_LOGICAL_OR:
      return nir_i2b(b, nir_ior(b, lhs->nir, rhs->nir));
   default:
      assert(false);
   }
   return NULL;
}

static struct ctn_value
ctn_emit_binary_op(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_binary_op_expression *expr)
{
   struct ctn_value result = {};
   struct ctn_value lhs_result;
   struct ctn_value rhs_result;
   struct ctn_def lhs, rhs;

   lhs_result = ctn_emit_expression(ctx, expr->lhs, true);

   if (expr->op == CTN_AST_BINARY_OP_ASSIGN && expr->rhs->expr_type == CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER) {
      if (!lhs_result.is_lvalue)
         ctn_err(expr, "cannot assign to rvalue");

      struct ctn_type *lhs_type = ctn_typeof_value(ctx->ir_ctx, &lhs_result);

      if (lhs_type->qualifiers & CTN_TYPE_QUALIFIER_CONST)
         ctn_err(expr, "cannot assign to const");
      nir_deref_instr *lhs_deref = lhs_result.is_var ? nir_build_deref_var(ctx->nir_b, lhs_result.var->nir)
                                                     : nir_def_as_deref(lhs_result.def.nir);
      ctn_emit_designated_init(ctx, (struct ctn_ast_designated_initializer_expression *)expr->rhs, lhs_deref, lhs_type);
      return lhs_result;
   }

   /* We need to build the rhs inside additional cf for logical-and/logical-or */
   if (expr->op != CTN_AST_BINARY_OP_LOGICAL_AND && expr->op != CTN_AST_BINARY_OP_LOGICAL_OR) {
      rhs_result = ctn_emit_expression(ctx, expr->rhs, true);
      if (expr->op != CTN_AST_BINARY_OP_ASSIGN)
         rhs = ctn_get_rvalue(ctx, expr->rhs, &rhs_result);
   }

   if (expr->op < CTN_AST_FIRST_NONTRIVIAL_BINARY_OP) {
      lhs = ctn_get_rvalue(ctx, expr->lhs, &lhs_result);

      struct ctn_binop_type_info type_info = ctn_ast_prepare_binop(ctx, expr, &lhs, &rhs);

      result.is_lvalue = result.is_var = false;
      result.def.type = type_info.result;
      result.def.nir = ctn_emit_binary_nir_op(ctx->nir_b, expr->op, type_info.op_type, &lhs, &rhs);
      return result;
   }

   switch (expr->op) {
   case CTN_AST_BINARY_OP_ARRAY_ACCESS: {
      if (!lhs_result.is_var && lhs_result.def.type->type_kind != CTN_TYPE_KIND_POINTER)
         ctn_err(expr, "Cannot index an rvalue of type %s", lhs_result.def.type->name);
      nir_deref_instr *deref;
      /* is this an array variable? */
      if (lhs_result.is_var && lhs_result.var->type->type_kind == CTN_TYPE_KIND_ARRAY) {
         deref = nir_build_deref_var(ctx->nir_b, lhs_result.var->nir);
         deref = nir_build_deref_array(ctx->nir_b, deref, nir_u2u64(ctx->nir_b, rhs.nir));
         result.def.type = ctn_pointer_to(ctx->ir_ctx->ir, lhs_result.var->type->array.elem_type);
         /* or a vector variable/dereferenced pointer? */
      } else if ((lhs_result.is_var && lhs_result.var->type->num_components > 1) ||
                 (!lhs_result.is_var && lhs_result.is_lvalue &&
                  lhs_result.def.type->pointer.pointee->num_components > 1)) {
         result = lhs_result;
         result.component_idx = rhs;
         break;
         /* or is this a dereferenced ptr to an array? */
      } else if (!lhs_result.is_var && lhs_result.is_lvalue &&
                 lhs_result.def.type->pointer.pointee->type_kind == CTN_TYPE_KIND_ARRAY) {
         deref = nir_def_as_deref(lhs_result.def.nir);
         result.def.type = ctn_pointer_to(ctx->ir_ctx->ir, lhs_result.def.type->pointer.pointee->array.elem_type);

         nir_def *index64;
         if (rhs.type->basic.is_signed)
            index64 = nir_i2i64(ctx->nir_b, rhs.nir);
         else
            index64 = nir_u2u64(ctx->nir_b, rhs.nir);

         deref = nir_build_deref_array(ctx->nir_b, deref, index64);
      } else {
         /* if nothing else, it must be indexing pointers */
         lhs = ctn_get_rvalue(ctx, expr->lhs, &lhs_result);
         assert(lhs.type->type_kind == CTN_TYPE_KIND_POINTER);
         deref = nir_build_deref_cast(ctx->nir_b, lhs.nir, ctn_deref_modes_for_type(lhs.type),
                                      lhs.type->pointer.pointee->nir, lhs.type->pointer.pointee->index_stride);

         nir_def *index64;
         if (rhs.type->basic.is_signed)
            index64 = nir_i2i64(ctx->nir_b, rhs.nir);
         else
            index64 = nir_u2u64(ctx->nir_b, rhs.nir);

         deref = nir_build_deref_ptr_as_array(ctx->nir_b, deref, index64);
         result.def.type = lhs.type;
      }

      result.is_lvalue = true;
      result.is_var = false;
      result.def.nir = &deref->def;
      break;
   }
   case CTN_AST_BINARY_OP_LOGICAL_AND:
   case CTN_AST_BINARY_OP_LOGICAL_OR: {
      lhs = ctn_get_rvalue(ctx, expr->lhs, &lhs_result);
      lhs = ctn_do_typecast(ctx->ir_ctx->ir, expr->lhs, ctx->nir_b, ctn_bool(ctx->ir_ctx->ir, 1), lhs);

      nir_if *nif =
         nir_push_if(ctx->nir_b, expr->op == CTN_AST_BINARY_OP_LOGICAL_AND ? lhs.nir : nir_inot(ctx->nir_b, lhs.nir));

      rhs_result = ctn_emit_expression(ctx, expr->rhs, true);
      rhs = ctn_get_rvalue(ctx, expr->rhs, &rhs_result);
      rhs = ctn_do_typecast(ctx->ir_ctx->ir, expr->rhs, ctx->nir_b, ctn_bool(ctx->ir_ctx->ir, 1), rhs);
      nir_def *combined = expr->op == CTN_AST_BINARY_OP_LOGICAL_AND ? nir_iand(ctx->nir_b, lhs.nir, rhs.nir)
                                                                    : nir_ior(ctx->nir_b, lhs.nir, rhs.nir);

      nir_pop_if(ctx->nir_b, nif);
      result.is_lvalue = false;
      result.def.type = ctn_bool(ctx->ir_ctx->ir, 1);
      result.def.nir = nir_if_phi(ctx->nir_b, combined, lhs.nir);
      break;
   }
   case CTN_AST_BINARY_OP_MULTIPLY_ASSIGN:
   case CTN_AST_BINARY_OP_DIVIDE_ASSIGN:
   case CTN_AST_BINARY_OP_REMAINDER_ASSIGN:
   case CTN_AST_BINARY_OP_ADD_ASSIGN:
   case CTN_AST_BINARY_OP_SUBTRACT_ASSIGN:
   case CTN_AST_BINARY_OP_LSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_RSHIFT_ASSIGN:
   case CTN_AST_BINARY_OP_BITAND_ASSIGN:
   case CTN_AST_BINARY_OP_BITXOR_ASSIGN:
   case CTN_AST_BINARY_OP_BITOR_ASSIGN: {
      lhs = ctn_get_rvalue(ctx, expr->lhs, &lhs_result);

      struct ctn_binop_type_info type_info = ctn_ast_prepare_binop(ctx, expr, &lhs, &rhs);

      struct ctn_def res;
      res.type = type_info.result;
      res.nir = ctn_emit_binary_nir_op(ctx->nir_b, expr->op, type_info.op_type, &lhs, &rhs);
      rhs_result = {
         .def = res,
      };
   }
      FALLTHROUGH;
   case CTN_AST_BINARY_OP_ASSIGN: {
      result = ctn_assign_values(ctx, expr, &lhs_result, &rhs_result, false);
      break;
   }
   default:
      assert(false);
      break;
   }
   return result;
}

static struct ctn_value
ctn_emit_ternary_expr(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_ternary_expression *expr)
{
   struct ctn_value result = {};
   struct ctn_def cond;

   cond = ctn_emit_condition(ctx, expr->condition);

   nir_if *nif = nir_push_if(ctx->nir_b, cond.nir);

   struct ctn_value true_res, false_res;
   true_res = ctn_emit_expression(ctx, expr->if_true, true);

   struct ctn_def true_val, false_val;
   true_val = ctn_get_rvalue(ctx, expr->if_true, &true_res);

   struct ctn_variable *ternary_temp = ctn_alloc<struct ctn_variable>(ctx->ir_ctx->ir);
   ternary_temp->type = true_val.type;
   ternary_temp->nir = nir_local_variable_create(ctx->cur_impl->nir, ternary_temp->type->nir, "__ternary_temp");
   exec_list_push_tail(&ctx->cur_impl->locals, &ternary_temp->node);

   nir_store_var(ctx->nir_b, ternary_temp->nir, true_val.nir, (1u << true_val.nir->num_components) - 1);

   nif = nir_push_else(ctx->nir_b, nif);

   false_res = ctn_emit_expression(ctx, expr->if_false, true);
   false_val = ctn_get_rvalue(ctx, expr->if_false, &false_res);
   if (!ctn_types_compatible(true_val.type, false_val.type))
      ctn_err(expr, "Ternary's true side has type %s, but false side has %s", true_val.type->name,
              false_val.type->name);
   nir_store_var(ctx->nir_b, ternary_temp->nir, false_val.nir, (1u << false_val.nir->num_components) - 1);

   nir_pop_if(ctx->nir_b, nif);

   result.is_lvalue = false;
   result.is_var = false;
   result.def.type = ternary_temp->type;
   result.def.nir = nir_load_var(ctx->nir_b, ternary_temp->nir);

   return result;
}

static bool
ctn_callee_is_bitcast(const char *callee)
{
   return !strcmp(callee, "__bitcast_uint") || !strcmp(callee, "__bitcast_float");
}

static struct ctn_value
ctn_emit_bitcast_call(struct ctn_ast_statement_build_ctx *ctx, struct ctn_type *callee,
                      struct ctn_ast_function_call_expression *call)
{
   if (!call->params || call->params->next)
      ctn_err(call, "Invalid parameter count for bitcast call");

   ctn_type_kind dst = strcmp(callee->name, "__bitcast_uint") ? CTN_TYPE_KIND_FLOAT : CTN_TYPE_KIND_INTEGER;

   struct ctn_value param_res = ctn_emit_expression(ctx, call->params, false);
   struct ctn_def param_def = ctn_get_rvalue(ctx, call->params, &param_res);

   if (param_def.type->type_kind != CTN_TYPE_KIND_FLOAT && param_def.type->type_kind != CTN_TYPE_KIND_INTEGER &&
       (param_def.type->type_kind != CTN_TYPE_KIND_ANY || !param_def.type->num_components))
      ctn_err(call->params, "Bitcast source has invalid type %s (only float/int are supported)", param_def.type->name);

   if (dst == CTN_TYPE_KIND_FLOAT) {
      switch (param_def.type->size / param_def.type->num_components) {
      case 2:
         param_def.type = ctn_half(ctx->ir_ctx->ir, param_def.type->num_components);
         break;
      case 4:
         param_def.type = ctn_float(ctx->ir_ctx->ir, param_def.type->num_components);
         break;
      case 8:
         param_def.type = ctn_double(ctx->ir_ctx->ir, param_def.type->num_components);
         break;
      default:
         ctn_err(call, "Cannot cast %s to float (invalid bit size)", param_def.type->name);
      }
   } else {
      switch (param_def.type->size / param_def.type->num_components) {
      case 1:
         param_def.type = ctn_char(ctx->ir_ctx->ir, param_def.type->num_components, false);
         break;
      case 2:
         param_def.type = ctn_short(ctx->ir_ctx->ir, param_def.type->num_components, false);
         break;
      case 4:
         param_def.type = ctn_int(ctx->ir_ctx->ir, param_def.type->num_components, false);
         break;
      case 8:
         param_def.type = ctn_long(ctx->ir_ctx->ir, param_def.type->num_components, false);
         break;
      default:
         ctn_err(call, "Cannot cast %s to integer (invalid bit size)", param_def.type->name);
      }
   }

   return {
      .def = param_def,
   };
}

static struct ctn_value
ctn_emit_alu_call(struct ctn_ast_statement_build_ctx *ctx, struct ctn_type *callee,
                  struct ctn_ast_function_call_expression *call)
{
   struct ctn_value result = {};
   nir_op op = (nir_op)callee->function.nir_op_index;
   nir_alu_instr *intrin = nir_alu_instr_create(ctx->ir_ctx->ir->shader, op);

   uint32_t bit_size = 0;
   uint32_t num_components = 0;

   uint32_t param_idx = 0;
   struct ctn_function_parameter *param = NULL;
   for (struct ctn_ast_expression *expr = call->params; expr; expr = expr->next) {
      if (!param)
         param = exec_node_data_head(struct ctn_function_parameter, &callee->function.parameters, param_link);
      else
         param = exec_node_data_next(struct ctn_function_parameter, param, param_link);

      if (!param)
         ctn_err(expr, "Parameter count mismatch between caller and callee");

      assert(param_idx < nir_op_infos[op].num_inputs);
      struct ctn_value param_res = ctn_emit_expression(ctx, expr, false);
      struct ctn_def param_def = ctn_get_rvalue(ctx, expr, &param_res);

      if (!ctn_types_compatible(param->type, param_def.type))
         ctn_err(expr, "Cannot implicitly convert parameter type %s to %s", param_def.type->name, param->type->name);
      intrin->src[param_idx].src = nir_src_for_ssa(param_def.nir);
      for (unsigned i = 0; i < param_def.nir->num_components; ++i)
         intrin->src[param_idx].swizzle[i] = i;

      if (bit_size && bit_size != param_def.nir->bit_size) {
         ctn_err(expr, "Bit size mismatch in ALU operation (determined to be %u but parameter is %u bits wide)",
                 bit_size, param_def.nir->bit_size);
      }
      if (num_components && num_components != param_def.nir->num_components) {
         ctn_err(expr, "Component count mismatch in ALU operation (determined to be %u but parameter is %u components)",
                 num_components, param_def.nir->num_components);
      }
      bit_size = param_def.nir->bit_size;
      num_components = param_def.nir->num_components;

      ++param_idx;
   }

   if (param) {
      param = exec_node_data_next(struct ctn_function_parameter, param, param_link);
      if (param)
         ctn_err(call, "Parameter count mismatch between caller and callee");
   }

   nir_builder_alu_instr_finish_and_insert(ctx->nir_b, intrin);

   if (callee->function.return_type != &ctx->ir_ctx->ir->void_type) {
      assert(callee->function.return_type == &ctx->ir_ctx->ir->any_type);

      nir_alu_type base_type = nir_alu_type_get_base_type(nir_op_infos[op].output_type);

      if (base_type == nir_type_uint || base_type == nir_type_int) {
         switch (intrin->def.bit_size) {
         case 1:
            result.def.type = ctn_bool(ctx->ir_ctx->ir, intrin->def.num_components);
            break;
         case 8:
            result.def.type = ctn_char(ctx->ir_ctx->ir, intrin->def.num_components, base_type == nir_type_int);
            break;
         case 16:
            result.def.type = ctn_short(ctx->ir_ctx->ir, intrin->def.num_components, base_type == nir_type_int);
            break;
         case 32:
            result.def.type = ctn_int(ctx->ir_ctx->ir, intrin->def.num_components, base_type == nir_type_int);
            break;
         case 64:
            result.def.type = ctn_long(ctx->ir_ctx->ir, intrin->def.num_components, base_type == nir_type_int);
            break;
         default:
            UNREACHABLE("invalid integer bitsize");
         }
      } else if (base_type == nir_type_float) {
         switch (intrin->def.bit_size) {
         case 16:
            result.def.type = ctn_half(ctx->ir_ctx->ir, intrin->def.num_components);
            break;
         case 32:
            result.def.type = ctn_float(ctx->ir_ctx->ir, intrin->def.num_components);
            break;
         case 64:
            result.def.type = ctn_double(ctx->ir_ctx->ir, intrin->def.num_components);
            break;
         default:
            UNREACHABLE("invalid integer bitsize");
         }
      }

      result.is_lvalue = false;
      result.is_var = false;
      result.def.nir = &intrin->def;
   }

   return result;
}

static struct ctn_value
ctn_emit_intrinsic_call(struct ctn_ast_statement_build_ctx *ctx, struct ctn_type *callee,
                        struct ctn_ast_function_call_expression *call)
{
   struct ctn_value result = {};
   nir_intrinsic_op op = (nir_intrinsic_op)callee->function.nir_op_index;
   nir_intrinsic_instr *intrin = nir_intrinsic_instr_create(ctx->ir_ctx->ir->shader, op);

   uint32_t vectorized_bitsize = 0;

   uint32_t param_idx = 0;
   struct ctn_function_parameter *param = NULL;
   for (struct ctn_ast_expression *expr = call->params; expr; expr = expr->next) {
      if (!param)
         param = exec_node_data_head(struct ctn_function_parameter, &callee->function.parameters, param_link);
      else
         param = exec_node_data_next(struct ctn_function_parameter, param, param_link);

      if (!param)
         ctn_err(expr, "Parameter count mismatch between caller and callee");

      if (param_idx < nir_intrinsic_infos[op].num_srcs) {
         struct ctn_value param_res = ctn_emit_expression(ctx, expr, false);
         struct ctn_def param_def = ctn_get_rvalue(ctx, expr, &param_res);

         if (!ctn_types_compatible(param->type, param_def.type))
            ctn_err(expr, "Cannot implicitly convert parameter type %s to %s", param_def.type->name, param->type->name);
         intrin->src[param_idx] = nir_src_for_ssa(param_def.nir);
         if (nir_intrinsic_infos[op].src_components[param_idx] == 0) {
            if (intrin->num_components && intrin->num_components != param_def.nir->num_components)
               ctn_err(expr, "Component count mismatch for vectorized intrinsic");
            intrin->num_components = param_def.nir->num_components;
            vectorized_bitsize = param_def.nir->bit_size;
         }
      } else {
         uint64_t val;
         if (!ctn_ast_constant_evaluate_expression(ctx->ir_ctx, expr, &val))
            ctn_err(expr, "Intrinsic source expression is not constant");
         intrin->const_index[param_idx - nir_intrinsic_infos[op].num_srcs] = val;
      }

      ++param_idx;
   }

   if (param) {
      param = exec_node_data_next(struct ctn_function_parameter, param, param_link);
      if (param)
         ctn_err(call, "Parameter count mismatch between caller and callee");
   }

   if (callee->function.return_type != &ctx->ir_ctx->ir->void_type) {
      unsigned bit_size;
      unsigned num_components = nir_intrinsic_dest_components(intrin);
      int8_t bit_size_src = nir_intrinsic_infos[op].bit_size_src;
      if (util_bitcount(nir_intrinsic_infos[op].dest_bit_sizes) == 1) {
         bit_size = 1u << (ffs(nir_intrinsic_infos[op].dest_bit_sizes) - 1);
      } else if (bit_size_src >= 0) {
         bit_size = intrin->src[nir_intrinsic_infos[op].bit_size_src].ssa->bit_size;
      } else if (vectorized_bitsize != 0) {
         bit_size = vectorized_bitsize;
      } else if (util_bitcount(nir_intrinsic_infos[op].dest_bit_sizes) >= 1) {
         bit_size = 1u << (ffs(nir_intrinsic_infos[op].dest_bit_sizes) - 1);
      } else if (op == nir_intrinsic_elect) {
         bit_size = 1;
      } else if (op == nir_intrinsic_ballot || op == nir_intrinsic_ballot_relaxed) {
         bit_size = 32;
         num_components = 4;
         intrin->num_components = 4;
      } else if (nir_intrinsic_infos[op].num_srcs) {
         bit_size = intrin->src[0].ssa->bit_size;
      } else {
         bit_size = 32;
      }

      nir_def_init(&intrin->instr, &intrin->def, num_components, bit_size);

      result.is_lvalue = false;
      result.is_var = false;
      result.def.type = ctn_type_dup(ctx->ir_ctx->ir, callee->function.return_type);
      result.def.type->size = (bit_size == 1 ? 8 : bit_size) * num_components / 8;
      result.def.type->num_components = num_components;
      result.def.nir = &intrin->def;
   }

   nir_builder_instr_insert(ctx->nir_b, &intrin->instr);

   return result;
}

static struct ctn_value
ctn_emit_function_call(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_function_call_expression *call)
{
   struct ctn_value result = {};
   nir_function *nir_callee = NULL;
   struct ctn_type *ctn_callee = NULL;

   nir_foreach_function (tmp, ctx->ir_ctx->ir->shader) {
      if (!strcmp(tmp->name, call->callee)) {
         nir_callee = tmp;
         break;
      }
   }
   foreach_list_typed (struct ctn_type, fn, node, &ctx->ir_ctx->ir->functions) {
      if (!strcmp(fn->name, call->callee)) {
         ctn_callee = fn;
         break;
      }
   }

   if (!nir_callee)
      ctn_err(call, "Unknown function callee %s", call->callee);
   assert(ctn_callee);

   if (ctn_callee->function.is_nir_alu)
      return ctn_emit_alu_call(ctx, ctn_callee, call);
   if (ctn_callee->function.is_nir_intrin)
      return ctn_emit_intrinsic_call(ctx, ctn_callee, call);
   if (ctn_callee_is_bitcast(ctn_callee->name))
      return ctn_emit_bitcast_call(ctx, ctn_callee, call);

   nir_variable *tmp_return = NULL;
   nir_def **params = new nir_def *[nir_callee->num_params];
   uint32_t param_idx = 0;
   if (ctn_callee->function.return_type != &ctx->ir_ctx->ir->void_type) {
      tmp_return = nir_local_variable_create(ctx->cur_impl->nir, ctn_callee->function.return_type->nir, "__tmp_return");
      nir_deref_instr *return_deref = nir_build_deref_var(ctx->nir_b, tmp_return);
      params[0] = &return_deref->def;
      ++param_idx;
   }

   struct ctn_function_parameter *param = NULL;
   for (struct ctn_ast_expression *expr = call->params; expr; expr = expr->next) {
      if (!param)
         param = exec_node_data_head(struct ctn_function_parameter, &ctn_callee->function.parameters, param_link);
      else
         param = exec_node_data_next(struct ctn_function_parameter, param, param_link);

      if (!param)
         ctn_err(expr, "Parameter count mismatch between caller and callee");

      struct ctn_value param_val = ctn_emit_expression(ctx, expr, false);
      struct ctn_type *param_type = ctn_typeof_value(ctx->ir_ctx, &param_val);

      struct ctn_def param_def;
      if (param->type->type_kind == CTN_TYPE_KIND_COMPOSITE || param->type->type_kind == CTN_TYPE_KIND_ARRAY) {
         if (!ctn_types_compatible(param->type, param_type))
            ctn_err(expr, "Cannot implicitly convert parameter type %s to %s", param_type->name, param->type->name);
         if (!param_val.is_lvalue)
            ctn_err(expr, "Cannot pass rvalue array as parameter");

         nir_def *ptr_def;
         if (param_val.is_var) {
            nir_deref_instr *deref = nir_build_deref_var(ctx->nir_b, param_val.var->nir);
            ptr_def = &deref->def;
         } else {
            ptr_def = param_val.def.nir;
         }

         param_def = {
            .nir = ptr_def,
            .type = ctn_pointer_to(ctx->ir_ctx->ir, param_type),
         };
      } else {
         param_def = ctn_get_rvalue(ctx, expr, &param_val);
         if (!ctn_types_compatible(param->type, param_def.type))
            ctn_err(expr, "Cannot implicitly convert parameter type %s to %s", param_def.type->name, param->type->name);
         param_def = ctn_do_typecast(ctx->ir_ctx->ir, expr, ctx->nir_b, param->type, param_def);
      }

      params[param_idx] = param_def.nir;
      ++param_idx;
   }

   if (param) {
      param = exec_node_data_next(struct ctn_function_parameter, param, param_link);
      if (param)
         ctn_err(call, "Parameter count mismatch between caller and callee");
   }

   nir_build_call(ctx->nir_b, nir_callee, param_idx, params);

   delete[] params;

   if (ctn_callee->function.return_type != &ctx->ir_ctx->ir->void_type) {
      result.def.type = ctn_pointer_to(ctx->ir_ctx->ir, ctn_callee->function.return_type);
      result.def.nir = &nir_build_deref_var(ctx->nir_b, tmp_return)->def;
      /* TODO: this isn't really correct, but needed to represent returning structs
       * because an rvalue in ctn is always associated with a ctn_def/SSA value
       */
      result.is_lvalue = true;
      result.is_var = false;
   } else {
      result.def.type = ctn_callee->function.return_type;
      result.def.nir = NULL;
      result.is_lvalue = false;
      result.is_var = false;
   }

   return result;
}

void
ctn_init_variable(struct ctn_ast_to_ir_ctx *ir_ctx, nir_builder *b, struct ctn_function_impl *func,
                  struct ctn_variable *var, struct ctn_ast_expression *init_expr)
{
   struct ctn_ast_statement_build_ctx expr_stmt_ctx = {
      .ir_ctx = ir_ctx,
      .cur_impl = func,
      .cur_func = func->function,
      .nir_b = b,
   };

   if (init_expr->expr_type == CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER) {
      nir_deref_instr *deref = nir_build_deref_var(b, var->nir);
      ctn_zero_initialize_type(&expr_stmt_ctx, deref, var->type);
      ctn_emit_designated_init(&expr_stmt_ctx, (struct ctn_ast_designated_initializer_expression *)init_expr, deref,
                               var->type);
   } else {
      struct ctn_value init_res = ctn_emit_expression(&expr_stmt_ctx, init_expr, true);
      struct ctn_value assign_lhs = {
         .is_lvalue = true,
         .is_var = true,
         .var = var,
      };

      ctn_assign_values(&expr_stmt_ctx, init_expr, &assign_lhs, &init_res, true);
   }
}

struct ctn_value
ctn_emit_expression(struct ctn_ast_statement_build_ctx *ctx, struct ctn_ast_expression *expr, bool chain)
{
   struct ctn_value result = {};

   for (; expr; expr = expr->next) {
      switch (expr->expr_type) {
      case CTN_AST_EXPRESSION_TYPE_UNARY_OP:
         result = ctn_emit_unary_op(ctx, (struct ctn_ast_unary_op_expression *)expr);
         break;
      case CTN_AST_EXPRESSION_TYPE_BINARY_OP:
         result = ctn_emit_binary_op(ctx, (struct ctn_ast_binary_op_expression *)expr);
         break;
      case CTN_AST_EXPRESSION_TYPE_PRIMARY:
         result = ctn_emit_primary_expr(ctx, (struct ctn_ast_primary_expression *)expr);
         break;
      case CTN_AST_EXPRESSION_TYPE_TERNARY:
         result = ctn_emit_ternary_expr(ctx, (struct ctn_ast_ternary_expression *)expr);
         break;
      case CTN_AST_EXPRESSION_TYPE_FUNCTION_CALL:
         result = ctn_emit_function_call(ctx, (struct ctn_ast_function_call_expression *)expr);
         break;
      case CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER:
         assert(false);
         break;
      }
      if (!chain)
         break;
   }
   return result;
}

bool
ctn_ast_constant_evaluate_expression(struct ctn_ast_to_ir_ctx *ctx, struct ctn_ast_expression *expr, uint64_t *dst)
{
   switch (expr->expr_type) {
   case CTN_AST_EXPRESSION_TYPE_DESIGNATED_INITIALIZER:
   case CTN_AST_EXPRESSION_TYPE_FUNCTION_CALL:
      return false;
   case CTN_AST_EXPRESSION_TYPE_PRIMARY: {
      struct ctn_ast_primary_expression *prim = (struct ctn_ast_primary_expression *)expr;
      switch (prim->primary_type) {
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_IDENTIFIER: {
         uint64_t *val = (uint64_t *)u_symbol_table_find_symbol(ctx->enum_constants, prim->primary_expr.identifier);
         if (!val)
            return false;
         *dst = *val;
         return true;
      }
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_NESTED_EXPR:
         return ctn_ast_constant_evaluate_expression(ctx, prim->primary_expr.nested, dst);
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_INT:
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_UINT:
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_LONG:
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_ULONG:
         *dst = prim->primary_expr.literal_integer;
         return true;
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_HALF:
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_FLOAT:
      case CTN_AST_PRIMARY_EXPRESSION_TYPE_LITERAL_DOUBLE:
         return false;
      }
   }
   case CTN_AST_EXPRESSION_TYPE_UNARY_OP: {
      struct ctn_ast_unary_op_expression *un = (struct ctn_ast_unary_op_expression *)expr;
      if (un->op != CTN_AST_UNARY_OP_MINUS)
         return false;
      uint64_t val;
      if (!ctn_ast_constant_evaluate_expression(ctx, un->target, &val))
         return false;
      *dst = -val;
      return true;
   }
   case CTN_AST_EXPRESSION_TYPE_BINARY_OP: {
      struct ctn_ast_binary_op_expression *bin = (struct ctn_ast_binary_op_expression *)expr;
      uint64_t lhsval, rhsval;
      if (!ctn_ast_constant_evaluate_expression(ctx, bin->lhs, &lhsval))
         return false;
      if (!ctn_ast_constant_evaluate_expression(ctx, bin->rhs, &rhsval))
         return false;
      switch (bin->op) {
      case CTN_AST_BINARY_OP_MULTIPLY:
         *dst = lhsval * rhsval;
         break;
      case CTN_AST_BINARY_OP_DIVIDE:
         *dst = lhsval / rhsval;
         break;
      case CTN_AST_BINARY_OP_REMAINDER:
         *dst = lhsval / rhsval;
         break;
      case CTN_AST_BINARY_OP_ADD:
         *dst = lhsval + rhsval;
         break;
      case CTN_AST_BINARY_OP_SUBTRACT:
         *dst = lhsval - rhsval;
         break;
      case CTN_AST_BINARY_OP_LSHIFT:
         *dst = lhsval << rhsval;
         break;
      case CTN_AST_BINARY_OP_RSHIFT:
         *dst = lhsval >> rhsval;
         break;
      case CTN_AST_BINARY_OP_BITAND:
         *dst = lhsval & rhsval;
         break;
      case CTN_AST_BINARY_OP_BITXOR:
         *dst = lhsval ^ rhsval;
         break;
      case CTN_AST_BINARY_OP_BITOR:
         *dst = lhsval | rhsval;
         break;
      default:
         return false;
      }
      return true;
   }
   case CTN_AST_EXPRESSION_TYPE_TERNARY: {
      struct ctn_ast_ternary_expression *tern = (struct ctn_ast_ternary_expression *)expr;
      uint64_t condval, trueval, falseval;
      if (!ctn_ast_constant_evaluate_expression(ctx, tern->condition, &condval))
         return false;
      if (!ctn_ast_constant_evaluate_expression(ctx, tern->if_true, &trueval))
         return false;
      if (!ctn_ast_constant_evaluate_expression(ctx, tern->if_false, &falseval))
         return false;
      *dst = condval ? trueval : falseval;
      return true;
   }
   }
   return false;
}
