/*
 * Copyright © 2024 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

/**
 * \file pco_opt.c
 *
 * \brief PCO optimization passes.
 */

#define XXH_INLINE_ALL
#include "pco.h"
#include "pco_builder.h"
#include "util/bitscan.h"
#include "util/bitset.h"
#include "util/macros.h"
#include "util/ralloc.h"
#include "util/set.h"
#include "util/u_dynarray.h"
#include "util/xxhash.h"

#include <assert.h>
#include <stdbool.h>

static inline bool pco_instr_is_fsat(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   return instr->op == PCO_OP_FMOV &&
          !pco_ref_has_mods_set(src0) &&
          pco_instr_get_fsat(instr);
}

static inline bool pco_instr_is_fneg(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   pco_ref fneg_src0 = pco_ref_fneg(pco_ref_reset_mods(src0));

   return instr->op == PCO_OP_FMOV &&
          !pco_instr_get_fsat(instr) &&
          pco_ref_mods_are_equal(src0, fneg_src0);
}

static inline bool pco_instr_is_fabs(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   pco_ref fabs_src0 = pco_ref_fabs(pco_ref_reset_mods(src0));

   return instr->op == PCO_OP_FMOV &&
          !pco_instr_get_fsat(instr) &&
          pco_ref_mods_are_equal(src0, fabs_src0);
}

static inline bool pco_instr_is_fflr(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   pco_ref fflr_src0 = pco_ref_fflr(pco_ref_reset_mods(src0));

   return instr->op == PCO_OP_FMOV &&
          !pco_instr_get_fsat(instr) &&
          pco_ref_mods_are_equal(src0, fflr_src0);
}

static inline bool pco_instr_is_ineg(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   pco_ref ineg_src0 = pco_ref_ineg(pco_ref_reset_mods(src0));

   return instr->op == PCO_OP_IMOV &&
          pco_ref_mods_are_equal(src0, ineg_src0);
}

static inline bool pco_instr_is_iabs(const pco_instr *instr)
{
   pco_ref src0 = instr->src[0];
   pco_ref iabs_src0 = pco_ref_iabs(pco_ref_reset_mods(src0));

   return instr->op == PCO_OP_IMOV &&
          pco_ref_mods_are_equal(src0, iabs_src0);
}

static inline void pco_use_mark(pco_instr **uses, BITSET_WORD *multi_uses, pco_ref *psrc, pco_instr *instr)
{
   assert(pco_ref_is_ssa(*psrc));

   unsigned val = psrc->val;
   pco_instr **use = &uses[val];

   /* Already used multiple times, nothing else to do. */
   if (BITSET_TEST(multi_uses, val)) {
      assert(!*use);
      return;
   }

   if (!*use) {
      *use = instr;
   } else {
      /* This would be the second use; clear and mark as multi-use. */
      *use = NULL;
      BITSET_SET(multi_uses, val);
   }
}

/**
 * \brief Transfers any op mods that have been set.
 *
 * \param[in] to Instruction receiving the op mods.
 * \param[in] from Instruction providing the op mods.
 */
static inline void xfer_set_op_mods(pco_instr *to, const pco_instr *from)
{
   const struct pco_op_info *info = &pco_op_info[from->op];

   /* Transfer set op mods. */
   u_foreach_bit64 (mod, info->mods) {
      if (pco_instr_has_mod(from, mod) && pco_instr_mod_is_set(from, mod)) {
         assert(pco_instr_has_mod(to, mod));
         pco_instr_set_mod(to, mod, pco_instr_get_mod(from, mod));
      }
   }
}

static bool try_back_prop_fsat(pco_instr *use, pco_instr *instr)
{
   if (!pco_instr_is_fsat(use) || !pco_instr_has_fsat(instr))
      return false;

   /* Just unconditionally set the sat op to true, since pco_instr_is_fsat
    * filters out the other ref mods, and fsat ops can be repeatedly applied.
    */
   pco_instr_set_fsat(instr, true);
   instr->dest[0] = use->dest[0];

   return true;
}

