/*
 * Copyright © 2025 Red Hat
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

/*
 * This pass lowers byte-offset memory accesses to system value variables.
 *
 * Some SPIR-V generators (notably SYCL/DPC++) treat system values like
 * GlobalInvocationId as addressable memory and access individual components
 * via byte offsets. For example, to get GlobalInvocationId.y, they might:
 *
 *   1. Take pointer to GlobalInvocationId (system u64vec3)
 *   2. Cast to uint8_t*
 *   3. Add offset 8 (ptr_as_array)
 *   4. Cast to uint64_t*
 *   5. Load
 *
 * This pattern doesn't work with nir_lower_system_values which expects
 * direct deref_var loads. This pass recognizes the pattern and converts
 * it to a proper vector load + channel extract.
 *
 * Must run BEFORE nir_lower_system_values.
 */

#include "nir.h"
#include "nir_builder.h"

/* Try to get a deref instruction from an SSA def, tracing through movs */
static nir_deref_instr *
ssa_to_deref(nir_def *def)
{
   if (!def)
      return NULL;

   nir_instr *instr = nir_def_instr(def);

   /* Direct deref */
   if (instr->type == nir_instr_type_deref)
      return nir_instr_as_deref(instr);

   /* Trace through mov/copy instructions */
   if (instr->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      if (alu->op == nir_op_mov)
         return ssa_to_deref(alu->src[0].src.ssa);
   }

   return NULL;
}

/* Walk up a deref chain to find the root variable, if it's a system value */
static nir_variable *
get_sysval_var(nir_deref_instr *deref)
{
   while (deref) {
      if (deref->deref_type == nir_deref_type_var) {
         if (deref->var->data.mode == nir_var_system_value)
            return deref->var;
         return NULL;
      }

      if (deref->deref_type == nir_deref_type_cast ||
          deref->deref_type == nir_deref_type_ptr_as_array ||
          deref->deref_type == nir_deref_type_array) {
         /* Try to get parent deref, tracing through movs */
         nir_deref_instr *parent = ssa_to_deref(deref->parent.ssa);
         if (!parent) {
            /* Can't trace further */
            return NULL;
         }
         deref = parent;
         continue;
      }

      /* Other deref types - give up */
      return NULL;
   }
   return NULL;
}

/* Try to compute the constant byte offset from the system value base */
static bool
get_byte_offset(nir_deref_instr *deref, int64_t *offset_out)
{
   int64_t offset = 0;

   while (deref) {
      if (deref->deref_type == nir_deref_type_var) {
         *offset_out = offset;
         return true;
      }

      if (deref->deref_type == nir_deref_type_cast) {
         /* Casts don't change the offset */
         nir_deref_instr *parent = ssa_to_deref(deref->parent.ssa);
         if (!parent)
            return false;
         deref = parent;
         continue;
      }

      if (deref->deref_type == nir_deref_type_ptr_as_array) {
         nir_deref_instr *parent = ssa_to_deref(deref->parent.ssa);
         if (!parent)
            return false;

         /* Get the stride from parent type */
         unsigned stride = glsl_get_explicit_stride(parent->type);
         if (stride == 0)
            stride = glsl_get_bit_size(parent->type) / 8;
         if (stride == 0)
            return false;

         /* Index must be constant */
         if (!nir_src_is_const(deref->arr.index))
            return false;

         int64_t index = nir_src_as_int(deref->arr.index);
         offset += index * stride;
         deref = parent;
         continue;
      }

      if (deref->deref_type == nir_deref_type_array) {
         nir_deref_instr *parent = ssa_to_deref(deref->parent.ssa);
         if (!parent)
            return false;

         /* Get element size */
         unsigned elem_size = glsl_get_bit_size(deref->type) / 8;
         if (elem_size == 0)
            return false;

         /* Index must be constant */
         if (!nir_src_is_const(deref->arr.index))
            return false;

         int64_t index = nir_src_as_int(deref->arr.index);
         offset += index * elem_size;
         deref = parent;
         continue;
      }

      return false;
   }

   return false;
}

static bool
lower_sysval_mem_access(nir_builder *b, nir_intrinsic_instr *intrin,
                        void *cb_data)
{
   if (intrin->intrinsic != nir_intrinsic_load_deref)
      return false;

   nir_deref_instr *deref = nir_src_as_deref(intrin->src[0]);
   if (!deref)
      return false;

   /* Check if this deref chain leads to a system value */
   nir_variable *var = get_sysval_var(deref);
   if (!var)
      return false;

   /* Get the byte offset into the system value */
   int64_t byte_offset;
   if (!get_byte_offset(deref, &byte_offset))
      return false;

   /* Get info about the system value type */
   const struct glsl_type *var_type = var->type;
   unsigned num_components = glsl_get_vector_elements(var_type);
   unsigned bit_size = glsl_get_bit_size(var_type);
   unsigned elem_size = bit_size / 8;

   if (num_components == 0 || elem_size == 0)
      return false;

   /* Calculate which component this offset corresponds to */
   if (byte_offset < 0 || byte_offset % elem_size != 0)
      return false;

   unsigned component = byte_offset / elem_size;
   if (component >= num_components)
      return false;

   b->cursor = nir_before_instr(&intrin->instr);

   /* Load the entire system value via a simple deref_var + load_deref */
   nir_deref_instr *var_deref = nir_build_deref_var(b, var);
   nir_def *full_load = nir_load_deref(b, var_deref);

   /* Extract the component we want */
   nir_def *result = nir_channel(b, full_load, component);

   /* Replace uses of the original load */
   nir_def_rewrite_uses(&intrin->def, result);
   nir_instr_remove(&intrin->instr);

   return true;
}

bool
nir_lower_sysval_to_mem(nir_shader *shader)
{
   return nir_shader_intrinsics_pass(shader, lower_sysval_mem_access,
                                     nir_metadata_control_flow, NULL);
}
