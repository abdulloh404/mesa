/*
 * Copyright © 2026 Imagination Technologies Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "pco_common.h"
#include "pco_internal.h"
#include "pco_builder.h"
#include "util/u_dynarray.h"

#if 0
struct copy {
   pco_ref src;
   unsigned dst;
};

enum status {
   PENDING = 0,
   COPYING,
   COPIED,
};

/* recursively move registers. If any cycles are detected abort */
static bool
move_one(pco_builder *b, pco_instr *instr, enum status *s, unsigned i)
{
   s[i] = COPYING;

   bool cycle_found = false;

   for (unsigned j = 0; j < instr->num_srcs; j++) {
      if (pco_refs_are_equal(instr->src[j], instr->dest[i], true)) {
         switch (s[j]) {
         case PENDING:
            cycle_found |= move_one(b, instr, s, j);
            break;
         case COPYING:
            cycle_found = j != i;
            break;
         case COPIED:
            break;
         }
      }
   }

   if (!cycle_found) {
      if (!pco_refs_are_equal(instr->src[i], instr->dest[i], true))
         pco_mov(b, instr->dest[i], instr->src[i]);
      s[i] = COPIED;
   }

   return cycle_found;
}

/* recursively swap registers. Handles remaining cycles */
static void
swap_one(pco_builder *b, pco_instr *instr, enum status *s, unsigned i)
{
   assert(s[i] == COPYING);

   if (!pco_refs_are_equal(instr->src[i], instr->dest[i], true))
      pco_mbyp2(b, instr->dest[i], instr->src[i], instr->src[i], instr->dest[i]);

   pco_ref swapped = instr->src[i];

   for (unsigned j = 0; j < instr->num_srcs; j++) {
      if (pco_refs_are_equal(instr->src[j], instr->dest[i], true)) {
         instr->src[j] = swapped;
      }
   }
   s[i] = COPIED;
}

static bool pco_lower_par_copy(pco_instr *instr)
{
   if (instr->op != PCO_OP_PAR_COPY)
      return false;

   assert(instr->num_srcs == instr->num_dests);

   pco_builder b =
      pco_builder_create(instr->parent_func, pco_cursor_before_instr(instr));

   enum status s[instr->num_srcs];
   memset(s, PENDING, sizeof(s));

   for (unsigned i = 0; i < instr->num_srcs; i++) {
      if (s[i] == PENDING)
         move_one(&b, instr, s, i);
   }

   for (unsigned i = 0; i < instr->num_srcs; i++) {
      if (s[i] == COPYING)
         swap_one(&b, instr, s, i);
   }

   pco_instr_delete(instr);
   return true;
}

bool pco_lower_par_copies(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      pco_foreach_instr_in_func_safe (instr, func) {
         progress |= pco_lower_par_copy(instr);
      }
   }

   return progress;
}
#endif


typedef struct _pco_copy {
   pco_ref src;
   pco_ref dest;
   bool s1;

   bool done;
} pco_copy;

static inline bool
copy_blocked(pco_copy *copy, unsigned *temp_use_counts, unsigned lowest_temp)
{
   return temp_use_counts[pco_ref_get_temp(copy->dest) - lowest_temp] > 0;
}

static inline void
do_copy(pco_builder *b, enum pco_exec_cnd exec_cnd, pco_copy *copy)
{
   if (copy->s1)
      pco_movs1(b, copy->dest, copy->src, .exec_cnd = exec_cnd);
   else
      pco_mbyp(b, copy->dest, copy->src, .exec_cnd = exec_cnd);
}

static inline void
do_swap(pco_builder *b, enum pco_exec_cnd exec_cnd, pco_copy *copy)
{
   assert(!copy->s1);

   pco_mbyp2(b,
             copy->dest,
             pco_ref_reset_mods(copy->src),
             copy->src,
             copy->dest,
             .exec_cnd = exec_cnd);
}