static bool try_back_prop_inot(pco_instr *use, pco_instr *instr)
{
   if (use->op != PCO_OP_INOT)
      return false;

   switch (instr->op) {
   case PCO_OP_INOT: {
      pco_builder b =
         pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

      pco_instr *mov = pco_mov(&b, instr->dest[0], instr->src[0]);
      xfer_set_op_mods(mov, instr);

      pco_instr_delete(instr);
      instr = mov;
      break;
   }

   case PCO_OP_LOGICAL: {
      enum pco_logiop logiop = pco_instr_get_logiop(instr);

      switch (logiop) {
      case PCO_LOGIOP_OR:
         logiop = PCO_LOGIOP_NOR;
         break;

      case PCO_LOGIOP_AND:
         logiop = PCO_LOGIOP_NAND;
         break;

      case PCO_LOGIOP_XOR:
         logiop = PCO_LOGIOP_XNOR;
         break;

      case PCO_LOGIOP_NOR:
         logiop = PCO_LOGIOP_OR;
         break;

      case PCO_LOGIOP_NAND:
         logiop = PCO_LOGIOP_AND;
         break;

      case PCO_LOGIOP_XNOR:
         logiop = PCO_LOGIOP_XOR;
         break;

      default:
         UNREACHABLE("Invalid logiop.");
      }

      pco_instr_set_logiop(instr, logiop);
      break;
   }

   default:
      return false;
   }

   instr->dest[0] = use->dest[0];

   return true;
}

/**
 * \brief Instruction back-propagation pass.
 *
 * Where possible, we try and propagate back any actual or effective destination
 * modifiers.
 *
 * \param[in,out] shader PCO shader.
 * \return True if any back-propagations were performed.
 */
bool pco_opt_back_prop(pco_shader *shader)
{
   bool progress = false;
   pco_instr **uses;
   BITSET_WORD *multi_uses;

   pco_foreach_func_in_shader_rev (func, shader) {
      uses = rzalloc_array_size(NULL, sizeof(*uses), func->next_ssa);
      multi_uses = BITSET_RZALLOC(NULL, func->next_ssa);

      /* Mark any SSA sources used in if conditions as multi-use, since they're
       * not going to be able to be back-propagated.
       */
      pco_foreach_ssa_if_in_func_rev (pif, func) {
         BITSET_SET(multi_uses, pif->cond.val);
      }

      pco_foreach_instr_in_func_safe_rev (instr, func) {
         pco_foreach_instr_src_ssa (psrc, instr) {
            pco_use_mark(uses, multi_uses, psrc, instr);
         }

         pco_ref *pdest_to = &instr->dest[0];
         if (instr->num_dests != 1 || !pco_ref_is_ssa(*pdest_to))
            continue;

         unsigned val = pdest_to->val;
         pco_instr **use = &uses[val];
         if (!*use)
            continue;

         /* fsat can be back-propagated if the instruction has the modifier. */
         if (try_back_prop_fsat(*use, instr))
            ;
         /* inot can be back-propagated to logical ops or other inots. */
         else if (try_back_prop_inot(*use, instr))
            ;
         else
            continue;

         /* Delete the instruction and clear the use if progress was made. */
         pco_instr_delete(*use);
         *use = NULL;
         progress = true;
      }

      ralloc_free(multi_uses);
      ralloc_free(uses);
   }

   return progress;
}

static inline bool pco_instr_is_mov(const pco_instr *instr)
{
   /* Plain mov. */
   if (instr->op == PCO_OP_MOV)
      return true;

   /* Float mov, but with no src/op mods set. */
   if (instr->op == PCO_OP_FMOV)
      return !pco_ref_has_mods_set(instr->src[0]) && !pco_instr_get_fsat(instr);

   /* Int mov, but with no src mods set. */
   if (instr->op == PCO_OP_IMOV)
      return !pco_ref_has_mods_set(instr->src[0]);

   return false;
}

static inline bool try_fwd_prop_mov(pco_instr *parent_instr, pco_ref *psrc)
{
   if (!pco_instr_is_mov(parent_instr))
      return false;

   pco_ref src = parent_instr->src[0];
   *psrc = pco_ref_copy_mods(src, *psrc);

   return true;
}

