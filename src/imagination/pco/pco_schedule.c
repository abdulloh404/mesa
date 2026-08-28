/*
 * Copyright © 2024 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

/**
 * \file pco_schedule.c
 *
 * \brief PCO instruction scheduling pass.
 */

#include "pco.h"
#include "pco_builder.h"
#include "pco_internal.h"
#include "util/macros.h"

#include <stdbool.h>

static inline pco_ref pco_instr_get_drc_src(const pco_instr *instr, bool include_idf_wdf)
{
   bool is_idf_wdf = instr->op == PCO_OP_WDF || instr->op == PCO_OP_IDF;
   if (is_idf_wdf && !include_idf_wdf)
      return pco_ref_null();

   pco_foreach_instr_src (psrc, instr) {
      if (pco_ref_is_drc(*psrc))
         return *psrc;
   }

   return pco_ref_null();
}

static inline bool pco_instr_needs_idf(const pco_instr *instr)
{
   return pco_instr_has_idf(instr) && pco_instr_get_idf(instr);
}

static inline pco_ref pco_instr_get_addr_comps(const pco_instr *instr)
{
   switch (instr->op) {
   case PCO_OP_ST32:
   case PCO_OP_ST32_REGBL:
      /* addr{hi,lo} + data, extract. */
      assert(pco_ref_get_chans(instr->src[2]) > 2);
      return pco_ref_chans(instr->src[2], 2);

   case PCO_OP_ST32_CS:
   case PCO_OP_ST32_CS_REGBL:
      /* addr{hi,lo}, return as-is. */
      assert(pco_ref_get_chans(instr->src[3]) == 2);
      return instr->src[3];

   case PCO_OP_ST32_CS_REGBL_DYNSRC:
      /* addr{hi,lo}, return as-is. */
      assert(pco_ref_get_chans(instr->src[4]) == 2);
      return instr->src[4];

   default:
      break;
   }

   UNREACHABLE("Unsupported instruction.");
}

static inline void pco_insert_idf(pco_builder *b, pco_instr *instr, pco_ref drc)
{
   /* Emit the IDF instruction. */
   pco_idf(b, drc, pco_instr_get_addr_comps(instr));

   /* Clear the IDF modifier. */
   pco_instr_set_idf(instr, false);
}

static inline bool pco_try_insert_wait(pco_func *func, pco_instr *instr)
{
   pco_ref drc = pco_instr_get_drc_src(instr, false);
   if (pco_ref_is_null(drc))
      return false;

   pco_builder b = pco_builder_create(func, pco_cursor_after_instr(instr));

   if (pco_instr_needs_idf(instr))
      pco_insert_idf(&b, instr, drc);

   pco_wdf(&b, drc);

   return true;
}

/**
 * \brief Schedules instructions and inserts waits.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_schedule(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      pco_foreach_instr_in_func_safe (instr, func) {
         progress |= pco_try_insert_wait(func, instr);
      }
   }

   return progress;
}