static void emit_copies(pco_builder *b,
                        struct util_dynarray *copies,
                        enum pco_exec_cnd exec_cnd,
                        unsigned highest_temp,
                        unsigned lowest_temp)
{
   unsigned temp_range = highest_temp - lowest_temp + 1;
   unsigned *temp_use_counts =
      rzalloc_array_size(NULL, sizeof(*temp_use_counts), temp_range);
   pco_copy **temp_writes =
      rzalloc_array_size(NULL, sizeof(*temp_writes), temp_range);

   util_dynarray_foreach (copies, pco_copy, copy) {
      if (pco_ref_is_temp(copy->src))
         ++temp_use_counts[pco_ref_get_temp(copy->src) - lowest_temp];

      temp_writes[pco_ref_get_temp(copy->dest) - lowest_temp] = copy;
   }

   bool progress = true;
   while (progress) {
      progress = false;

      util_dynarray_foreach (copies, pco_copy, copy) {
         if (!copy->done && !copy_blocked(copy, temp_use_counts, lowest_temp)) {
            copy->done = true;
            progress = true;
            do_copy(b, exec_cnd, copy);

            if (pco_ref_is_temp(copy->src))
               --temp_use_counts[pco_ref_get_temp(copy->src) - lowest_temp];

            temp_writes[pco_ref_get_temp(copy->dest) - lowest_temp] = NULL;
         }
      }

      if (progress)
         continue;

      util_dynarray_foreach (copies, pco_copy, copy) {
         if (copy->done)
            continue;

         if (pco_refs_are_equal(copy->src, copy->dest, true)) {
            copy->done = true;
            continue;
         }

         do_swap(b, exec_cnd, copy);
         copy->src = pco_ref_reset_mods(copy->src);

         util_dynarray_foreach (copies, pco_copy, blocking) {
            if (blocking->done)
               continue;

            if (pco_ref_is_temp(blocking->src) &&
                pco_ref_get_temp(blocking->src) >=
                   pco_ref_get_temp(copy->dest) &&
                pco_ref_get_temp(blocking->src) <
                   (pco_ref_get_temp(copy->dest) + 1)) {
               blocking->src = pco_ref_offset(blocking->src,
                                              pco_ref_get_temp(copy->src) -
                                                 pco_ref_get_temp(copy->dest));
            }
         }

         copy->done = true;
      }
   }

   util_dynarray_foreach (copies, pco_copy, copy) {
      assert(copy->done);
   }

   ralloc_free(temp_writes);
   ralloc_free(temp_use_counts);
}

static bool pco_lower_par_copy(pco_instr *instr)
{
   if (instr->op != PCO_OP_PAR_COPY)
      return false;

   struct util_dynarray copies = UTIL_DYNARRAY_INIT;

   assert(instr->num_srcs == instr->num_dests);
   unsigned highest_temp = 0;
   unsigned lowest_temp = ~0;
   enum pco_exec_cnd exec_cnd = pco_instr_get_exec_cnd(instr);

   for (unsigned i = 0; i < instr->num_srcs; i++) {
      pco_ref src = instr->src[i];
      pco_ref dest = instr->dest[i];
      if (pco_ref_is_null(src))
         src = pco_zero;
      
      highest_temp =
         MAX3(highest_temp,
              pco_ref_is_temp(src) ? pco_ref_get_temp(src)
                                   : highest_temp,
              pco_ref_is_temp(dest) ? pco_ref_get_temp(dest)
                                    : highest_temp);

      lowest_temp =
         MIN3(lowest_temp,
              pco_ref_is_temp(src) ? pco_ref_get_temp(src)
                                   : lowest_temp,
              pco_ref_is_temp(dest) ? pco_ref_get_temp(dest)
                                    : lowest_temp);

      pco_copy copy = {
         .src = src,
         .dest = dest,
         .s1 = pco_ref_is_reg(src) &&
               pco_ref_get_reg_class(src) == PCO_REG_CLASS_SPEC,
      };

      util_dynarray_append(&copies, copy);
   }

   pco_builder b = pco_builder_create(
      instr->parent_func, pco_cursor_before_instr(instr));
   emit_copies(&b, &copies, exec_cnd, highest_temp, lowest_temp);


   pco_instr_delete(instr);
   return true;
}

bool pco_lower_par_copies(pco_shader *shader)
{
   bool progress = false;

   pco_foreach_func_in_shader (func, shader) {
      pco_foreach_instr_in_func_safe (instr, func) {
         progress |= pco_lower_par_copy(instr);
      }
   }

   return progress;
}