static inline bool pco_instr_is_commutative(const pco_instr *instr)
{
   switch (instr->op) {
   case PCO_OP_FADD:
   case PCO_OP_FMUL:
   case PCO_OP_FMAD:
   case PCO_OP_IMADD32:
   case PCO_OP_IADD32:
   case PCO_OP_IMUL32:
   case PCO_OP_MIN:
   case PCO_OP_MAX:
      return true;

   case PCO_OP_SCMP:
   case PCO_OP_BCMP: {
      enum pco_tst_op_main tst_op_main = pco_instr_get_tst_op_main(instr);
      return tst_op_main != PCO_TST_OP_MAIN_ZERO &&
             tst_op_main != PCO_TST_OP_MAIN_GZERO &&
             tst_op_main != PCO_TST_OP_MAIN_GEZERO;
   }

   default:
      break;
   }

   return false;
}

static inline uint64_t pco_ref_mods_to_bitset(pco_ref ref)
{
   uint64_t bitset = 0;

   if (pco_ref_get_foneminus(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_FONEMINUS);

   if (pco_ref_get_fclamp(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_FCLAMP);

   if (pco_ref_get_fabs(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_FABS);

   if (pco_ref_get_fneg(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_FNEG);

   if (pco_ref_get_fflr(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_FFLR);

   if (pco_ref_get_iabs(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_IABS);

   if (pco_ref_get_ineg(ref))
      bitset |= BITFIELD64_BIT(PCO_REF_MOD_INEG);

   return bitset;
}

static inline bool pco_instr_can_commute_src(const pco_instr *instr, unsigned src_index)
{
   /* Only first two sources are commutative. */
   if (src_index != 0 && src_index != 1)
      return false;

   if (!pco_instr_is_commutative(instr))
      return false;

   /* Check if the other src can have its mods represented. */
   uint64_t mod_bitset = pco_ref_mods_to_bitset(instr->src[!src_index]);
   return pco_instr_src_has_mods(instr, src_index, mod_bitset);
}

static inline bool instr_is_signed(const pco_instr *instr)
{
   return pco_instr_has_s(instr) && pco_instr_get_s(instr);
}

static inline bool try_fwd_prop_movi_constreg(pco_instr *parent_instr, pco_ref *psrc, pco_instr *instr)
{
   if (parent_instr->op != PCO_OP_MOVI16 && parent_instr->op != PCO_OP_MOVI32)
      return false;

   pco_ctx *ctx = instr->parent_func->parent_shader->ctx;
   uint32_t imm = pco_ref_get_imm(parent_instr->src[0]);
   pco_ref constreg = pco_constreg_lookup(ctx, imm, false);

   if (pco_ref_is_null(constreg))
      return false;

   /* Don't propagate if the instruction isn't signed. */
   if (pco_ref_has_int_mods_set(constreg) && !instr_is_signed(instr))
      return false;

   /* See if there's an alternate variant that could work. */
   if (!pco_ref_can_prop_mods(constreg, *psrc)) {
      constreg = pco_constreg_lookup(ctx, imm, true);
      if (pco_ref_is_null(constreg) || !pco_ref_can_prop_mods(constreg, *psrc))
         return false;
   }

   pco_ref repl = pco_ref_prop_mods(constreg, *psrc);

   /* Make sure the instr src support having these mods applied. */
   unsigned src_index = psrc - instr->src;
   uint64_t mod_bitset = pco_ref_mods_to_bitset(repl);

   if (!pco_instr_src_has_mods(instr, src_index, mod_bitset)) {
      /* If the src doesn't support the mods, try commuting it. */
      if (!pco_instr_can_commute_src(instr, src_index))
         return false;

      if (!pco_instr_src_has_mods(instr, !src_index, mod_bitset))
         return false;

      SWAP(instr->src[src_index], instr->src[!src_index]);
      src_index = !src_index;
      psrc = &instr->src[src_index];
   }

   *psrc = repl;

   return true;
}

static inline bool try_fwd_prop_fimov(pco_instr *parent_instr, pco_ref *psrc, pco_instr *instr)
{
   if (parent_instr->op != PCO_OP_FMOV && parent_instr->op != PCO_OP_IMOV)
      return false;

   /* Only do this for instructions in the same block. */
   if (parent_instr->parent_block != instr->parent_block)
      return false;

   /* Can't forward propagate sat. */
   if (parent_instr->op == PCO_OP_FMOV && pco_instr_get_fsat(parent_instr))
      return false;


   pco_ref src = parent_instr->src[0];

   /* Don't propagate if the instruction isn't signed. */
   if (pco_ref_has_int_mods_set(src) && !instr_is_signed(instr))
      return false;

   if (!pco_ref_can_prop_mods(src, *psrc))
      return false;

   pco_ref repl = pco_ref_prop_mods(src, *psrc);

   /* Make sure the instr src support having these mods applied. */
   unsigned src_index = psrc - instr->src;
   uint64_t mod_bitset = pco_ref_mods_to_bitset(repl);

   if (!pco_instr_src_has_mods(instr, src_index, mod_bitset)) {
      /* If the src doesn't support the mods, try commuting it. */
      if (!pco_instr_can_commute_src(instr, src_index))
         return false;

      if (!pco_instr_src_has_mods(instr, !src_index, mod_bitset))
         return false;

      SWAP(instr->src[src_index], instr->src[!src_index]);
      src_index = !src_index;
      psrc = &instr->src[src_index];
   }

   *psrc = repl;

   return true;
}

static inline pco_ref pco_vec_get_comp(pco_instr **writes, pco_instr *vec, unsigned index)
{
   assert(index < pco_ref_get_chans(vec->dest[0]));

   /* If we've gone into an op that just returns a vec but isn't the vec op
    * itself, then we can't really get anything.
    */
   if (vec->op != PCO_OP_VEC)
      return pco_ref_null();

   unsigned accum_chans = 0;
   for (unsigned s = 0; s < vec->num_srcs; ++s) {
      pco_ref comp = vec->src[s];
      unsigned comp_chans = pco_ref_get_chans(comp);

      if (index < accum_chans || index >= (accum_chans + comp_chans)) {
         accum_chans += comp_chans;
         continue;
      }

      /* Single element, return. */
      if (comp_chans == 1)
         return comp;

      /* Else, we've either got a vec ref of hw regs... */
      unsigned sub_index = index - accum_chans;
      if (pco_ref_is_hwreg(comp)) {
         comp = pco_ref_chans(comp, 1);
         comp = pco_ref_offset(comp, sub_index);
         return comp;
      }

      /* ... or a collated vec (SSA), so we recurse, if we can. */
      if (!writes)
         return pco_ref_null();

      pco_instr *collated_vec = writes[pco_ref_get_ssa_index(comp)];
      if (!collated_vec)
         return pco_ref_null();

      return pco_vec_get_comp(writes, collated_vec, sub_index);
   }

   /* The assertion should've caught this... */
   UNREACHABLE("");
}

static inline bool try_fwd_prop_vec_comp_hwreg(pco_instr **writes, pco_instr *parent_instr, pco_ref *psrc)
{
   if (parent_instr->op != PCO_OP_COMP)
      return false;

   pco_ref vec_src = parent_instr->src[0];
   unsigned comp_index = pco_ref_get_imm(parent_instr->src[1]);

   pco_ref repl = *psrc;
   if (pco_ref_is_hwreg(vec_src)) {
      /* The vec src itself is a vec ref of hw regs; select the relevant one. */
      repl = pco_ref_chans(vec_src, 1);
      repl = pco_ref_offset(repl, comp_index);
   } else {
      /* The vec src is a vec instruction, and the comp index might be pointing to
       * a hw reg.
       */
      pco_instr *vec = writes[pco_ref_get_ssa_index(vec_src)];
      if (!vec)
         return false;

      /* Get the component ref, if it's a hwreg. */
      repl = pco_vec_get_comp(writes, vec, comp_index);
      if (!pco_ref_is_hwreg(repl))
         return false;
   }

   *psrc = pco_ref_copy_mods(repl, *psrc);

   return true;
}

/**
 * \brief Instruction forward-propagation pass.
 *
 * \param[in,out] shader PCO shader.
 * \return True if any forward-propagations were performed.
 */
bool pco_opt_fwd_prop(pco_shader *shader)
{
   bool progress = false;
   pco_instr **writes;

   pco_foreach_func_in_shader (func, shader) {
      writes = rzalloc_array_size(NULL, sizeof(*writes), func->next_ssa);

      pco_foreach_instr_in_func (instr, func) {
         pco_foreach_instr_dest_ssa (pdest, instr) {
            writes[pdest->val] = instr;
         }

         pco_foreach_instr_src_ssa (psrc, instr) {
            pco_instr *parent_instr = writes[psrc->val];

            if (!parent_instr)
               continue;

            /* Plain copy-prop. */
            if (try_fwd_prop_mov(parent_instr, psrc))
               ;
            /* Immediates -> const regs. */
            else if (try_fwd_prop_movi_constreg(parent_instr, psrc, instr))
               ;
            /* Copy-prop with float/int modifiers. */
            else if (try_fwd_prop_fimov(parent_instr, psrc, instr))
               ;
            /* Copy-prop vector components referencing hardware registers. */
            else if (try_fwd_prop_vec_comp_hwreg(writes, parent_instr, psrc))
               ;
            else
               continue;

            progress = true;
         }
      }

      ralloc_free(writes);
   }

   return progress;
}

static inline bool instr_has_non_ssa_dests(const pco_instr *instr)
{
   pco_foreach_instr_dest (pdest, instr) {
      if (!pco_ref_is_ssa(*pdest))
         return true;
   }

   return false;
}

static inline bool instr_has_non_static_srcs(const pco_instr *instr)
{
   pco_foreach_instr_src (psrc, instr) {
      if (!pco_ref_is_static(*psrc))
         return true;
   }

   return false;
}

/**
 * \brief Checks whether an instruction has side-effects.
 *
 * \param[in] instr Instruction to check.
 * \return True if the instruction has side-effects.
 */
static inline bool instr_has_side_effects(const pco_instr *instr)
{
   /* Instructions with no destinations can be assumed to have side-effects. */
   if (!instr->num_dests)
      return true;

   /* Instructions with non-SSA dests can be assumed to have side-effects. */
   if (instr_has_non_ssa_dests(instr))
         return true;

   /* Non-global atomic instructions. */
   if (pco_instr_has_atom(instr) && pco_instr_get_atom(instr))
      return true;

   switch (instr->op) {
   case PCO_OP_ATOMIC:
   /* TODO: If gradient instructions are dead, then surely removing them is fine
    * since they're going to be dead on all instances? Side-effects in this
    * context isn't the same as considering whether they can be in control flow,
    * where if one instance is active but the surrounding ones aren't then we
    * have a problem because the result of the gradient instruction will be
    * wrong... Try and remove these?
    */
   case PCO_OP_FDSX:
   case PCO_OP_FDSY:

   /* TODO: we don't really want to mark this as having side-effects, but
    * idfwdf does smp without using the results.
    */
   case PCO_OP_SMP:

   case PCO_OP_IADD32_ATOMIC:
   case PCO_OP_XCHG_ATOMIC:
   case PCO_OP_CMPXCHG_ATOMIC:
   case PCO_OP_MIN_ATOMIC:
   case PCO_OP_MAX_ATOMIC:
   case PCO_OP_LOGICAL_ATOMIC:

   case PCO_OP_OP_ATOMIC_OFFSET:

   case PCO_OP_FLUSH_DMA:

      return true;

   default:
      break;
   }

   /* - Conditional instructions aren't included since they always have non-SSA
    *   dests, which inherently make them ineligible for DCE.
    *
    * - Sample write instructions have no dests, and are automatically marked
    *   as having side-effects.
    */

   return false;
}

static bool pco_instr_dests_are_used(const pco_instr *instr, BITSET_WORD *ssa_used)
{
   pco_foreach_instr_dest_ssa (pdest, instr) {
      if (BITSET_TEST(ssa_used, pdest->val))
         return true;
   }

   return false;
}

/**
 * \brief Performs DCE.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_opt_dce(pco_shader *shader)
{
   bool progress = false;
   BITSET_WORD *ssa_used;

   pco_foreach_func_in_shader (func, shader) {
      ssa_used = BITSET_RZALLOC(NULL, func->next_ssa);

      /* Collect SSA sources used in if conditions to start, since they aren't
       * going to be encountered any other way.
       */
      pco_foreach_ssa_if_in_func (pif, func) {
         BITSET_SET(ssa_used, pif->cond.val);
      }

      /* Remove instructions with unused SSA destinations (if they also have no
       * side-effects).
       *
       * Work in reverse, and collect used SSA srcs from live instructions so
       * that chains of dead instructions can be removed in a single pass.
       */
      pco_foreach_instr_in_func_safe_rev (instr, func) {
         /* Note: pco_instr_dests_are_used is only evaluated if the instr
          * doesn't have side-effects.
          */
         if (!instr_has_side_effects(instr) &&
             !pco_instr_dests_are_used(instr, ssa_used)) {
            /* Instruction has no side effects, has only SSA dests, but
             * none of them were used; delete it.
             */
            pco_instr_delete(instr);
            progress = true;
         } else {
            /* Instruction is live; mark any SSA srcs as such. */
            pco_foreach_instr_src_ssa(psrc, instr) {
               BITSET_SET(ssa_used, psrc->val);
            }
         }
      }

      ralloc_free(ssa_used);
   }

   return progress;
}

static inline bool only_uncollated_elems(pco_instr *vec)
{
   pco_foreach_instr_src (psrc, vec) {
      if (pco_ref_get_chans(*psrc) > 1)
         return false;
   }

   return true;
}

/**
 * \brief Shrinks vectors with unused components.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_opt_shrink_vecs(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      pco_foreach_instr_in_func (vec, func) {
         if (vec->op != PCO_OP_VEC)
            continue;

         /* Can't shrink if has collated elems. */
         if (!only_uncollated_elems(vec))
            continue;

         pco_ref *pdest = &vec->dest[0];
         unsigned chans_used = 0;
         unsigned chans = pco_ref_get_chans(*pdest);
         pco_foreach_instr_in_func_from (instr, vec) {
            if (instr->op == PCO_OP_COMP) {
               pco_ref src = instr->src[0];
               if (!pco_ref_is_ssa(src))
                  continue;

               if (src.val != pdest->val)
                  continue;

               unsigned offset = pco_ref_get_imm(instr->src[1]);
               chans_used = MAX2(chans_used, offset);

               continue;
            }

            pco_foreach_instr_src_ssa (psrc, instr) {
               if (psrc->val == pdest->val) {
                  chans_used = MAX2(chans_used, pco_ref_get_chans(*psrc) - 1);
               }
            }
         }

         ++chans_used;
         assert(chans_used <= chans);

         /* Whole vec used, skip. */
         if (chans_used == chans)
            continue;

         /* Update the vec. */
         vec->num_srcs = chans_used;
         *pdest = pco_ref_chans(*pdest, chans_used);

         progress = true;
      }
   }

   return progress;
}

bool pco_opt_comp_only_vecs(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      pco_foreach_instr_in_func (vec, func) {
         if (vec->op != PCO_OP_VEC)
            continue;

         bool used_by_noncomps = false;
         pco_ref dest = vec->dest[0];

         struct util_dynarray comps = UTIL_DYNARRAY_INIT;

         pco_foreach_instr_in_func_from (instr, vec) {
            if (instr->op == PCO_OP_COMP) {
               if (instr->src[0].val == dest.val) {
                  util_dynarray_append(&comps, instr);
               }

               continue;
            }

            pco_foreach_instr_src_ssa (psrc, instr) {
               if (psrc->val == dest.val) {
                  used_by_noncomps = true;
                  break;
               }
            }

            if (used_by_noncomps)
               break;
         }

         if (used_by_noncomps) {
            util_dynarray_fini(&comps);
            continue;
         }

         /* Has collated vec, skip. */
         /* TODO: support this. */
         if (vec->num_srcs != util_dynarray_num_elements(&comps, pco_instr *)) {
            util_dynarray_fini(&comps);
            continue;
         }

         util_dynarray_foreach (&comps, pco_instr *, _comp) {
            pco_instr *comp = *_comp;
            pco_ref dest = comp->dest[0];
            assert(pco_ref_is_ssa(dest));

            unsigned offset = pco_ref_get_imm(comp->src[1]);
            assert(offset < vec->num_srcs);

            pco_builder b =
               pco_builder_create(func, pco_cursor_before_instr(comp));
            pco_mov(&b, comp->dest[0], vec->src[offset]);

            pco_instr_delete(comp);
         }

         util_dynarray_fini(&comps);
         progress = true;
      }
   }

   return progress;
}

