/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "nir.h"
#include "compiler/list.h"
#include "glsl_types.h"

struct ctn_nir_program;
struct nir_def;

enum ctn_type_kind {
   CTN_TYPE_KIND_ANY,
   CTN_TYPE_KIND_INTEGER,
   CTN_TYPE_KIND_FLOAT,
   CTN_TYPE_KIND_POINTER,
   CTN_TYPE_KIND_ARRAY,
   CTN_TYPE_KIND_COMPOSITE,
   CTN_TYPE_KIND_FUNCTION,
   CTN_TYPE_KIND_FORWARD_DECL_PLACEHOLDER,
};

enum ctn_type_qualifier_flags {
   CTN_TYPE_QUALIFIER_NONE = 0x0,
   CTN_TYPE_QUALIFIER_CONST = 0x1,
   CTN_TYPE_QUALIFIER_VOLATILE = 0x2,
   CTN_TYPE_QUALIFIER_RESTRICT = 0x4,
};

enum ctn_storage_class {
   CTN_STORAGE_CLASS_UNKNOWN,
   CTN_STORAGE_CLASS_TEMP,
   CTN_STORAGE_CLASS_GLOBAL,
   CTN_STORAGE_CLASS_SHARED,
   CTN_STORAGE_CLASS_PUSH_CONST,
   CTN_STORAGE_CLASS_CONSTANT,
};

struct ctn_composite_member {
   struct exec_node member_link;
   const char *name;
   struct ctn_type *type;
   uint32_t offset;
   uint32_t bit_offset;
   uint32_t bit_count;
   uint32_t glsl_index;
};

struct ctn_function_parameter {
   struct exec_node param_link;
   uint32_t nir_index;
   const char *name;
   struct ctn_type *type;
};

struct ctn_function_impl {
   ctn_function_impl()
   {
      exec_list_make_empty(&locals);
   }

   struct exec_list locals;
   struct nir_function_impl *nir;
   struct ctn_type *function;
};

struct ctn_type {
   ctn_type()
   {
   }

   struct exec_node node = {};

   const struct glsl_type *nir = NULL;
   const char *name = NULL;
   uint32_t size = 0;
   uint32_t align = 0;
   uint32_t index_stride = 0;
   uint32_t num_components = 0;
   struct ctn_type *unqualified_equivalent = NULL;

   enum ctn_type_qualifier_flags qualifiers = CTN_TYPE_QUALIFIER_NONE;
   enum ctn_storage_class storage_class = CTN_STORAGE_CLASS_UNKNOWN;

   enum ctn_type_kind type_kind = CTN_TYPE_KIND_INTEGER;
   union {
      struct {
         struct ctn_type *pointee;
      } pointer;
      struct {
         struct exec_list members;
      } composite;
      struct {
         bool specialized_size;
         /* 0 for flex arrays or specialized size */
         uint64_t elems;
         struct ctn_type *elem_type;
      } array;
      struct {
         struct ctn_type *return_type;
         struct exec_list parameters;
         struct ctn_function_impl *impl;
         bool is_entrypoint;
         bool is_nir_intrin;
         bool is_nir_alu;
         uint32_t nir_op_index;
      } function;
      struct {
         bool is_signed;
         bool is_bool;
      } basic;
   };
};

struct ctn_def {
   nir_def *nir;
   struct ctn_type *type;
};

struct ctn_variable {
   ctn_variable()
   {
   }

   struct exec_node node;

   struct ctn_type *type = NULL;
   struct nir_variable *nir;
};

struct ctn_type *ctn_type_dup(struct ctn_nir_program *program, struct ctn_type *src);
struct ctn_type *ctn_pointer_to(struct ctn_nir_program *program, struct ctn_type *pointee);
struct ctn_type *ctn_array_of(struct ctn_nir_program *program, bool specialized_size, uint64_t elems,
                              struct ctn_type *elem_type);

struct ctn_composite_member *ctn_find_composite_member(struct ctn_type *type, const char *name);
const struct glsl_type *ctn_type_to_nir(struct ctn_type *ctn);

struct ctn_type *ctn_bool(struct ctn_nir_program *prog, unsigned num_components);
struct ctn_type *ctn_half(struct ctn_nir_program *prog, unsigned num_components);
struct ctn_type *ctn_float(struct ctn_nir_program *prog, unsigned num_components);
struct ctn_type *ctn_double(struct ctn_nir_program *prog, unsigned num_components);
struct ctn_type *ctn_char(struct ctn_nir_program *prog, unsigned num_components, bool is_signed);
struct ctn_type *ctn_short(struct ctn_nir_program *prog, unsigned num_components, bool is_signed);
struct ctn_type *ctn_int(struct ctn_nir_program *prog, unsigned num_components, bool is_signed);
struct ctn_type *ctn_long(struct ctn_nir_program *prog, unsigned num_components, bool is_signed);

