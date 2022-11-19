/*
 * Copyright © 2022 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "util/lut.h"
#include "brw_shader.h"
#include "brw_cfg.h"

static int64_t
src_as_int(const brw_reg &src)
{
   assert(src.file == IMM);

   switch (src.type) {
   case BRW_TYPE_W:
   case BRW_TYPE_UW:
      return (int64_t)(int16_t)(src.ud & 0xffff);

   case BRW_TYPE_D:
   case BRW_TYPE_UD:
      return (int64_t)src.d;

   case BRW_TYPE_Q:
   case BRW_TYPE_UQ:
      return src.d64;

   default:
      UNREACHABLE("Invalid integer type.");
   }
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  g48<8,8,1>UD    0UD
 *
 * becomes
 *
 *         and(8)  g47<1>UD  g48<8,8,1>UD    g20<8,8,1>UD
 *
 * No source modifiers allowed.
 */
static bool
try_replace_with_and(UNUSED brw_shader &s, brw_inst *inst,
                     const brw_inst *scan_inst, int false_src)
{
   assert(scan_inst->src[0].file != IMM);
   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   if ((inst->src[false_src].is_zero() ||
        inst->src[true_src].is_zero()) &&
       !inst->src[0].is_accumulator() &&
       !inst->src[1].is_accumulator() &&
       !inst->saturate &&
       (inst->dst.is_grf() || inst->dst.is_null()) &&
       !inst->src[0].negate && !inst->src[0].abs &&
       !inst->src[1].negate && !inst->src[1].abs) {
      inst->opcode = BRW_OPCODE_AND;

      /* Force everything to be either UW or UD. */
      const brw_reg_type type = brw_int_type(brw_type_size_bytes(inst->dst.type), false);

      inst->dst = retype(inst->dst, type);

      const bool negate = !inst->src[false_src].is_zero();

      inst->src[1] = retype(inst->src[negate ? false_src : true_src] , type);

      if (brw_type_size_bytes(inst->dst.type) == 2)
         inst->src[0] = subscript(scan_inst->src[0], type, 0);
      else
         inst->src[0] = retype(scan_inst->src[0], type);

      assert(inst->src[0].file != IMM);

      if (negate)
         inst->src[0].negate = !inst->src[0].negate;

      set_predicate(BRW_PREDICATE_NONE, inst);
      return true;
   }

   return false;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (-f0.0) sel(8)  g47<1>UD  g48<8,8,1>UD    0xffffffffUD
 *
 * becomes
 *
 *         or(8)   g47<1>UD  g48<8,8,1>UD    g20<8,8,1>UD
 *
 * No source modifiers allowed.
 */
static bool
try_replace_with_or(UNUSED brw_shader &s, brw_inst *inst,
                    const brw_inst *scan_inst, int false_src)
{
   assert(scan_inst->src[0].file != IMM);
   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   if ((inst->src[false_src].is_all_ones() ||
        inst->src[true_src].is_all_ones()) &&
       !inst->src[0].is_accumulator() &&
       !inst->src[1].is_accumulator() &&
       !inst->saturate &&
       (inst->dst.is_grf() || inst->dst.is_null()) &&
       !inst->src[0].negate && !inst->src[0].abs &&
       !inst->src[1].negate && !inst->src[1].abs) {
      inst->opcode = BRW_OPCODE_OR;

      /* Force everything to be either UW or UD. */
      const brw_reg_type type = brw_int_type(brw_type_size_bytes(inst->dst.type), false);

      inst->dst = retype(inst->dst, type);

      const bool negate = !inst->src[true_src].is_all_ones();

      inst->src[1] = retype(inst->src[negate ? true_src : false_src], type);

      if (brw_type_size_bytes(inst->dst.type) == 2)
         inst->src[0] = subscript(scan_inst->src[0], type, 0);
      else
         inst->src[0] = retype(scan_inst->src[0], type);

      assert(inst->src[0].file != IMM);

      if (negate)
         inst->src[0].negate = !inst->src[0].negate;

      set_predicate(BRW_PREDICATE_NONE, inst);
      return true;
   }

   return false;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  g48<8,8,1>UD    g49<8,8,1>UD
 *
 * becomes
 *
 *         csel.nz(8) g47<1>D  g48<8,8,1>D   g49<8,8,1>D     g20<8,8,1>D
 *
 * Also
 *
 *         b2f.nz  null      g20<8,8,1>UD
 * (+f0.0) sel(8)  g47<1>D   g48<8,8,1>UD    0UD
 *
 * becomes
 *
 *         csel.nz(8) g47<1>D  g48<8,8,1>D   g20<8,8,1>D     g20<8,8,1>D
 *
 * To pick the false value from the original select, the condition must also
 * be zero, so it can be used in place of the constant zero. There are similar
 * rules for +1 and -1.
 *
 * No constant sources other than zero or ±1 are allowed. Only type_sz == 4
 * allowed because 3-source instructions can't have a stride.
 */
static bool
try_replace_with_integer_csel_of_bool(brw_shader &s, brw_inst *inst,
                                      const brw_inst *scan_inst, int false_src)
{
   if (s.devinfo->ver < 11 ||
       (!inst->dst.is_grf() && !inst->dst.is_null()) ||
       !brw_type_is_int(inst->dst.type) ||
       brw_type_size_bytes(inst->dst.type) != 4)
      return false;

   brw_reg tmp[2] = { inst->src[0], inst->src[1] };

   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   if (!inst->src[true_src].is_grf()) {
      /* The is_all_ones case should be handled by try_replace_with_or unless
       * either the other source has source modifiers or the sel has a
       * saturate modifier.
       */
      if (inst->src[true_src].is_all_ones())
         tmp[true_src] = scan_inst->src[0];
      else if (inst->src[true_src].is_one())
         tmp[true_src] = negate(scan_inst->src[0]);
      else
         return false;
   }

   if (!inst->src[false_src].is_grf()) {
      /* The is_zero case should be handled by try_replace_with_and unless
       * either the other source has source modifiers or the sel has a
       * saturate modifier.
       */
      if (inst->src[false_src].is_zero())
         tmp[false_src] = scan_inst->src[0];
      else
         return false;
   }

   inst = brw_transform_inst(s, inst, BRW_OPCODE_CSEL, 3);

   /* Force everything to be D. */
   const brw_reg_type type = brw_int_type(brw_type_size_bytes(inst->dst.type), true);

   inst->dst = retype(inst->dst, type);
   inst->src[0] = retype(tmp[true_src], type);
   inst->src[1] = retype(tmp[false_src], type);
   inst->src[2] = retype(scan_inst->src[0], type);

   inst->conditional_mod = BRW_CONDITIONAL_NZ;
   set_predicate(BRW_PREDICATE_NONE, inst);

   assert(inst->src[0].is_grf() && inst->src[1].is_grf() &&
          inst->src[2].is_grf());

   return true;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>F   g48<8,8,1>F    g49<8,8,1>F
 *
 * becomes
 *
 *         csel.nz(8) g47<1>F  g48<8,8,1>F  g49<8,8,1>F     g20<8,8,1>F
 *
 * This works because 0xffffffff is NaN, and NaN != 0.
 *
 * To pick the false value from the original select, the condition must also
 * be zero, so it can be used in place of the constant zero.
 *
 * No constant sources other than zero is allowed. Only type_sz == 4 allowed
 * because 3-source instructions can't have a stride.
 */
static bool
try_replace_with_float_csel_of_bool(brw_shader &s, brw_inst *inst,
                                    const brw_inst *scan_inst, int false_src)
{
   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   if (inst->dst.type != BRW_TYPE_F)
      return false;

   if (s.devinfo->ver == 9) {
      if (!inst->dst.is_grf() || !inst->src[true_src].is_grf())
         return false;

      if (!inst->src[false_src].is_grf() &&
          inst->src[false_src].file != IMM) {
         return false;
      }
   } else {
      if (!inst->dst.is_grf() && !inst->dst.is_accumulator())
         return false;

      if (!inst->src[false_src].is_grf() &&
          !inst->src[false_src].is_accumulator() &&
          inst->src[false_src].file != IMM) {
         return false;
      }

      if (s.devinfo->ver == 11) {
         /* The only source of CSEL that can be accumulator on Gfx11 is src1. The
          * rules are slightly more complex. See brw_opt_mac.cpp for more
          * details.
          */
         if (!inst->src[true_src].is_grf())
            return false;

         if (inst->src[false_src].is_accumulator() &&
             (inst->src[false_src].abs || inst->src[false_src].negate)) {
            return false;
         }
      } else if (s.devinfo->ver == 12) {
         if ((!inst->src[true_src].is_grf() &&
              !inst->src[true_src].is_accumulator())) {
            return false;
         }

         if (inst->src[true_src].is_accumulator() &&
             (inst->src[true_src].abs || inst->src[true_src].negate)) {
            return false;
         }

         if (inst->src[false_src].is_accumulator() &&
             (inst->src[false_src].abs || inst->src[false_src].negate)) {
            return false;
         }
      } else {
         if ((!inst->src[true_src].is_grf() &&
              !inst->src[true_src].is_accumulator())) {
            return false;
         }
      }
   }

   brw_reg tmp[2] = { inst->src[0], inst->src[1] };

   if (inst->src[false_src].file == IMM) {
      /* The "cast" to integer is important. Using the float is_zero() would
       * also match the bit pattern 0x80000000. Since sel doesn't flush
       * subnormal values or -0, this could change the behavior of the
       * instruction.
       *
       * The is_zero case should be handled by try_replace_with_and unless
       * either the other source has source modifiers or the sel has a
       * saturate modifier.
       */
      if (retype(inst->src[false_src], BRW_TYPE_D).is_zero())
         tmp[false_src] = retype(scan_inst->src[0], BRW_TYPE_F);
      else
         return false;
   }

   inst = brw_transform_inst(s, inst, BRW_OPCODE_CSEL, 3);

   inst->src[0] = tmp[true_src];
   inst->src[1] = tmp[false_src];
   inst->src[2] = retype(scan_inst->src[0], inst->dst.type);

   inst->conditional_mod = BRW_CONDITIONAL_NZ;
   set_predicate(BRW_PREDICATE_NONE, inst);

   assert((inst->src[0].is_grf() || inst->src[0].is_accumulator()) &&
          (inst->src[1].is_grf() || inst->src[1].is_accumulator()) &&
          inst->src[2].is_grf());

   return true;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  g48<8,8,1>UD    g49<8,8,1>UD
 *
 * becomes
 *
 *         bfn(8)  g47<1>UD  g20<8,8,1>UD    g48<8,8,1>UD    g49<8,8,1>UD
 *
 * No source modifiers allowed. No constant sources allowed. Must be 4-byte
 * values.
 */
static bool
try_replace_with_bfn(brw_shader &s, brw_inst *inst,
                     const brw_inst *scan_inst, int false_src)
{
   if (s.devinfo->verx10 < 125 ||
       brw_type_size_bytes(inst->dst.type) != 4 ||
       inst->saturate ||
       !inst->dst.is_grf() ||
       !(inst->src[0].is_grf() || inst->src[0].file == IMM)||
       !(inst->src[1].is_grf() || inst->src[1].file == IMM) ||
       inst->src[0].negate || inst->src[0].abs ||
       inst->src[1].negate || inst->src[1].abs)
      return false;

   brw_reg tmp[2] = { inst->src[0], inst->src[1] };
   unsigned lut = UTIL_LUT3((b & a) | (~b & c));

   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   /* Force everything to be UD. */
   const brw_reg_type type = BRW_TYPE_UD;

   const uint32_t mask = 0xffff0000;

   if (inst->src[0].file == IMM && inst->src[1].file == IMM) {
      const uint32_t true_val = inst->src[true_src].ud;
      const uint32_t false_val = inst->src[false_src].ud;
      const uint32_t masked_t_and_not_f = (true_val & ~false_val) & mask;
      const uint32_t masked_not_t_and_f = (~true_val & false_val) & mask;

      /* Try to adjust the values and the logical operation so that more of
       * the values will fit in UW.
       */
      if ((true_val & false_val) == true_val) {
         if (masked_not_t_and_f == 0 || masked_not_t_and_f == mask) {
            tmp[false_src] = brw_imm_ud(~true_val & false_val);
            lut = UTIL_LUT3(a | (~b & c));
         }
      } else if ((true_val & false_val) == false_val) {
         if (masked_t_and_not_f == 0 || masked_t_and_not_f == mask) {
            tmp[true_src] = brw_imm_ud(true_val & ~false_val);
            lut = UTIL_LUT3((b & a) | c);
         }
      }
   }

   if (tmp[true_src].file == IMM) {
      const uint32_t val = tmp[true_src].ud;

      if ((val & mask) == mask) {
         tmp[true_src] = brw_imm_ud(~val);
         lut = util_lut3_invert_source(lut, 0);
      }
   }

   if (tmp[false_src].file == IMM) {
      const uint32_t val = tmp[false_src].ud;

      if ((val & mask) == mask) {
         tmp[false_src] = brw_imm_ud(~val);
         lut = util_lut3_invert_source(lut, 2);
      }
   }

   /* When both sources are immediate, the SEL requires a worst case of one
    * MOV. Immediate sources to BFN must fit in UW. Ensure that the BFN would
    * not require more MOVs than the SEL would.
    */
   const unsigned movs_for_bfn =
      unsigned(tmp[0].file == IMM && tmp[0].ud >= 0x0000ffff) +
      unsigned(tmp[1].file == IMM && tmp[1].ud >= 0x0000ffff);

   if (movs_for_bfn == 2)
      return false;

   inst = brw_transform_inst(s, inst, BRW_OPCODE_BFN, 4);

   inst->dst = retype(inst->dst, type);

   /* In BFN, only src1 cannot be immediate. It is known that the source taken
    * from scan_inst is not immediate. Formulate BFN such that the source from
    * scan_inst is src1.
    */
   inst->src[0] = retype(tmp[true_src], type);
   inst->src[1] = retype(scan_inst->src[0], type);
   inst->src[2] = retype(tmp[false_src], type);
   inst->src[3] = brw_imm_ud(lut);

   set_predicate(BRW_PREDICATE_NONE, inst);

   assert(inst->src[1].is_grf());

   return true;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  37D             36D
 *
 * becomes
 *
 *         add(8)  g47<1>UD  -g20<8,8,1>D    36UW
 */
static bool
try_replace_with_int_add(brw_shader &s, brw_inst *inst,
                         const brw_inst *scan_inst, int false_src)
{
   if (brw_type_size_bytes(inst->src[0].type) > 4 ||
       !brw_type_is_int(inst->src[0].type) ||
       inst->saturate ||
       inst->src[0].file != IMM ||
       inst->src[1].file != IMM)
      return false;

   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   const int64_t true_val = src_as_int(inst->src[true_src]);
   const int64_t false_val = src_as_int(inst->src[false_src]);

   /* If the false value is less than the true value, +1 when the Boolean is
    * true (i.e., -1), so it must be negated.
    */
   const bool negate = false_val < true_val;

   const int64_t delta = negate ? true_val - false_val : false_val - true_val;

   if (delta != 1)
      return false;

   inst = brw_transform_inst(s, inst, BRW_OPCODE_ADD, 2);

   inst->src[0] = scan_inst->src[0];
   inst->src[0].negate = negate;

   inst->src[1] = brw_imm_ud(false_val);

   set_predicate(BRW_PREDICATE_NONE, inst);

   return true;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  37D             6D
 *
 * becomes
 *
 *         mad(8)  g47<1>UD  6UW             -g20<8,8,1>D    31UW
 */
static bool
try_replace_with_int_mad(brw_shader &s, brw_inst *inst,
                         const brw_inst *scan_inst, int false_src)
{
   /* Gfx11 has integer MAD, but it can only have a single immediate
    * source. Applying this transformation generally makes things worse.
    */
   if (s.devinfo->verx10 <= 110 ||
       brw_type_size_bytes(inst->src[0].type) > 4 ||
       !brw_type_is_int(inst->src[0].type) ||
       !inst->dst.is_grf() ||
       inst->saturate ||
       inst->src[0].file != IMM ||
       inst->src[1].file != IMM)
      return false;

   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   const int64_t true_val = src_as_int(inst->src[true_src]);
   const int64_t false_val = src_as_int(inst->src[false_src]);

   /* If the false value is less than the true value, +delta when the Boolean is
    * true (i.e., -1), so it must be negated.
    */
   const bool negate = false_val < true_val;

   const uint64_t delta = negate ? true_val - false_val : false_val - true_val;

   if (delta > 0xffff)
      return false;

   inst = brw_transform_inst(s, inst, BRW_OPCODE_MAD, 3);

   inst->src[0] = false_val < 0 ? brw_imm_d(false_val) : brw_imm_ud(false_val);

   inst->src[1] = horiz_stride(retype(scan_inst->src[0], BRW_TYPE_W), 2);
   inst->src[1].negate = negate;

   inst->src[2] = brw_imm_uw(delta);

   set_predicate(BRW_PREDICATE_NONE, inst);

   return true;
}

/*         b2f.nz  null      g20<8,8,1>D
 * (+f0.0) sel(8)  g47<1>UD  g48<8,8,1>UD    g49<8,8,1>UD
 *
 * becomes
 *
 *         bfi2(8) g47<1>UD  g20<8,8,1>UD    g48<8,8,1>UD    g49<8,8,1>UD
 *
 * No source modifiers allowed. No constant sources allowed. Must be 4-byte
 * values.
 */
static bool
try_replace_with_bfi2(brw_shader &s, brw_inst *inst,
                      const brw_inst *scan_inst, int false_src)
{
   if (brw_type_size_bytes(inst->dst.type) != 4 ||
       inst->saturate ||
       !inst->dst.is_grf() ||
       !inst->src[0].is_grf() ||
       !inst->src[1].is_grf() ||
       inst->src[0].negate || inst->src[0].abs ||
       inst->src[1].negate || inst->src[1].abs)
      return false;

   brw_reg tmp[2] = { inst->src[0], inst->src[1] };

   assert(false_src == 0 || false_src == 1);
   const int true_src = 1 - false_src;

   /* Force everything to be UD. */
   const brw_reg_type type = BRW_TYPE_UD;

   inst = brw_transform_inst(s, inst, BRW_OPCODE_BFI2, 3);

   inst->dst = retype(inst->dst, type);
   inst->src[0] = retype(scan_inst->src[0], type);
   inst->src[1] = retype(tmp[true_src], type);
   inst->src[2] = retype(tmp[false_src], type);

   set_predicate(BRW_PREDICATE_NONE, inst);

   assert(inst->src[0].is_grf() && inst->src[1].is_grf() &&
          inst->src[2].is_grf());

   return true;
}

static bool
opt_select_local(brw_shader &s, bblock_t *block)
{
   bool progress = false;

   foreach_inst_in_block_reverse(brw_inst, inst, block) {
      /* Byte values are, in general, a hassle, and bool32 values are 4
       * bytes. It is possible to support 64-bit values, but that's more work
       * for something that's not obviously advantageous.
       */
      if (inst->opcode != BRW_OPCODE_SEL ||
          inst->predicate != BRW_PREDICATE_NORMAL ||
          brw_type_size_bytes(inst->dst.type) > 4 ||
          brw_type_size_bytes(inst->dst.type) < 2)
         continue;

      const unsigned read_flags = inst->flags_read(s.devinfo);

      foreach_inst_in_block_reverse_starting_from(brw_inst, scan_inst, inst) {
         /* If scan_inst doesn't write any flags that inst reads, keep
          * searching.
          */
         unsigned written_flags = scan_inst->flags_written(s.devinfo);
         if ((written_flags & read_flags) == 0)
            continue;

         /* If scan_inst doesn't write all of the flags that inst reads, then
          * inst cannot be modified.
          */
         if ((written_flags & read_flags) != read_flags)
            break;

         if (scan_inst->opcode != SHADER_OPCODE_BOOL2FLAG ||
             scan_inst->predicate != BRW_PREDICATE_NONE)
            break;

         bool value_good = true;

         /* Check that the source of the BOOL2FLAG isn't modified bewteen that
          * instruction and the SEL that we want to modify.
          */
         foreach_inst_in_block_reverse_starting_from(brw_inst, scan_inst2, inst) {
            if (scan_inst2 == scan_inst)
               break;

            if (regions_overlap(scan_inst2->dst, scan_inst2->size_written,
                                scan_inst->src[0],
                                scan_inst->size_read(s.devinfo, 0))) {
               value_good = false;
               break;
            }
         }

         if (!value_good)
            break;

         /* A heuristic. If the conditions set by the BOOL2FLAG are also used
          * by something other than a SEL, don't modify the SEL. Doing so
          * would potentially extend the live range of the BOOL2FLAG source
          * without being able to remove the BOOL2FLAG instruction.
          */
         bool flags_used_by_non_sel = false;
         foreach_inst_in_block_starting_from(brw_inst, scan_inst2, scan_inst) {
            if (scan_inst2->opcode == BRW_OPCODE_SEL)
               continue;

            if ((scan_inst2->flags_read(s.devinfo) & written_flags) != 0) {
               flags_used_by_non_sel = true;
               break;
            }

            /* Any flags written by scan_inst2 are no longer live from
             * scan_inst.
             */
            written_flags &= ~scan_inst2->flags_written(s.devinfo);
            if (written_flags == 0)
               break;
         }

         if (flags_used_by_non_sel)
            break;

         /* Index of the SEL source that would be chosen for a False input to
          * the BOOL2FLAG instruction.
          */
         const int false_src = int(inst->predicate_inverse) ^
                               int(scan_inst->conditional_mod == BRW_CONDITIONAL_NZ);

         if (try_replace_with_and(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_or(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_int_add(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_bfn(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_integer_csel_of_bool(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_float_csel_of_bool(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_int_mad(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }

         if (try_replace_with_bfi2(s, inst, scan_inst, false_src)) {
            progress = true;
            break;
         }
      }
   }

   return progress;
}

bool
brw_opt_select(brw_shader &s)
{
   bool progress = false;

   foreach_block (block, s.cfg) {
      if (opt_select_local(s, block))
         progress = true;
   }

   if (progress)
      s.invalidate_analysis(BRW_DEPENDENCY_INSTRUCTIONS);

   return progress;
}
