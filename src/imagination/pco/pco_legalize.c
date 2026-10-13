/*
 * Copyright © 2025 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

/**
 * \file pco_legalize.c
 *
 * \brief PCO legalizing pass.
 */

#include "pco.h"
#include "pco_builder.h"
#include "pco_internal.h"
#include "util/macros.h"

#include <stdbool.h>

/**
 * \brief Insert a mov to legalize how a hardware register is referenced.
 *
 * \param[in,out] instr PCO instr.
 * \param[in,out] ref Reference to be legalized.
 * \param[in] needs_s124 Whether the mapping needs to use S{1,2,4}
 *                       rather than S{0,2,3}.
 * \return True if progress was made.
 */
static void insert_mov_ref(pco_instr **_instr, pco_ref *ref, bool needs_s124)
{
   pco_instr *instr = *_instr;
   if (instr->op == PCO_OP_MBYP && needs_s124 && !pco_ref_has_mods_set(*ref)) {
      pco_builder b =
         pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

      instr = pco_movs1(&b, instr->dest[0], instr->src[0]);

      pco_instr_delete(instr);
      *_instr = instr;

      return;
   } else if (instr->op == PCO_OP_MOVS1 && !needs_s124) {
      pco_builder b =
         pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

      instr = pco_mbyp(&b, instr->dest[0], instr->src[0]);

      pco_instr_delete(instr);
      *_instr = instr;

      return;
   }

   assert(pco_ref_is_scalar(*ref));
   pco_ref new_ref = pco_ref_new_ssa_clone(instr->parent_func, *ref);

   pco_ref_xfer_mods(&new_ref, ref, true);

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   if (needs_s124)
      pco_movs1(&b, new_ref, *ref, .exec_cnd = exec_cnd);
   else
      pco_mbyp(&b, new_ref, *ref, .exec_cnd = exec_cnd);

   *ref = new_ref;
}

/**
 * \brief Try to legalize an instruction's hardware source mappings.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool try_legalize_src_mappings(pco_instr *instr)
{
   const struct pco_op_info *info = &pco_op_info[instr->op];
   bool progress = false;
   bool needs_s124;

   /* Check dests. */
   pco_foreach_instr_dest (pdest, instr) {
      unsigned dest_index = pdest - instr->dest;
      if (!info->dest_intrn_map[dest_index])
         continue;

      enum pco_io mapped_src = PCO_IO_S0 + info->dest_intrn_map[dest_index] - 1;

      if (ref_src_map_valid(*pdest, mapped_src, &needs_s124))
         continue;

      insert_mov_ref(&instr, pdest, needs_s124);
      progress = true;
   }

   /* Check srcs. */
   pco_foreach_instr_src (psrc, instr) {
      unsigned src_index = psrc - instr->src;
      if (!info->src_intrn_map[src_index])
         continue;

      enum pco_io mapped_src = PCO_IO_S0 + info->src_intrn_map[src_index] - 1;

      if (ref_src_map_valid(*psrc, mapped_src, &needs_s124))
         continue;

      insert_mov_ref(&instr, psrc, needs_s124);
      progress = true;
   }

   return progress;
}

static inline bool xfer_op_mods(pco_instr *dest, pco_instr *src)
{
   bool all_xfered = true;

   for (enum pco_op_mod mod = PCO_OP_MOD_NONE + 1; mod < _PCO_OP_MOD_COUNT;
        ++mod) {
      bool dest_has_mod = pco_instr_has_mod(dest, mod);
      bool src_has_mod = pco_instr_has_mod(src, mod);

      if (!dest_has_mod && !src_has_mod)
         continue;

      if (dest_has_mod != src_has_mod) {
         all_xfered = false;
         continue;
      }

      pco_instr_set_mod(dest, mod, pco_instr_get_mod(src, mod));
   }

   return all_xfered;
}

