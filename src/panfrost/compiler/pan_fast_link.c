/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "pan_fast_link.h"
#include <string.h>
#include "valhall_enums.h"

static void
patch_flow_end(void *binary, unsigned instr_offset)
{
   uint64_t *instr = (uint64_t *)((uint8_t *)binary + instr_offset);
   uint64_t flow_mask = (uint64_t)0x1f << 59;

   assert((*instr & flow_mask) == ((uint64_t)VA_FLOW_END << 59));
   *instr = (*instr & ~flow_mask) | ((uint64_t)VA_FLOW_NONE << 59);
}

static unsigned
part_copy_size(const struct pan_shader_part *part)
{
   assert(part->code_size >= 8);
   assert(part->code_size <= part->size);
   return part->code_size;
}

bool
pan_fast_link(struct pan_linked_shader *linked,
              const struct pan_shader_part *prolog,
              const struct pan_shader_part *main_part,
              const struct pan_shader_part *epilog)
{
   assert(main_part && main_part->binary && main_part->size > 0);

   bool has_prolog = prolog && prolog->code_size > 0;
   bool has_epilog = epilog && epilog->code_size > 0;

   /* Copy each part without its trailing padding, so its FLOW_END is the
    * last copied instruction. A non-final part has its FLOW_END patched to
    * FLOW_NONE so execution falls through to the next part. The final part
    * keeps its FLOW_END.
    */
   const unsigned prolog_copy = has_prolog ? part_copy_size(prolog) : 0;
   const unsigned main_copy = part_copy_size(main_part);
   const unsigned epilog_copy = has_epilog ? part_copy_size(epilog) : 0;
   const unsigned code_size = prolog_copy + main_copy + epilog_copy;

   /* Pad the same way bi_pack_valhall() pads a standalone shader, so the
    * linked binary has identical trailing padding regardless of how the
    * individual parts were sized.
    */
   const unsigned total_size = ALIGN_POT(code_size + 16, 128);

   linked->binary = calloc(1, total_size);
   if (!linked->binary)
      return false;

   linked->size = total_size;
   linked->work_reg_count = main_part->work_reg_count;
   linked->preload = main_part->preload;

   unsigned offset = 0;

   if (has_prolog) {
      memcpy(linked->binary, prolog->binary, prolog_copy);
      patch_flow_end(linked->binary, prolog_copy - 8);
      linked->work_reg_count =
         MAX2(linked->work_reg_count, prolog->work_reg_count);
      linked->preload |= prolog->preload;
      offset += prolog_copy;
   }

   memcpy((uint8_t *)linked->binary + offset, main_part->binary, main_copy);

   if (has_epilog) {
      patch_flow_end((uint8_t *)linked->binary + offset, main_copy - 8);
      offset += main_copy;

      memcpy((uint8_t *)linked->binary + offset, epilog->binary, epilog_copy);
      linked->work_reg_count =
         MAX2(linked->work_reg_count, epilog->work_reg_count);
      linked->preload |= epilog->preload;
   }

   return true;
}

void
pan_fast_link_cleanup(struct pan_linked_shader *linked)
{
   free(linked->binary);
   linked->binary = NULL;
   linked->size = 0;
}
