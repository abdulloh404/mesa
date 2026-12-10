/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "ac_nir.h"
#include "nir.h"
#include "nir_builder.h"

/* This pass lower 8bit integer dot with a factor used by multiple dots
 * or a constant factor for GFX9+ hardware without single instruction
 * dot opcodes.
 * This lowering uses packed 16bit extracts and v_mad_i32_i16,
 * for less VALU usage than v_mul_i32_i24_sdwa and lower register
 * pressure than 32bit extracts and v_mad_i32_i24.
 * It also keeps constants packed to reduce scalar moves on GFX9.
 */

static bool
is_idot8(nir_op op) {
   switch (op) {
   case nir_op_udot_4x8_uadd:
   case nir_op_sdot_4x8_iadd:
   case nir_op_sudot_4x8_iadd: return true;
   default: return false;
   }
}

static bool
is_idot8_sat(nir_op op) {
   switch (op) {
   case nir_op_udot_4x8_uadd_sat:
   case nir_op_sdot_4x8_iadd_sat:
   case nir_op_sudot_4x8_iadd_sat: return true;
   default: return false;
   }
}

static unsigned
idot8_signed_mask(nir_op op) {
   switch (op) {
   case nir_op_udot_4x8_uadd_sat:
   case nir_op_udot_4x8_uadd: return 0x0;
   case nir_op_sdot_4x8_iadd_sat:
   case nir_op_sdot_4x8_iadd: return 0x3;
   case nir_op_sudot_4x8_iadd_sat:
   case nir_op_sudot_4x8_iadd: return 0x1;
   default: UNREACHABLE("invalid idot");
   }
}

static nir_def *
extract_byte(nir_builder *b, nir_def *src, unsigned idx, bool sext)
{
   if (sext)
      return nir_extract_i8_imm(b, src, idx);
   else
      return nir_extract_u8_imm(b, src, idx);
}

static bool
should_lower_src(nir_def *def)
{
   return nir_def_is_const(def) || (nir_def_instr(def)->pass_flags / def->num_components) >= 2;
}

static nir_def *
build_idot_const(nir_builder *b, nir_op dot_op, nir_scalar src0, nir_scalar src1, nir_scalar src2)
{
   /* For uniform idot, the nir_opt_algebraic lowering is better. */
   if (!src0.def->divergent && !src1.def->divergent)
      return NULL;

   /* Determine profitabilty */
   if (!should_lower_src(src0.def) && !should_lower_src(src1.def))
      return NULL;

   unsigned signed_mask = idot8_signed_mask(dot_op);

   if (!src1.def->divergent) {
      SWAP(src0, src1);
      signed_mask = ((signed_mask << 1) | (signed_mask >> 1)) & 0x3;
   }

   nir_def *srcs_16bit[2] = {
      nir_unpack_32_2x16(b, nir_mov_scalar(b, src0)),
      nir_unpack_32_2x16(b, nir_mov_scalar(b, src1)),
   };

   nir_def *acc = src2.def ? nir_mov_scalar(b, src2) : nir_imm_int(b, 0);

   /* Use unpacked extract to prevent producing SGPR->VGPR moves. */
   const bool unpacked_src0 = !nir_scalar_is_const(src0) && !src0.def->divergent;

   for (unsigned byte_idx = 0; byte_idx < 2; byte_idx++) {
      nir_def *mad_src[2];
      for (unsigned src_idx = unpacked_src0; src_idx < 2; src_idx++) {
         mad_src[src_idx] = extract_byte(b, srcs_16bit[src_idx], byte_idx,
                                         signed_mask & BITFIELD_BIT(src_idx));

         mad_src[src_idx] = nir_pack_32_2x16(b, mad_src[src_idx]);
      }

      if (unpacked_src0) {
         bool src0_sext = signed_mask & BITFIELD_BIT(0);
         nir_def *src0_lo = extract_byte(b, nir_mov_scalar(b, src0), byte_idx, src0_sext);
         nir_def *src0_hi = extract_byte(b, nir_mov_scalar(b, src0), 2 + byte_idx, src0_sext);

         acc = nir_imadlo_16x16_amd(b, src0_lo, mad_src[1], acc);
         acc = nir_imadlohi_16x16_amd(b, src0_hi, mad_src[1], acc);
      } else {
         acc = nir_imadlo_16x16_amd(b, mad_src[0], mad_src[1], acc);
         acc = nir_imadhi_16x16_amd(b, mad_src[0], mad_src[1], acc);
      }
   }

   return acc;
}