/**
 * \brief Legalize fence pseudo instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_fence(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_after_instr(instr));

   if (pco_is_last_instr(instr)) {
      pco_nop(&b);
      b.cursor = pco_cursor_after_instr(instr);
   }

   pco_flush_p0(&b);
   pco_br_next(&b, .exec_cnd = PCO_EXEC_CND_E1_Z1);
   pco_br_next(&b, .exec_cnd = PCO_EXEC_CND_E1_Z0);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize fmov pseudo instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_fmov(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   /* fsat/fflr can only be represented using fadd, not mbyp. */
   bool needs_fadd = pco_instr_get_fsat(instr) || pco_ref_get_fflr(src);

   pco_instr *I;
   if (needs_fadd)
      I = pco_fadd(&b, dest, src, pco_nzero);
   else
      I = pco_mbyp(&b, dest, src);

   xfer_op_mods(I, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize imov pseudo instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_imov(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   pco_instr *I =
      pco_iadd32(&b, dest, src, pco_zero, pco_ref_null(), .s = true);

   xfer_op_mods(I, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize inot pseudo instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_inot(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   pco_instr *I =
      pco_logical(&b,
                  dest,
                  pco_ref_null(),
                  src,
                  pco_ref_null(),
                  pco_zero,
                  .logiop = PCO_LOGIOP_XNOR);

   xfer_op_mods(I, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize mov pseudo instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_mov(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   pco_instr *I;
   if (pco_ref_is_sr(src))
      I = pco_movs1(&b, dest, src);
   else
      I = pco_mbyp(&b, dest, src);

   xfer_op_mods(I, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize mov_offset pseudo-instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_mov_offset(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];
   pco_ref offset = instr->src[1];

   bool is_src = pco_instr_get_offset_sd(instr) == PCO_OFFSET_SD_SRC;
   unsigned base = pco_ref_get_reg_index(is_src ? src : dest);
   bool is_large = !(base <= ROGUE_MAX_REG_OFFSET);

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   if (!is_large) {
      pco_mbyp(&b, idx0, offset, .exec_cnd = exec_cnd);
   } else {
      pco_movi(&b, idx0, pco_ref_imm32(base), .exec_cnd = exec_cnd);
      pco_iadd32(&b, idx0, idx0, offset, pco_ref_null(), .exec_cnd = exec_cnd);

      if (is_src)
         src = pco_ref_set_reg_index(src, 0u);
      else
         dest = pco_ref_set_reg_index(dest, 0u);
   }

   if (is_src)
      src = pco_ref_hwreg_idxed(idx0, src);
   else
      dest = pco_ref_hwreg_idxed(idx0, dest);

   pco_instr *mbyp = pco_ref_is_reg(src) &&
                           pco_ref_get_reg_class(src) == PCO_REG_CLASS_SPEC
                        ? pco_movs1(&b, dest, src, .exec_cnd = exec_cnd)
                        : pco_mbyp(&b, dest, src, .exec_cnd = exec_cnd);

   xfer_op_mods(mbyp, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize dynamic index pseudo-instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_dynidx(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   bool is_src = pco_instr_get_offset_sd(instr) == PCO_OFFSET_SD_SRC;

   pco_ref dest0 = instr->dest[0];
   pco_ref dest1 = instr->dest[1];

   pco_ref src0 = instr->src[0];
   pco_ref src1 = instr->src[1];

   assert(!is_src || pco_ref_is_hwreg(src0));
   assert(pco_ref_is_null(src1) || !is_src || pco_ref_is_hwreg(src1));

   assert(is_src || pco_ref_is_hwreg(dest0));
   assert(pco_ref_is_null(dest1) || is_src || pco_ref_is_hwreg(dest1));

   assert(pco_ref_is_null(src1) == pco_ref_is_null(dest1));

   unsigned base0 = pco_ref_get_reg_index(is_src ? src0 : dest0);
   unsigned base1 = pco_ref_is_null(is_src ? src1 : dest1) ? 0u
                                          : pco_ref_get_reg_index(is_src ? src1 : dest1);

   bool dual = !pco_ref_is_null(src1);
   unsigned rpt = pco_instr_get_rpt(instr);
   assert(rpt < 2 || !dual);

   pco_ref elem = instr->src[2];
   pco_ref stride = instr->src[3];

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   if (base0 <= ROGUE_MAX_REG_OFFSET && base1 <= ROGUE_MAX_REG_OFFSET) {
      /* Trivial case. */
      pco_imul32(&b,
                 idx0,
                 elem,
                 stride,
                 pco_ref_null(),
                 .exec_cnd = pco_instr_get_exec_cnd(instr));
   } else {
      /* One or more of the regs has a large index. */
      unsigned base = dual ? MIN2(base0, base1) : base0;
      assert((!dual ||
              (MAX2(base0, base1) - MIN2(base0, base1)) <=
                 ROGUE_MAX_REG_OFFSET) &&
             "Need to use two index registers!");

      pco_movi(&b,
               idx0,
               pco_ref_imm32(base),
               .exec_cnd = pco_instr_get_exec_cnd(instr));
      pco_imadd32(&b,
                  idx0,
                  elem,
                  stride,
                  idx0,
                  pco_ref_null(),
                  .exec_cnd = pco_instr_get_exec_cnd(instr));

      if (is_src) {
         src0 = pco_ref_set_reg_index(src0, base0 - base);
         if (dual)
            src1 = pco_ref_set_reg_index(src1, base1 - base);
      } else {
         dest0 = pco_ref_set_reg_index(dest0, base0 - base);
         if (dual)
            dest1 = pco_ref_set_reg_index(dest1, base1 - base);
      }
   }

   if (is_src)
      src0 = pco_ref_hwreg_idxed(idx0, src0);
   else
      dest0 = pco_ref_hwreg_idxed(idx0, dest0);

   if (dual) {
      if (is_src)
         src1 = pco_ref_hwreg_idxed(idx0, src1);
      else
         dest1 = pco_ref_hwreg_idxed(idx0, dest1);

      pco_mbyp2(&b,
                dest0,
                dest1,
                src0,
                src1,
                .exec_cnd = pco_instr_get_exec_cnd(instr));
   } else {
      pco_mbyp(&b,
               dest0,
               src0,
               .exec_cnd = pco_instr_get_exec_cnd(instr),
               .rpt = rpt);
   }

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize sample dynamic index pseudo-instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_smp_dynidx(pco_instr *instr)
{
   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   bool wrt = instr->op == PCO_OP_SMP_WRT_DYNIDX;

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref *tex_state = &instr->src[1];
   assert(pco_ref_is_hwreg(*tex_state));
   unsigned tex_state_base = pco_ref_get_reg_index(*tex_state);
   bool tex_state_base_large = !(tex_state_base <= ROGUE_MAX_REG_OFFSET);

   pco_ref *tex_state_elem = &instr->src[6];
   pco_ref *tex_state_stride = &instr->src[7];
   assert(pco_ref_is_null(*tex_state_elem) ==
          pco_ref_is_null(*tex_state_stride));

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   if (!pco_ref_is_null(*tex_state_elem)) {
      if (!tex_state_base_large) {
         pco_imul32(&b,
                    idx0,
                    *tex_state_elem,
                    *tex_state_stride,
                    pco_ref_null(),
                    .exec_cnd = exec_cnd);
      } else {
         pco_movi(&b,
                  idx0,
                  pco_ref_imm32(tex_state_base),
                  .exec_cnd = exec_cnd);
         pco_imadd32(&b,
                     idx0,
                     *tex_state_elem,
                     *tex_state_stride,
                     idx0,
                     pco_ref_null(),
                     .exec_cnd = exec_cnd);
         *tex_state = pco_ref_set_reg_index(*tex_state, 0u);
      }

      *tex_state = pco_ref_hwreg_idxed(idx0, *tex_state);

      *tex_state_elem = pco_ref_null();
      *tex_state_stride = pco_ref_null();
   } else if (tex_state_base_large) {
      pco_movi(&b, idx0, pco_ref_imm32(tex_state_base), .exec_cnd = exec_cnd);
      *tex_state = pco_ref_set_reg_index(*tex_state, 0u);
      *tex_state = pco_ref_hwreg_idxed(idx0, *tex_state);
   }

   /**/

   pco_ref *smp_state = &instr->src[3];
   assert(pco_ref_is_hwreg(*smp_state));
   unsigned smp_state_base = pco_ref_get_reg_index(*smp_state);
   bool smp_state_base_large = !(smp_state_base <= ROGUE_MAX_REG_OFFSET);

   pco_ref *smp_state_elem = &instr->src[8];
   pco_ref *smp_state_stride = &instr->src[9];
   assert(pco_ref_is_null(*smp_state_elem) ==
          pco_ref_is_null(*smp_state_stride));

   pco_ref idx1 = pco_ref_hwreg_idx_reg(1);

   if (!pco_ref_is_null(*smp_state_elem)) {
      if (!smp_state_base_large) {
         pco_imul32(&b,
                    idx1,
                    *smp_state_elem,
                    *smp_state_stride,
                    pco_ref_null(),
                    .exec_cnd = exec_cnd);
      } else {
         pco_movi(&b,
                  idx1,
                  pco_ref_imm32(smp_state_base),
                  .exec_cnd = exec_cnd);
         pco_imadd32(&b,
                     idx1,
                     *smp_state_elem,
                     *smp_state_stride,
                     idx1,
                     pco_ref_null(),
                     .exec_cnd = exec_cnd);
         *smp_state = pco_ref_set_reg_index(*smp_state, 0u);
      }

      *smp_state = pco_ref_hwreg_idxed(idx1, *smp_state);

      *smp_state_elem = pco_ref_null();
      *smp_state_stride = pco_ref_null();
   } else if (smp_state_base_large) {
      pco_movi(&b, idx1, pco_ref_imm32(smp_state_base), .exec_cnd = exec_cnd);
      *smp_state = pco_ref_set_reg_index(*smp_state, 0u);
      *smp_state = pco_ref_hwreg_idxed(idx1, *smp_state);
   }

   pco_instr *I;
   if (wrt) {
      I = pco_smp_wrt(&b,
                      instr->src[0],
                      instr->src[1],
                      instr->src[2],
                      instr->src[3],
                      instr->src[4],
                      instr->src[5]);
   } else {
      I = pco_smp(&b,
                  instr->dest[0],
                  instr->src[0],
                  instr->src[1],
                  instr->src[2],
                  instr->src[3],
                  instr->src[4],
                  instr->src[5]);
   }

   xfer_op_mods(I, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize atomic offset pseudo-instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_atomic_offset(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref shmem_dest = instr->dest[1];

   pco_ref shmem_src = instr->src[0];
   pco_ref value = instr->src[1];
   pco_ref value_swap = instr->src[2];
   pco_ref offset = instr->src[3];

   assert(pco_refs_are_equal(shmem_dest, shmem_src));

   unsigned base = pco_ref_get_reg_index(shmem_src);
   bool is_large = !(base <= ROGUE_MAX_REG_OFFSET);

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   if (!is_large) {
      pco_mbyp(&b, idx0, offset, .exec_cnd = exec_cnd);
   } else {
      pco_movi(&b, idx0, pco_ref_imm32(base), .exec_cnd = exec_cnd);
      pco_iadd32(&b, idx0, idx0, offset, pco_ref_null(), .exec_cnd = exec_cnd);

      shmem_src = pco_ref_set_reg_index(shmem_src, 0u);
      shmem_dest = pco_ref_set_reg_index(shmem_dest, 0u);
   }

   shmem_dest = pco_ref_hwreg_idxed(idx0, shmem_dest);
   shmem_src = pco_ref_hwreg_idxed(idx0, shmem_src);

   pco_instr *repl;
   enum pco_atom_op atom_op = pco_instr_get_atom_op(instr);
   switch (atom_op) {
   case PCO_ATOM_OP_ADD:
      assert(pco_ref_is_null(value_swap));
      repl = pco_iadd32_atomic(&b,
                               dest,
                               shmem_dest,
                               shmem_src,
                               value,
                               pco_ref_null(),
                               .s = true);
      break;

   case PCO_ATOM_OP_XCHG:
      assert(pco_ref_is_null(value_swap));
      repl = pco_xchg_atomic(&b, dest, shmem_dest, shmem_src, value);
      break;

   case PCO_ATOM_OP_CMPXCHG:
      assert(!pco_ref_is_null(value_swap));
      repl = pco_cmpxchg_atomic(&b,
                                dest,
                                shmem_dest,
                                shmem_src,
                                value,
                                value_swap,
                                .tst_type_main = PCO_TST_TYPE_MAIN_U32);
      break;

   case PCO_ATOM_OP_UMIN:
      assert(pco_ref_is_null(value_swap));
      repl = pco_min_atomic(&b,
                            dest,
                            shmem_dest,
                            shmem_src,
                            value,
                            .tst_type_main = PCO_TST_TYPE_MAIN_U32);
      break;

   case PCO_ATOM_OP_IMIN:
      assert(pco_ref_is_null(value_swap));
      repl = pco_min_atomic(&b,
                            dest,
                            shmem_dest,
                            shmem_src,
                            value,
                            .tst_type_main = PCO_TST_TYPE_MAIN_S32);
      break;

   case PCO_ATOM_OP_UMAX:
      assert(pco_ref_is_null(value_swap));
      repl = pco_max_atomic(&b,
                            dest,
                            shmem_dest,
                            shmem_src,
                            value,
                            .tst_type_main = PCO_TST_TYPE_MAIN_U32);
      break;

   case PCO_ATOM_OP_IMAX:
      assert(pco_ref_is_null(value_swap));
      repl = pco_max_atomic(&b,
                            dest,
                            shmem_dest,
                            shmem_src,
                            value,
                            .tst_type_main = PCO_TST_TYPE_MAIN_S32);
      break;

   case PCO_ATOM_OP_AND:
      assert(pco_ref_is_null(value_swap));
      repl = pco_logical_atomic(&b,
                                dest,
                                shmem_dest,
                                shmem_src,
                                value,
                                .logiop = PCO_LOGIOP_AND);
      break;

   case PCO_ATOM_OP_OR:
      assert(pco_ref_is_null(value_swap));
      repl = pco_logical_atomic(&b,
                                dest,
                                shmem_dest,
                                shmem_src,
                                value,
                                .logiop = PCO_LOGIOP_OR);
      break;

   case PCO_ATOM_OP_XOR:
      assert(pco_ref_is_null(value_swap));
      repl = pco_logical_atomic(&b,
                                dest,
                                shmem_dest,
                                shmem_src,
                                value,
                                .logiop = PCO_LOGIOP_XOR);
      break;

   default:
      UNREACHABLE("");
   }

   xfer_op_mods(repl, instr);

   pco_instr_delete(instr);

   return true;
}

/**
 * \brief Legalize flush DMA pseudo-instruction.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_flush_dma(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref addr = instr->src[0];

   unsigned chans = pco_ref_get_chans(dest);
   assert(chans == 1);

   pco_ld(&b, dest, pco_ref_drc(PCO_DRC_0), pco_ref_imm8(chans), addr);
   pco_wdf(&b, pco_ref_drc(PCO_DRC_0));

   pco_instr_delete(instr);
   return true;
}

/**
 * \brief Legalize comp pseudo-instructions left after RA.
 *
 * \param[in,out] instr PCO instr.
 * \return True if progress was made.
 */
static bool legalize_comp(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   unsigned chan = pco_ref_get_imm(instr->src[1]);
   assert(chan < pco_ref_get_chans(src));

   /* Select the component/channel. */
   src = pco_ref_chans(src, 1u);
   src = pco_ref_offset(src, chan);

   pco_mbyp(&b, dest, src);

   pco_instr_delete(instr);
   return true;
}

static bool legalize_ld_regbl_dyndest(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);

   pco_ref dest_base = instr->dest[0];
   pco_ref offset = instr->src[0];
   pco_ref drc = instr->src[1];
   pco_ref burst_len = instr->src[2];
   pco_ref addr = instr->src[3];
   enum pco_mcu_cache_mode_ld mcu_cache_mode_ld = pco_instr_get_mcu_cache_mode_ld(instr);

   unsigned base = pco_ref_get_reg_index(dest_base);
   bool is_large = !(base <= ROGUE_MAX_REG_OFFSET);

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   /* TODO NEXT: commonise all this large reg handling... */
   if (!is_large) {
      pco_mbyp(&b, idx0, offset, .exec_cnd = exec_cnd);
   } else {
      pco_movi(&b, idx0, pco_ref_imm32(base), .exec_cnd = exec_cnd);
      pco_iadd32(&b, idx0, idx0, offset, pco_ref_null(), .exec_cnd = exec_cnd);

      dest_base = pco_ref_set_reg_index(dest_base, 0u);
   }

   pco_ref dest = pco_ref_hwreg_idxed(idx0, dest_base);

   pco_ld_regbl(&b,
                dest,
                drc,
                burst_len,
                addr,
                .mcu_cache_mode_ld = mcu_cache_mode_ld,
                .exec_cnd = exec_cnd);

   pco_instr_delete(instr);
   return true;
}

static bool legalize_st32_cs_regbl_dynsrc(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);

   pco_ref src_base = instr->src[0];
   pco_ref offset = instr->src[1];
   pco_ref drc = instr->src[2];
   pco_ref burst_len = instr->src[3];
   pco_ref addr = instr->src[4];
   bool idf = pco_instr_get_idf(instr);
   enum pco_mcu_cache_mode_st mcu_cache_mode_st = pco_instr_get_mcu_cache_mode_st(instr);

   unsigned base = pco_ref_get_reg_index(src_base);
   bool is_large = !(base <= ROGUE_MAX_REG_OFFSET);

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   /* TODO NEXT: commonise all this large reg handling... */
   /* TODO NEXT: probably need to add this to the list of ops to skip large reg
    * handling to!
    */
   if (!is_large) {
      pco_mbyp(&b, idx0, offset, .exec_cnd = exec_cnd);
   } else {
      pco_movi(&b, idx0, pco_ref_imm32(base), .exec_cnd = exec_cnd);
      pco_iadd32(&b, idx0, idx0, offset, pco_ref_null(), .exec_cnd = exec_cnd);

      src_base = pco_ref_set_reg_index(src_base, 0u);
   }

   pco_ref src = pco_ref_hwreg_idxed(idx0, src_base);

   pco_st32_cs_regbl(&b,
                     src,
                     drc,
                     burst_len,
                     addr,
                     .idf = idf,
                     .mcu_cache_mode_st = mcu_cache_mode_st);

   pco_instr_delete(instr);
   return true;
}

static bool legalize_alphatst_onezero(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   ASSERTED enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   assert(exec_cnd == PCO_EXEC_CND_E1_ZX);

   pco_ref drc = instr->src[0];
   pco_ref data = instr->src[1];
   pco_ref comparator = instr->src[2];
   pco_ref compare_op = instr->src[3];

   pco_ref dest = instr->dest[0];

   pco_alphatst(&b,
                pco_ref_pred(PCO_PRED_P0),
                drc,
                data,
                comparator,
                compare_op);

   pco_psel(&b, dest, pco_ref_pred(PCO_PRED_P0), pco_fone, pco_zero);

   pco_instr_delete(instr);
   return true;
}

static bool legalize_isp_fb(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   ASSERTED enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   assert(exec_cnd == PCO_EXEC_CND_E1_ZX);

   bool olchk = pco_instr_get_olchk(instr);

   pco_ref drc = instr->src[0];
   pco_ref discard_src = instr->src[1];
   pco_ref depth_src = instr->src[2];

   bool does_discard = !pco_ref_is_null(discard_src);
   bool does_depthf = !pco_ref_is_null(depth_src);

   if (does_discard) {
      pco_tstz(&b,
               pco_ref_null(),
               pco_ref_pred(PCO_PRED_P0),
               discard_src,
               .tst_type_main = PCO_TST_TYPE_MAIN_U32);
   }

   pco_instr *repl;
   if (does_depthf) {
      repl = pco_depthf(&b, drc, depth_src, .olchk = olchk);
   } else {
      repl = pco_alphaf(&b,
                        pco_ref_null(),
                        drc,
                        pco_zero,
                        pco_zero,
                        pco_7, /* COMPARE_FUNC_ALWAYS */
                        .olchk = olchk);
   }

   if (does_discard)
      pco_instr_set_exec_cnd(repl, PCO_EXEC_CND_E1_Z1);

   pco_instr_delete(instr);
   return true;
}

static bool legalize_fred(pco_instr *instr)
{
   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   assert(pco_instr_get_exec_cnd(instr) == PCO_EXEC_CND_E1_ZX);

   enum pco_fred_type fred_type = pco_instr_get_fred_type(instr);

   pco_ref temp = instr->dest[0];
   pco_ref fred_result = instr->dest[1];
   pco_ref src = instr->src[0];

   for (unsigned r = 0; r < pco_rred_rounds; ++r) {
      const bool not_first = r > 0;
      const bool not_last = r < (pco_rred_rounds - 1);

      pco_ref pwen = not_last ? pco_ref_pred(PCO_PRED_P0) : pco_ref_null();
      enum pco_exec_cnd exec_cnd =
         not_first ? PCO_EXEC_CND_E1_Z1 : PCO_EXEC_CND_E1_ZX;
      pco_ref temp_src_a = not_first ? temp : pco_ref_null();
      pco_ref temp_dest_b = not_last ? temp : pco_ref_null();

      pco_fred_a(&b,
                 temp,
                 src,
                 temp_src_a,
                 pco_ref_imm8(r),
                 .fred_type = fred_type,
                 .exec_cnd = exec_cnd);

      pco_fred_b(&b,
                 fred_result,
                 temp_dest_b,
                 pwen,
                 src,
                 temp,
                 pco_ref_imm8(r),
                 .fred_type = fred_type,
                 .exec_cnd = exec_cnd);
   }

   pco_instr_delete(instr);
   return true;
}

static bool try_legalize_pseudo_post_ra(pco_instr *instr)
{
   const struct pco_op_info *info = &pco_op_info[instr->op];
   if (info->type != PCO_OP_TYPE_PSEUDO)
      return false;

   switch (instr->op) {
   case PCO_OP_FMOV:
      return legalize_fmov(instr);

   case PCO_OP_IMOV:
      return legalize_imov(instr);

   case PCO_OP_INOT:
      return legalize_inot(instr);

   case PCO_OP_MOV:
      return legalize_mov(instr);

   case PCO_OP_MOV_OFFSET:
      return legalize_mov_offset(instr);

   case PCO_OP_DYNIDX:
      return legalize_dynidx(instr);

   case PCO_OP_SMP_DYNIDX:
   case PCO_OP_SMP_WRT_DYNIDX:
      return legalize_smp_dynidx(instr);

   case PCO_OP_OP_ATOMIC_OFFSET:
      return legalize_atomic_offset(instr);

   case PCO_OP_FLUSH_DMA:
      return legalize_flush_dma(instr);

   case PCO_OP_COMP:
      return legalize_comp(instr);

   case PCO_OP_LD_REGBL_DYNDEST:
      return legalize_ld_regbl_dyndest(instr);

   case PCO_OP_ST32_CS_REGBL_DYNSRC:
      return legalize_st32_cs_regbl_dynsrc(instr);

   case PCO_OP_ALPHATST_ONEZERO:
      return legalize_alphatst_onezero(instr);

   case PCO_OP_ISP_FB:
      return legalize_isp_fb(instr);

   /* No use for this, just discard. */
   case PCO_OP_NOCLOBBER:
      pco_instr_delete(instr);
      return true;

   case PCO_OP_FRED:
      return legalize_fred(instr);

   default:
      break;
   }

   return false;
}

static bool legalize_vote(pco_instr *instr)
{
   ASSERTED enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   assert(exec_cnd == PCO_EXEC_CND_E1_ZX);

   enum pco_vote_op vote_op = pco_instr_get_vote_op(instr);
   bool is_all = vote_op == PCO_VOTE_OP_ALL;

   pco_ref dest = instr->dest[0];
   pco_ref value = instr->src[0];

   pco_func *func = instr->parent_func;
   pco_ref result = pco_ref_new_vreg(func);

   pco_builder b =
      pco_builder_create(func, pco_cursor_after_instr(instr));

   /* result = false */
   pco_mbyp(&b, result, pco_false);

   /* p0 = !value */
   pco_tstz(&b,
            pco_ref_null(),
            pco_ref_pred(PCO_PRED_P0),
            value,
            .tst_type_main = PCO_TST_TYPE_MAIN_U32);

   pco_ref emc = pco_emc_ref(func, &b);

   /* Mask instance if (all ? value : !value) */
   pco_cndst(&b,
             pco_ref_pred(PCO_PRED_PE),
             emc,
             emc,
             pco_ref_imm8(1),
             .exec_cnd = PCO_EXEC_CND_EX_ZX,
             .cnd = is_all ? PCO_CND_P0_TRUE : PCO_CND_P0_FALSE);

   /* all: if no instances are running, i.e. value is true for all of them
    * any: if at least one instance is running, i.e. value is true for at least
    *      one of them
    *
    * If the condition is true, skip to result = true instruction.
    */
   pco_br_skip_next(&b, .branch_cnd = is_all ? PCO_BRANCH_CND_ALLINST : PCO_BRANCH_CND_ANYINST);

   /* Skip the result = true instruction (if the above branch isn't taken). */
   pco_br_skip_next(&b);

   /* result = true
    * Execute even if the instance is masked out (for the all case).
    * This will only not execute if the instruction is skipped by a branch.
    */
   pco_mbyp(&b, result, pco_true, .exec_cnd = PCO_EXEC_CND_EX_ZX);

   /* Restore emc. */
   pco_cndend(&b,
              pco_ref_pred(PCO_PRED_PE),
              emc,
              emc,
              pco_ref_imm8(1),
              .exec_cnd = PCO_EXEC_CND_EX_ZX);

   /* Copy the result to the destination. */
   /* TODO: just replace it in its users instead. */
   pco_mbyp(&b, dest, result);

   pco_instr_delete(instr);

   return true;
}

static bool legalize_trig(pco_instr *instr)
{
   pco_func *func = instr->parent_func;
   pco_builder b =
      pco_builder_create(func, pco_cursor_after_instr(instr));

   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);
   assert(exec_cnd == PCO_EXEC_CND_E1_ZX);

   enum pco_fred_type fred_type =
      instr->op == PCO_OP_FSIN ? PCO_FRED_TYPE_SIN : PCO_FRED_TYPE_COS;

   pco_ref dest = instr->dest[0];
   pco_ref src = instr->src[0];

   pco_ref fred_result = pco_ref_new_ssa32(func);
   pco_ref temp = pco_ref_new_ssa32(func);

   pco_fred(&b,
            temp,
            fred_result,
            src,
            .fred_type = fred_type,
            .exec_cnd = exec_cnd);

   /* Ensure src, temp don't get clobbered by fred_result in regalloc. */
   pco_noclobber(&b, src, .exec_cnd = exec_cnd);
   pco_noclobber(&b, temp, .exec_cnd = exec_cnd);

   pco_ref trig_dest = pco_ref_new_ssa32(func);

   pco_fsinc(&b,
             trig_dest,
             pco_ref_pred(PCO_PRED_P0),
             fred_result,
             .exec_cnd = exec_cnd);

   pco_psel_trig(&b,
                 dest,
                 pco_ref_pred(PCO_PRED_P0),
                 trig_dest,
                 fred_result,
                 .exec_cnd = exec_cnd);

   pco_instr_delete(instr);
   return true;
}

static bool try_legalize_pseudo_pre_ra(pco_instr *instr)
{
   const struct pco_op_info *info = &pco_op_info[instr->op];
   if (info->type != PCO_OP_TYPE_PSEUDO)
      return false;

   switch (instr->op) {
   case PCO_OP_VOTE:
      return legalize_vote(instr);

   case PCO_OP_FSIN:
   case PCO_OP_FCOS:
      /* TODO: Rogue-only.*/
      return legalize_trig(instr);

   default:
      break;
   }

   return false;
}

static bool try_legalize_large_hwreg_offsets(pco_instr *instr)
{
   switch (instr->op) {
   /* Skip, will be handled. */
   case PCO_OP_DYNIDX:
   case PCO_OP_SMP_DYNIDX:
   case PCO_OP_SMP_WRT_DYNIDX:
   case PCO_OP_MOV_OFFSET:
   case PCO_OP_OP_ATOMIC_OFFSET:
      return false;

   default:
      break;
   }

   unsigned large_hwreg_count = 0;
   pco_ref *large_hwregs[_PCO_OP_MAX_SRCS + _PCO_OP_MAX_DESTS] = { 0 };

   enum pco_reg_class hwreg_class = ~0;
   unsigned min_large_offset = ~0;
   ASSERTED unsigned max_large_offset = 0;

   /* Check dests. */
   pco_foreach_instr_dest_hwreg (pdest, instr) {
      if (pco_ref_get_reg_index(*pdest) <= ROGUE_MAX_REG_OFFSET)
         continue;

      large_hwregs[large_hwreg_count++] = pdest;
      assert(hwreg_class == ~0 || hwreg_class == pco_ref_get_reg_class(*pdest));
      hwreg_class = pco_ref_get_reg_class(*pdest);

      min_large_offset = MIN2(min_large_offset, pco_ref_get_reg_index(*pdest));
      max_large_offset = MAX2(max_large_offset, pco_ref_get_reg_index(*pdest));
   }

   /* Check srcs. */
   pco_foreach_instr_src_hwreg (psrc, instr) {
      if (pco_ref_get_reg_index(*psrc) <= ROGUE_MAX_REG_OFFSET)
         continue;

      large_hwregs[large_hwreg_count++] = psrc;
      assert(hwreg_class == ~0 || hwreg_class == pco_ref_get_reg_class(*psrc));
      hwreg_class = pco_ref_get_reg_class(*psrc);

      min_large_offset = MIN2(min_large_offset, pco_ref_get_reg_index(*psrc));
      max_large_offset = MAX2(max_large_offset, pco_ref_get_reg_index(*psrc));
   }

   if (!large_hwreg_count)
      return false;

   /* We'd need more than one indexed register to support this. */
   assert((max_large_offset - min_large_offset) <= ROGUE_MAX_REG_OFFSET);

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   pco_ref idx0 = pco_ref_hwreg_idx_reg(0);

   pco_ref imm = pco_ref_imm32(min_large_offset);
   pco_movi(&b, idx0, imm, .exec_cnd = pco_instr_get_exec_cnd(instr));

   /* Remap the offset for each large hwreg and replace it with the indexed
    * register.
    */
   for (unsigned u = 0; u < large_hwreg_count; ++u) {
      *large_hwregs[u] = pco_ref_offset(*large_hwregs[u], -min_large_offset);
      *large_hwregs[u] = pco_ref_hwreg_idxed(idx0, *large_hwregs[u]);
   }

   return true;
}

/**
 * \brief Check whether a DITR/DITRP instruction requires a pre-fence.
 *
 * Reverse-iterates from the DITR/DITRP back to the previous fence pseudo-op
 * (or the start of the function) and returns true if any instruction in that
 * range uses a register that is also used by the DITR/DITRP destination.
 *
 * \param[in] instr DITR or DITRP PCO instr.
 * \return True if a pre-fence must be inserted before the DITR/DITRP.
 */
static bool ditr_needs_pre_fence(pco_instr *instr)
{
   pco_ref ditr_dest = instr->dest[0];

   pco_foreach_instr_in_func_from_rev (prev, instr) {
      if (prev->op == PCO_OP_FENCE)
         break;

      pco_foreach_instr_dest (pprev_dest, prev) {
         if (pco_ref_is_reg(*pprev_dest))
            if (pco_refs_are_overlapping_regs(*pprev_dest, ditr_dest))
               return true;
      }

      pco_foreach_instr_src (pprev_src, prev) {
         if (pco_ref_is_reg(*pprev_src))
            if (pco_refs_are_overlapping_regs(*pprev_src, ditr_dest))
               return true;
      }
   }

   return false;
}

/**
 * \brief Insert pseudo fences around DITR and DITRP instructions.
 *
 * The pre-fence is only inserted when necessary and
 * ensures no registers are shared with the DITR/DITRP destination.
 * A post-fence is always inserted.
 *
 * \param[in,out] instr PCO instr.
 * \param[in,out] fences u_dynarray of fences
 * \return True if progress was made.
 */
static bool try_legalize_ditr_fence(pco_instr *instr, struct util_dynarray *fences)
{
   switch (instr->op) {
   case PCO_OP_DITR:
   case PCO_OP_DITRP:
   case PCO_OP_DITRP_WRITE:
   case PCO_OP_DITRP_READ:
      break;

   default:
      return false;
   }

   if (pco_instr_get_fenced(instr))
      return false;

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_after_instr(instr));

   /* Always insert a post-fence to enforce WDF ordering. */
   pco_instr *fence = pco_fence(&b);
   util_dynarray_append(fences, fence);

   if (ditr_needs_pre_fence(instr)) {
      b.cursor = pco_cursor_before_instr(instr);
      fence = pco_fence(&b);
      util_dynarray_append(fences, fence);
   }

   pco_instr_set_fenced(instr, true);

   return true;
}

/**
 * \brief Insert fences before mutex release ops if required.
 *
 * \param[in,out] instr PCO instr.
 * \param[in,out] fences u_dynarray of fences
 * \return True if progress was made.
 */
static bool try_legalize_mutex_fence(pco_instr *instr, struct util_dynarray *fences)
{
   if (instr->op != PCO_OP_MUTEX)
      return false;

   /* Only on release ops. */
   enum pco_mutex_op mutex_op = pco_instr_get_mutex_op(instr);
   switch (mutex_op) {
   case PCO_MUTEX_OP_RELEASE:
   case PCO_MUTEX_OP_RELEASE_SLEEP:
   case PCO_MUTEX_OP_RELEASE_WAKEUP:
      break;

   case PCO_MUTEX_OP_LOCK:
      return false;

   default:
      UNREACHABLE("Invalid mutex op.");
   }

   if (pco_instr_get_fenced(instr))
      return false;

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   /* TODO: only insert if local memory ops were performed?
    *
    * Fine for the time being since the cost of a fence is negligible compared
    * to the runtime cost of a mutex op and the compile-time cost of iterating
    * backwards to find local memory ops.
    */
   pco_instr *fence = pco_fence(&b);
   util_dynarray_append(fences, fence);

   pco_instr_set_fenced(instr, true);

   return true;
}

/**
 * \brief Legalizes instructions where additional restrictions apply.
 * This should be run after register allocation.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_pre_ra_legalize(pco_shader *shader)
{
   bool progress = false;

   assert(!shader->is_grouped);
   assert(!shader->is_legalized);

   pco_foreach_func_in_shader (func, shader) {
      pco_block *block = pco_func_first_block(func);
      pco_instr *prev_instr = NULL;
      pco_instr *instr = pco_first_instr(block);

      while (instr) {
         bool local_progress;
         local_progress = try_legalize_pseudo_pre_ra(instr);
         if (local_progress)
            goto legalize_new_instrs;

         local_progress = try_legalize_src_mappings(instr);
         if (local_progress)
            goto legalize_new_instrs;

         prev_instr = instr;
         instr = pco_next_instr(instr);
         continue;

legalize_new_instrs:
         progress = true;
         instr = prev_instr ? pco_next_instr(prev_instr) :
                              pco_first_instr(block);
      }
   }

   return progress;
}

static bool try_legalize_olchk(pco_instr *instr)
{
   switch (instr->op) {
   case PCO_OP_ST32_TILED:
   case PCO_OP_ALPHAF:
   case PCO_OP_DEPTHF:
      pco_instr_set_olchk(instr, true);
      return true;

   default:
      break;
   }

   /* Instrs usually have less dests than srcs, so go through them first. */
   pco_foreach_instr_dest (pdest, instr) {
      if (!pco_ref_is_pixout(*pdest))
         continue;

      pco_instr_set_olchk(instr, true);
      return true;
   }

   pco_foreach_instr_src (psrc, instr) {
      if (!pco_ref_is_pixout(*psrc) && !pco_ref_is_tiled_ld_st_comp(*psrc))
         continue;

      pco_instr_set_olchk(instr, true);
      return true;
   }

   return false;
}

/**
 * \brief Post-RA legalization pass.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_post_ra_legalize(pco_shader *shader)
{
   bool should_legalize_olchk = shader->stage == MESA_SHADER_FRAGMENT &&
                                !shader->data.fs.uses.olchk_skip;
   bool progress = false;

   /* Fences to lower. */
   struct util_dynarray fences = UTIL_DYNARRAY_INIT;

   pco_foreach_func_in_shader (func, shader) {
      pco_block *block = pco_func_first_block(func);
      pco_instr *prev_instr = NULL;
      pco_instr *instr = pco_first_instr(block);

      while (instr) {
         bool local_progress;

         local_progress = try_legalize_pseudo_post_ra(instr);
         if (local_progress)
            goto legalize_new_instrs;

         local_progress = try_legalize_large_hwreg_offsets(instr);
         if (local_progress)
            goto legalize_new_instrs;

         local_progress = try_legalize_mutex_fence(instr, &fences);
         if (local_progress)
            goto legalize_new_instrs;

         local_progress = try_legalize_ditr_fence(instr, &fences);
         if (local_progress)
            goto legalize_new_instrs;

         if (should_legalize_olchk)
            progress |= try_legalize_olchk(instr);

         prev_instr = instr;
         instr = pco_next_instr(instr);
         continue;

legalize_new_instrs:
         progress = true;
         instr = prev_instr ? pco_next_instr(prev_instr) :
                              pco_first_instr(block);
      }
   }

   /* Go back and legalize all of the pseudo-fence instructions. */
   util_dynarray_foreach (&fences, pco_instr *, _instr) {
      pco_instr *instr = *_instr;
      legalize_fence(instr);
   }
   util_dynarray_fini(&fences);

   shader->is_legalized = true;
   return progress;
}