#define HASH(hash, data) XXH32(&(data), sizeof((data)), hash)

static uint32_t
pco_hash_ref(uint32_t hash, pco_ref ref, bool ignore_val)
{
   /* Clear padding. */
   ref._pad = 0;
   ref.__pad = 0;
   ref.___pad = 0;

   /* Clear irrelevant members. */
   if (!pco_ref_is_reg(ref)) {
      ref.reg_class = 0;
      ref.idxed = 0;
   }

   if (!ref.idxed) {
      ref.idx_num = 0;
   }

   if (ignore_val)
      ref.val = 0;

   return HASH(hash, ref);
}

static uint32_t
pco_hash_instr(const pco_instr *instr)
{
   uint32_t hash = 0;
   const struct pco_op_info *info = &pco_op_info[instr->op];

   hash = HASH(hash, instr->op);

   /* Ignore the value of SSA dests, just hash the other metadata. */
   pco_foreach_instr_dest (pdest, instr) {
      hash = pco_hash_ref(hash, *pdest, pco_ref_is_ssa(*pdest));
   }

   pco_foreach_instr_src (psrc, instr) {
      hash = pco_hash_ref(hash, *psrc, false);
   }

   if (info->has_target_cf_node)
      hash = HASH(hash, instr->target_cf_node);
   else
      assert(list_is_empty(&instr->phi_srcs));

   u_foreach_bit64 (op_mod, info->mods) {
      uint32_t mod = pco_instr_get_mod(instr, op_mod);
      hash = HASH(hash, mod);
   }

   return hash;
}