static bool
lower_idot_const(nir_builder *b, nir_alu_instr *alu)
{
   if (alu->def.num_components != 1 || alu->def.bit_size != 32)
      return false;

   if (list_is_empty(&alu->def.uses)) {
      nir_instr_remove(&alu->instr);
      return true;
   }


   nir_def *replace = NULL;
   if (alu->op == nir_op_iadd) {
      /* This pass runs very early (before nir_opt_algebraic lowers integer dot),
       * so we have to fuse adds into an empty accumulator ourselves.
       */
      for (unsigned i = 0; i < 2; i++) {
         nir_scalar s = nir_scalar_resolved(alu->src[i].src.ssa, alu->src[i].swizzle[0]);
         if (!nir_scalar_is_alu(s) || !is_idot8(nir_scalar_alu_op(s)))
            continue;

         nir_alu_instr *dot = nir_scalar_as_alu(s);
         if (!list_is_singular(&dot->def.uses))
            continue;

         nir_scalar idot_acc = nir_scalar_chase_alu_src(s, 2);
         if (nir_scalar_is_const(idot_acc) && nir_scalar_as_uint(idot_acc) == 0) {
            b->cursor = nir_after_instr(&alu->instr);
            replace = build_idot_const(b, nir_scalar_alu_op(s),
                                       nir_scalar_chase_alu_src(s, 0),
                                       nir_scalar_chase_alu_src(s, 1),
                                       nir_scalar_resolved(alu->src[!i].src.ssa, alu->src[!i].swizzle[0]));

            if (replace)
               break;
         }
      }
   } else if (is_idot8(alu->op)) {
      b->cursor = nir_after_instr(&alu->instr);
      replace = build_idot_const(b, alu->op,
                                 nir_scalar_resolved(alu->src[0].src.ssa, alu->src[0].swizzle[0]),
                                 nir_scalar_resolved(alu->src[1].src.ssa, alu->src[1].swizzle[0]),
                                 nir_scalar_resolved(alu->src[2].src.ssa, alu->src[2].swizzle[0]));
   } else if (is_idot8_sat(alu->op)) {
      b->cursor = nir_after_instr(&alu->instr);
      replace = build_idot_const(b, alu->op,
                                 nir_scalar_resolved(alu->src[0].src.ssa, alu->src[0].swizzle[0]),
                                 nir_scalar_resolved(alu->src[1].src.ssa, alu->src[1].swizzle[0]),
                                 nir_get_scalar(NULL, 0));

      if (replace) {
         /* The dot product with zero acc won't overflow, so we just need
          * saturation when adding the original acc.
          */
         if (alu->op == nir_op_udot_4x8_uadd_sat)
            replace = nir_uadd_sat(b, replace, nir_ssa_for_alu_src(b, alu, 2));
         else
            replace = nir_iadd_sat(b, replace, nir_ssa_for_alu_src(b, alu, 2));
      }
   }

   if (!replace)
      return false;

   nir_def_replace(&alu->def, replace);
   return true;
}

bool
ac_nir_lower_idot_cse(nir_shader *shader)
{
   bool progress = false;

   nir_foreach_function_impl(impl, shader) {
      bool run_pass = false;
      nir_foreach_block(block, impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type == nir_instr_type_alu) {
               nir_alu_instr *alu = nir_instr_as_alu(instr);

               if (is_idot8(alu->op) || is_idot8_sat(alu->op)) {
                  run_pass = true;

                  for (unsigned i = 0; i < 2; i++) {
                     /* Count the idot uses in pass flags */
                     uint8_t *count = &nir_def_instr(alu->src[i].src.ssa)->pass_flags;
                     if (*count < UINT8_MAX)
                        *count = *count + 1;
                  }
               }
            }

            instr->pass_flags = 0;
         }
      }

      if (!run_pass) {
         nir_no_progress(impl);
         continue;
      }

      bool impl_progress = false;
      nir_builder b = nir_builder_create(impl);
      b.constant_fold_alu = true;

      nir_metadata_require(impl, nir_metadata_divergence);

      nir_foreach_block_reverse(block, impl) {
         nir_foreach_instr_reverse_safe(instr, block) {
            if (instr->type == nir_instr_type_alu)
               impl_progress |= lower_idot_const(&b, nir_instr_as_alu(instr));
         }
      }

      progress |= nir_progress(impl_progress, impl, nir_metadata_control_flow);
   }

   return progress;
}
