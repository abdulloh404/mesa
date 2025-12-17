/*
 * Copyright (C) 2025-2026 Collabora, Ltd.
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
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "compiler/nir/nir_builder.h"
#include "panfrost/model/pan_model.h"
#include "pan_nir.h"

static void
pilot_def_size(nir_def *def, unsigned *size, unsigned *alignment,
               nir_preamble_class *class)
{
   unsigned bit_size = def->bit_size == 1 ? 32 : def->bit_size;
   unsigned bits = bit_size * def->num_components;
   *size = align(bits / 8, 4);
   *alignment = 4;
   *class = nir_preamble_class_general;
}

static float
pilot_instr_cost(nir_instr *instr, const void *data)
{
   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      if (alu->def.bit_size == 64 || alu->src[0].src.ssa->bit_size == 64)
         return 10.0;

      /* Shrug */
      return 2.0;
   }

   case nir_instr_type_tex:
      return 20.0;

   case nir_instr_type_intrinsic:
      switch (nir_instr_as_intrinsic(instr)->intrinsic) {
      case nir_intrinsic_load_ubo:
      case nir_intrinsic_load_global:
      case nir_intrinsic_load_global_constant:
      case nir_intrinsic_load_ssbo:
         return 20.0;
      default:
         /* Assume it's a sysval or something */
         return 0.0;
      }

   case nir_instr_type_load_const:
   case nir_instr_type_undef:
      return 0.0;

   default:
      return 1.0;
   }
}

static float
pilot_rewrite_cost(nir_def *def, const void *data)
{
   unsigned bit_size = def->bit_size == 1 ? 32 : def->bit_size;
   unsigned bits = bit_size * def->num_components;
   unsigned dwords = DIV_ROUND_UP(bits, 32);

   bool needs_mov = false;
   nir_foreach_use(use, def) {
      nir_instr *parent_instr = nir_src_use_instr(use);
      switch (parent_instr->type) {
      case nir_instr_type_tex:
      case nir_instr_type_intrinsic:
         needs_mov = true;
         break;
      default:
         break;
      }
   }

   /* It's not a mov but booleans require a conversion */
   if (def->bit_size == 1)
      needs_mov = true;

   /* We want rewrites to always cost something or else we'll pull constants
    * and undefs into the pilot shader.
    */
   return needs_mov ? dwords * 2.0 : 1.0;
}

static bool
pilot_avoid_instr(const nir_instr *instr, const void *data)
{
   return false;
}

static bool
lower_pilot_intr(nir_builder *b, nir_intrinsic_instr *intr, void *data)
{
   const struct pan_nir_opt_pilot_params *p = data;

   switch (intr->intrinsic) {
   case nir_intrinsic_load_subgroup_size: {
      b->cursor = nir_before_instr(&intr->instr);
      unsigned sg_size = pan_subgroup_size(p->arch);
      nir_def_replace(&intr->def, nir_imm_int(b, sg_size));
      return true;
   }

   case nir_intrinsic_load_preamble: {
      b->cursor = nir_before_instr(&intr->instr);

      uint32_t offset = p->fau_pilot_data_offset_B + nir_intrinsic_base(intr);
      assert(offset % 4 == 0);

      unsigned bit_size = intr->def.bit_size == 1 ? 32 : intr->def.bit_size;
      unsigned bits = bit_size * intr->def.num_components;
      nir_def *val = nir_load_push_constant(b,
         DIV_ROUND_UP(bits, 32), 32, nir_imm_int(b, offset));

      val = nir_bitcast_vector(b, val, bit_size);
      val = nir_trim_vector(b, val, intr->def.num_components);

      if (intr->def.bit_size == 1)
         val = nir_b2b1(b, val);

      nir_def_replace(&intr->def, val);
      return true;
   }

   case nir_intrinsic_store_preamble: {
      b->cursor = nir_before_instr(&intr->instr);

      nir_def *val = intr->src[0].ssa;
      if (val->bit_size == 1)
         val = nir_b2b32(b, val);

      nir_def *push_const_buf = nir_load_push_constant(
         b, 1, 64, nir_imm_int(b, p->fau_addr_offset_B));

      uint32_t offset = p->fau_pilot_data_offset_B + nir_intrinsic_base(intr);

      nir_store_global(b, val, nir_iadd_imm(b, push_const_buf, offset),
                       .align_mul = 4);

      nir_instr_remove(&intr->instr);
      return true;
   }

   default:
      return false;
   }
}

bool
pan_nir_opt_pilot(nir_shader *nir, struct pan_nir_opt_pilot_params *p)
{
   bool progress = false;

   const nir_opt_preamble_options preamble_opts = {
      .subgroup_size_uniform = true,
      .def_size = pilot_def_size,
      .preamble_storage_size = {
         [nir_preamble_class_general] = p->fau_pilot_data_space_B,
      },
      .instr_cost_cb = pilot_instr_cost,
      .rewrite_cost_cb = pilot_rewrite_cost,
      .avoid_instr_cb = pilot_avoid_instr,
   };
   NIR_PASS(progress, nir, nir_opt_preamble, &preamble_opts,
            &p->pilot_data_size_B);
   if (!progress)
      return false;

   /* nir_opt_preamble() can create a preamble that stores nothing, e.g. when
    * no candidate fits in the remaining FAU space. That pilot would do no
    * useful work, so drop it instead of launching an empty compute job.
    */
   if (p->pilot_data_size_B == 0) {
      nir_function_impl *entrypoint = nir_shader_get_entrypoint(nir);
      exec_node_remove(&entrypoint->preamble->node);
      entrypoint->preamble = NULL;
      return false;
   }

   NIR_PASS(progress, nir, nir_shader_intrinsics_pass, lower_pilot_intr,
            nir_metadata_control_flow, p);

   return progress;
}