static uint32_t
hash_instr(const void *_instr)
{
   return pco_hash_instr((const pco_instr *)_instr);
}

static bool
instrs_are_equal(const void *_instr0, const void *_instr1)
{
   return pco_instrs_are_equal((const pco_instr *)_instr0, (const pco_instr *)_instr1);
}

/**
 * \brief Performs CSE.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_opt_cse(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      struct set *instr_set = _mesa_set_create(NULL, hash_instr, instrs_are_equal);
      pco_ref *cse_dests = rzalloc_array_size(NULL, sizeof(*cse_dests), func->next_ssa);

      pco_foreach_block_in_func (block, func) {
         /* Start fresh for each block. */
         _mesa_set_clear(instr_set, NULL);
         memset(cse_dests, 0, sizeof(*cse_dests) * func->next_ssa);

         pco_foreach_instr_in_block (instr, block) {
            /* Go through each ssa src to check if we've already matched a
             * CSE-ed destination that we can replace it with.
             */
            pco_foreach_instr_src_ssa (psrc, instr) {
               pco_ref cse_dest = cse_dests[pco_ref_get_ssa_index(*psrc)];
               if (!pco_ref_is_null(cse_dest)) {
                  *psrc = pco_ref_copy_mods(cse_dest, *psrc);
                  progress = true;
               }
            }

            /* Don't allow instructions with side-effects to be CSE-ed. */
            if (instr_has_side_effects(instr) ||
                instr_has_non_static_srcs(instr)) {
               continue;
            }

            /* Skip mov immediates since we don't want to undo their
             * rematerialization.
             */
            if (instr->op == PCO_OP_MOVI16 || instr->op == PCO_OP_MOVI32)
               continue;

            /* Try to add the current instruction to the set; if it instead
             * matches an instruction already in the set (which will have been
             * encountered earlier in the block), then update the CSE dests such
             * that later instructions that use the current instruction's dests
             * can use the matched instruction's dests instead.
             */
            bool found;
            struct set_entry *entry =
               _mesa_set_search_or_add(instr_set, instr, &found);
            if (found) {
               const pco_instr *cse_instr = entry->key;
               for (unsigned u = 0; u < instr->num_dests; ++u) {
                  cse_dests[pco_ref_get_ssa_index(instr->dest[u])] =
                     cse_instr->dest[u];
               }
            }
         }
      }

      ralloc_free(cse_dests);
      _mesa_set_destroy(instr_set, NULL);
   }

   return progress;
}