static inline struct ctn_type *
ctn_to_components(struct ctn_nir_program *prog, struct ctn_type *type, uint32_t num_components)
{
   switch (type->type_kind) {
   case CTN_TYPE_KIND_INTEGER:
      if (type->basic.is_bool)
         return ctn_bool(prog, num_components);
      switch (type->size / type->num_components) {
      case 1:
         return ctn_char(prog, num_components, type->basic.is_signed);
      case 2:
         return ctn_short(prog, num_components, type->basic.is_signed);
      case 4:
         return ctn_int(prog, num_components, type->basic.is_signed);
      case 8:
         return ctn_long(prog, num_components, type->basic.is_signed);
      default:
         UNREACHABLE("invalid integer size");
      }
   case CTN_TYPE_KIND_FLOAT:
      switch (type->size / type->num_components) {
      case 2:
         return ctn_half(prog, num_components);
      case 4:
         return ctn_float(prog, num_components);
      case 8:
         return ctn_double(prog, num_components);
      default:
         UNREACHABLE("invalid float size");
      }
   default:
      UNREACHABLE("non-vector type");
   }
}

static inline bool
ctn_types_same(struct ctn_type *a, struct ctn_type *b)
{
   if (a->type_kind == CTN_TYPE_KIND_ANY)
      return b->type_kind == CTN_TYPE_KIND_POINTER || b->type_kind == CTN_TYPE_KIND_FLOAT ||
             b->type_kind == CTN_TYPE_KIND_INTEGER;
   if (b->type_kind == CTN_TYPE_KIND_ANY)
      return a->type_kind == CTN_TYPE_KIND_POINTER || a->type_kind == CTN_TYPE_KIND_FLOAT ||
             a->type_kind == CTN_TYPE_KIND_INTEGER;

   if (b->type_kind != a->type_kind)
      return false;

   if (b->type_kind == CTN_TYPE_KIND_ARRAY)
      return a->array.elems == b->array.elems && ctn_types_same(a->array.elem_type, b->array.elem_type);
   if (b->type_kind == CTN_TYPE_KIND_POINTER)
      return ctn_types_same(b->pointer.pointee, a->pointer.pointee);

   if (b == a)
      return true;
   if (b->unqualified_equivalent == a || a->unqualified_equivalent == b)
      return true;
   if (b->unqualified_equivalent && b->unqualified_equivalent == a->unqualified_equivalent)
      return true;
   return false;
}

static inline bool
ctn_should_promote_types(struct ctn_type *dst, struct ctn_type *src)
{
   if (ctn_types_same(dst, src))
      return false;

   if (dst->type_kind == CTN_TYPE_KIND_POINTER && src->type_kind == CTN_TYPE_KIND_ARRAY &&
       ctn_types_same(dst->pointer.pointee, src->array.elem_type))
      return true;

   /* implicit promotion is only for basic types */
   if (dst->type_kind != CTN_TYPE_KIND_INTEGER && dst->type_kind != CTN_TYPE_KIND_FLOAT)
      return false;
   if (src->type_kind != CTN_TYPE_KIND_INTEGER && src->type_kind != CTN_TYPE_KIND_FLOAT)
      return false;

   /* reject incompatible component counts, except scalar->vector expansion and bool vector->bool scalar */
   if (dst->type_kind != CTN_TYPE_KIND_INTEGER || !dst->basic.is_bool || src->type_kind != CTN_TYPE_KIND_INTEGER ||
       !src->basic.is_bool || dst->num_components != 1) {
      if (dst->num_components != src->num_components && src->num_components != 1)
         return false;
   }

   /* conversions to smaller bitsize are narrowing, except conversions to boolean */
   if ((dst->type_kind != CTN_TYPE_KIND_INTEGER || dst->basic.is_bool) &&
       dst->size / dst->num_components < src->size / src->num_components)
      return false;

   /* float->int conversion is narrowing */
   if (dst->type_kind == CTN_TYPE_KIND_INTEGER && src->type_kind == CTN_TYPE_KIND_FLOAT)
      return false;

   /* unsigned->signed conversions of the same bitsize are narrowing */
   if (dst->size / dst->num_components == src->size / src->num_components && dst->basic.is_signed &&
       !src->basic.is_signed)
      return false;

   return true;
}

static inline bool
ctn_types_compatible(struct ctn_type *dst, struct ctn_type *src)
{
   assert(dst && src);

   if (ctn_types_same(dst, src))
      return true;

   if (ctn_should_promote_types(dst, src))
      return true;

   return false;
}

static inline nir_variable_mode
ctn_deref_modes_for_type(struct ctn_type *type)
{
   while (type->type_kind == CTN_TYPE_KIND_POINTER)
      type = type->pointer.pointee;

   switch (type->storage_class) {
   case CTN_STORAGE_CLASS_GLOBAL:
      return nir_var_mem_global;
   case CTN_STORAGE_CLASS_SHARED:
      return nir_var_mem_shared;
   case CTN_STORAGE_CLASS_PUSH_CONST:
      return nir_var_mem_push_const;
   case CTN_STORAGE_CLASS_CONSTANT:
      return nir_var_mem_constant;
   case CTN_STORAGE_CLASS_TEMP:
      return nir_var_shader_temp | nir_var_function_temp;
   case CTN_STORAGE_CLASS_UNKNOWN:
      return nir_var_mem_generic;
   default:
      UNREACHABLE("invalid storage class");
   }
}
