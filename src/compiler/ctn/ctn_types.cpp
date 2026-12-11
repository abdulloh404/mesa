/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ctn_types.h"
#include "ctn_emit_nir.h"
#include <stdint.h>

struct ctn_type *
ctn_type_dup(struct ctn_nir_program *program, struct ctn_type *src)
{
   struct ctn_type *ret = ctn_alloc<struct ctn_type>(program);
   *ret = *src;
   ret->name = ctn_strdup(program, src->name);
   return ret;
}

struct ctn_type *
ctn_pointer_to(struct ctn_nir_program *program, struct ctn_type *pointee)
{
   char *full_name;
   asprintf(&full_name, "pointer to %s", pointee->name);

   struct ctn_type *ret = ctn_alloc<struct ctn_type>(program);
   ret->name = full_name;
   ret->size = ret->align = ret->index_stride = 8;
   ret->type_kind = CTN_TYPE_KIND_POINTER;
   ret->num_components = 1;
   ret->pointer.pointee = pointee;
   return ret;
}

struct ctn_type *
ctn_array_of(struct ctn_nir_program *program, bool specialized_size, uint64_t elems, struct ctn_type *elem_type)
{
   char *full_name;
   asprintf(&full_name, "array of %lu %s", (unsigned long)elems, elem_type->name);

   struct ctn_type *ret = ctn_alloc<struct ctn_type>(program);
   ret->name = full_name;
   ret->type_kind = CTN_TYPE_KIND_ARRAY;
   ret->size = elems * elem_type->size;
   ret->align = elem_type->align;
   ret->num_components = 1;
   ret->index_stride = elem_type->size;
   ret->array.specialized_size = specialized_size;
   ret->array.elems = elems;
   ret->array.elem_type = elem_type;
   return ret;
}

const struct glsl_type *
ctn_type_to_nir(struct ctn_type *ctn)
{
   if (ctn->type_kind == CTN_TYPE_KIND_POINTER) {
      if (!ctn->pointer.pointee->nir)
         ctn->pointer.pointee->nir = ctn_type_to_nir(ctn->pointer.pointee);
      return glsl_uint64_t_type();
   }

   if (ctn->type_kind == CTN_TYPE_KIND_ARRAY) {
      if (!ctn->array.elem_type->nir)
         ctn->array.elem_type->nir = ctn_type_to_nir(ctn->array.elem_type);
      return glsl_array_type(ctn->array.elem_type->nir, ctn->array.elems, ctn->index_stride);
   }

   if (ctn->type_kind == CTN_TYPE_KIND_COMPOSITE) {
      util_dynarray fields = UTIL_DYNARRAY_INIT;
      uint32_t cur_glsl_index = 0;
      foreach_list_typed (struct ctn_composite_member, member, member_link, &ctn->composite.members) {
         /* multiple bitfield members occupy the same glsl member */
         if (member->glsl_index < cur_glsl_index)
            continue;

         const struct glsl_type *member_type = member->type->nir;
         struct glsl_struct_field field = glsl_struct_field(member_type, member->name);
         field.offset = member->offset;
         util_dynarray_append_typed(&fields, struct glsl_struct_field, field);
         ++cur_glsl_index;
      }
      const struct glsl_type *type = glsl_struct_type_with_explicit_alignment(
         (struct glsl_struct_field *)fields.data, cur_glsl_index, ctn->name, false, ctn->align);
      util_dynarray_fini(&fields);
      return type;
   }

   if (ctn->type_kind == CTN_TYPE_KIND_FLOAT) {
      switch (ctn->size / ctn->num_components) {
      case 2:
         return glsl_vector_type(GLSL_TYPE_FLOAT16, ctn->num_components);
      case 4:
         return glsl_vector_type(GLSL_TYPE_FLOAT, ctn->num_components);
      case 8:
         return glsl_vector_type(GLSL_TYPE_DOUBLE, ctn->num_components);
      default:
         UNREACHABLE("invalid float size");
      }
   }

   if (ctn->type_kind == CTN_TYPE_KIND_INTEGER) {
      /* void */
      if (!ctn->size)
         return glsl_uint8_t_type();
      switch (ctn->size / ctn->num_components) {
      case 1:
         return ctn->basic.is_bool ? glsl_vector_type(GLSL_TYPE_BOOL, ctn->num_components)
                                   : glsl_vector_type(GLSL_TYPE_UINT8, ctn->num_components);
      case 2:
         return glsl_vector_type(GLSL_TYPE_UINT16, ctn->num_components);
      case 4:
         return glsl_vector_type(GLSL_TYPE_UINT, ctn->num_components);
      case 8:
         return glsl_vector_type(GLSL_TYPE_UINT64, ctn->num_components);
      default:
         UNREACHABLE("invalid integer size");
      }
   }

   return 0;
}

