/*
 * Copyright © 2016 Collabora, Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "pan_nir.h"
#include "nir_builder.h"

static bool
assert_ssa_def_is_not_1bit(nir_def *def, UNUSED void *unused)
{
   assert(def->bit_size > 1);
   return true;
}

static nir_def *
convert_bool(nir_builder *b, nir_def *src, unsigned dst_bit_size)
{
   /* Use unsigned for down-casts */
   if (dst_bit_size <= src->bit_size)
      return nir_u2uN(b, src, dst_bit_size);
   else if (dst_bit_size == 16)
      return nir_i2i16(b, src);
   else if (dst_bit_size == 32)
      return nir_b2b32(b, src);
   else
      UNREACHABLE("Unsupported bool bit size");
}

static void
resize_bool_alu_source(nir_builder *b, nir_alu_instr *alu,
                       uint32_t src_idx, uint32_t bit_size)
{
   if (nir_src_bit_size(alu->src[src_idx].src) == bit_size)
      return;

   b->cursor = nir_before_instr(&alu->instr);
   nir_def *src = nir_ssa_for_alu_src(b, alu, src_idx);
   nir_def *new_src = convert_bool(b, src, bit_size);

   nir_src_rewrite(&alu->src[src_idx].src, new_src);

   /* The swizzle will have been handled by the conversion instruction
    * so we can reset it back to the default
    */
   for (unsigned j = 0; j < NIR_MAX_VEC_COMPONENTS; j++)
      alu->src[src_idx].swizzle[j] = j;
}

static nir_op
nir_to_pan_cmp(nir_op op)
{
   switch (op) {
#define CASE_CMP(cmp) case nir_op_##cmp: return nir_op_##cmp##_pan
      CASE_CMP(flt);
      CASE_CMP(fge);
      CASE_CMP(feq);
      CASE_CMP(fneu);
      CASE_CMP(ilt);
      CASE_CMP(ige);
      CASE_CMP(ieq);
      CASE_CMP(ine);
      CASE_CMP(ult);
      CASE_CMP(uge);
#undef CASE_CMP
      default: UNREACHABLE("Invalid comparison");
   }
}

static bool
lower_alu_instr(nir_builder *b, nir_alu_instr *alu)
{
   const nir_op_info *op_info = &nir_op_infos[alu->op];

   /* For operations that can take multiple boolean sources we need to ensure
    * that all booleans have the same bit-size
    */
   switch (alu->op) {
   case nir_op_mov:
   case nir_op_vec2:
   case nir_op_vec3:
   case nir_op_vec4:
   case nir_op_vec5:
   case nir_op_vec8:
   case nir_op_vec16:
   case nir_op_inot:
   case nir_op_iand:
   case nir_op_ior:
   case nir_op_ixor:
      if (alu->def.bit_size > 1)
         return false; /* Not a boolean instruction */

      alu->def.bit_size = 16;
      return true;

   case nir_op_b2b1: {
      b->cursor = nir_before_instr(&alu->instr);
      nir_def *b16 = convert_bool(b, nir_ssa_for_alu_src(b, alu, 0), 16);
      nir_def_replace(&alu->def, b16);
      return true;
   }

   case nir_op_bcsel:
      if (alu->def.bit_size == 1)
         alu->def.bit_size = 16;
      resize_bool_alu_source(b, alu, 0, alu->def.bit_size);
      alu->op = nir_op_bcsel_pan;
      return true;

   case nir_op_flt:
   case nir_op_fge:
   case nir_op_feq:
   case nir_op_fneu:
   case nir_op_ilt:
   case nir_op_ige:
   case nir_op_ieq:
   case nir_op_ine:
   case nir_op_ult:
   case nir_op_uge:
      assert(alu->def.bit_size == 1);

      alu->op = nir_to_pan_cmp(alu->op);
      assert(nir_src_bit_size(alu->src[0].src) ==
             nir_src_bit_size(alu->src[1].src));
      alu->def.bit_size = nir_src_bit_size(alu->src[0].src);

      if (alu->def.bit_size != 16) {
         b->cursor = nir_after_instr(&alu->instr);
         nir_def *b16 = convert_bool(b, &alu->def, 16);
         nir_def_rewrite_uses_after(&alu->def, b16);
      }
      return true;

   default:
      assert(alu->def.bit_size > 1);
      for (unsigned i = 0; i < op_info->num_inputs; i++)
         assert(alu->src[i].src.ssa->bit_size > 1);
      return false;
   }
}

static bool
lower_load_const_instr(nir_load_const_instr *load)
{
   if (load->def.bit_size > 1)
      return false;

   for (unsigned i = 0; i < load->def.num_components; i++)
      load->value[i] = nir_const_value_for_bool(load->value[i].b, 16);

   load->def.bit_size = 16;
   return true;
}

static bool
lower_bool_def_to_16bit(nir_def *def)
{
   if (def->bit_size > 1)
      return false;

   def->bit_size = 16;
   return true;
}

static bool
lower_bool_def_to_32bit(nir_builder *b, nir_def *def)
{
   if (def == NULL || def->bit_size > 1)
      return false;

   def->bit_size = 32;

   b->cursor = nir_after_instr(nir_def_instr(def));
   nir_def *res16 = convert_bool(b, def, 16);
   nir_def_rewrite_uses_after(def, res16);

   return true;
}

static bool
lower_tex_instr(nir_builder *b, nir_tex_instr *tex)
{
   bool progress = lower_bool_def_to_32bit(b, &tex->def);
   if (tex->dest_type == nir_type_bool1) {
      tex->dest_type = nir_type_bool32;
      progress = true;
   }
   return progress;
}

static bool
lower_bool_to_bitsize_instr(nir_builder *b,
                            nir_instr *instr,
                            UNUSED void *cb_data)
{
   switch (instr->type) {
   case nir_instr_type_alu:
      return lower_alu_instr(b, nir_instr_as_alu(instr));

   case nir_instr_type_load_const:
      return lower_load_const_instr(nir_instr_as_load_const(instr));

   case nir_instr_type_phi:
   case nir_instr_type_undef:
      return lower_bool_def_to_16bit(nir_instr_def(instr));

   case nir_instr_type_intrinsic:
      return lower_bool_def_to_32bit(b, nir_instr_def(instr));

   case nir_instr_type_tex:
      return lower_tex_instr(b, nir_instr_as_tex(instr));

   default:
      nir_foreach_def(instr, assert_ssa_def_is_not_1bit, NULL);
      return false;
   }
}

bool
pan_nir_lower_bool_to_16bit(nir_shader *shader)
{
   return nir_shader_instructions_pass(shader, lower_bool_to_bitsize_instr,
                                       nir_metadata_control_flow,
                                       NULL);
}