struct ctn_composite_member *
ctn_find_composite_member(struct ctn_type *type, const char *name)
{
   assert(type->type_kind == CTN_TYPE_KIND_COMPOSITE);
   foreach_list_typed (struct ctn_composite_member, member, member_link, &type->composite.members) {
      if (!strcmp(member->name, name))
         return member;
   }
   return NULL;
}

static void
ctn_make_int_type(size_t size, unsigned num_components, const char *name, bool is_signed, struct ctn_type *type)
{
   char *full_name;
   asprintf(&full_name, "%s%u", name, num_components);

   type->type_kind = CTN_TYPE_KIND_INTEGER;
   type->name = full_name;
   type->size = type->align = MAX2(size, 1);
   type->size *= num_components;
   type->index_stride = type->size;
   type->num_components = num_components;
   type->basic.is_bool = size == 0;
   type->basic.is_signed = is_signed;
}

static void
ctn_make_float_type(size_t size, unsigned num_components, const char *name, struct ctn_type *type)
{
   char *full_name;
   asprintf(&full_name, "%s%u", name, num_components);

   type->type_kind = CTN_TYPE_KIND_FLOAT;
   type->name = full_name;
   type->size = type->align = size;
   type->size *= num_components;
   type->index_stride = type->size;
   type->num_components = num_components;
   type->basic.is_signed = false;
}

struct ctn_type *
ctn_bool(struct ctn_nir_program *prog, unsigned num_components)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->bool_type[num_components - 1];
}

struct ctn_type *
ctn_half(struct ctn_nir_program *prog, unsigned num_components)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->half_type[num_components - 1];
}

struct ctn_type *
ctn_float(struct ctn_nir_program *prog, unsigned num_components)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->float_type[num_components - 1];
}

struct ctn_type *
ctn_double(struct ctn_nir_program *prog, unsigned num_components)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->double_type[num_components - 1];
}

struct ctn_type *
ctn_char(struct ctn_nir_program *prog, unsigned num_components, bool is_signed)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->char_type[num_components - 1][(int)!!is_signed];
}

struct ctn_type *
ctn_short(struct ctn_nir_program *prog, unsigned num_components, bool is_signed)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->short_type[num_components - 1][(int)!!is_signed];
}

struct ctn_type *
ctn_int(struct ctn_nir_program *prog, unsigned num_components, bool is_signed)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->int_type[num_components - 1][(int)!!is_signed];
}

struct ctn_type *
ctn_long(struct ctn_nir_program *prog, unsigned num_components, bool is_signed)
{
   assert(num_components >= 1 && num_components <= 4);
   return &prog->long_type[num_components - 1][(int)!!is_signed];
}

void
ctn_nir_program_init(struct ctn_nir_program *program)
{
   exec_list_make_empty(&program->functions);
   exec_list_make_empty(&program->globals);

   glsl_type_singleton_init_or_ref();

   static const nir_shader_compiler_options ctn_opts = {};
   program->shader = nir_shader_create(NULL, MESA_SHADER_COMPUTE, &ctn_opts);
   program->shader->info.internal = true;
   program->shader->info.cs.ptr_size = 64;

   program->void_type.name = "void";
   program->void_type.index_stride = 1;
   program->void_type.num_components = 1;
   program->any_type.name = "any";
   program->any_type.type_kind = CTN_TYPE_KIND_ANY;
   program->any_type.num_components = 1;
   for (unsigned i = 1; i <= 4; ++i) {
      ctn_make_int_type(0, i, "bool", false, ctn_bool(program, i));
      ctn_make_int_type(1, i, "char", true, ctn_char(program, i, true));
      ctn_make_int_type(1, i, "unsigned char", false, ctn_char(program, i, false));
      ctn_make_int_type(2, i, "short", true, ctn_short(program, i, true));
      ctn_make_int_type(2, i, "unsigned short", false, ctn_short(program, i, false));
      ctn_make_int_type(4, i, "int", true, ctn_int(program, i, true));
      ctn_make_int_type(4, i, "unsigned int", false, ctn_int(program, i, false));
      ctn_make_int_type(8, i, "long", true, ctn_long(program, i, true));
      ctn_make_int_type(8, i, "unsigned long", false, ctn_long(program, i, false));
      ctn_make_float_type(2, i, "half", ctn_half(program, i));
      ctn_make_float_type(4, i, "float", ctn_float(program, i));
      ctn_make_float_type(8, i, "double", ctn_double(program, i));
   }
}
