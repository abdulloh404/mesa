/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "util/macros.h"
#include "jay_builder.h"
#include "jay_builder_opcodes.h"
#include "jay_ir.h"
#include "jay_opcodes.h"
#include "jay_private.h"

static void
lower_send_gathers(jay_function *func,
                   jay_inst *I,
                   unsigned *next_gather,
                   unsigned max_gathers)
{
   if (I->op != JAY_OPCODE_SEND)
      return;

   /* Number of 32-bit gather registers needed for this SEND */
   unsigned num_regs = 0;
   unsigned min_align = 1;

   if (func->shader->use_efficient_64bit) {
      for (unsigned i = 0; i < 2; ++i) {
         if (!jay_is_null(I->src[i])) {
            num_regs += 2;
            min_align = MAX2(min_align, 2);
         }
      }
   }

   /* Array of gather locations */
   unsigned gather_nr = 0;
   uint8_t gather_locs[16] = {};

   if (!jay_is_null(I->src[2])) {
      assert(func->shader->devinfo->ver >= 30);
      assert(I->src[2].file == GATHER);
      assert(jay_type_size_bits(jay_send_type_0(I)) > 16);
      assert(jay_type_size_bits(jay_send_type_1(I)) > 16);

      unsigned split_nr = 0;
      struct jay_split_src {
         enum jay_file file;
         unsigned reg;
         unsigned len_dw;
         unsigned block_nr;
         bool is_src_1;
      } split_srcs[2] = {};

      unsigned simd = func->shader->dispatch_width >> I->simd_split;

      /* Build the list of registers to gather from */
      for (unsigned s = 3; s < jay_num_isa_srcs(I); ++s) {
         enum jay_file file = I->src[s].file;
         unsigned reg = I->src[s].reg;
         unsigned len_dw = jay_num_regs(I->src[s]) / 2;
         struct jay_register_block block =
            jay_lookup_block(&func->shader->partition, reg, file);
         unsigned block_nr = block.start_gpr;
         bool is_src_1 = s >= jay_send_split(I);

         if (file == UGPR) {
            len_dw = align(len_dw, jay_ugpr_per_grf(func->shader));
         }

         /* We assigned vector affinities during RA that biased gather sources
          * from SEND instructions towards allocating as a pair of contiguous
          * blocks. This allows us to sometimes convert them back into a split
          * SEND, which has a lower overhead than using the scalar registers.
          */
         if (split_nr < 2) {
            if (split_srcs[split_nr].file == file &&
               split_srcs[split_nr].reg + split_srcs[split_nr].len_dw * 2 ==
                  reg &&
               split_srcs[split_nr].block_nr == block_nr &&
               split_srcs[split_nr].is_src_1 == is_src_1) {
               split_srcs[split_nr].len_dw += len_dw;
            } else if (!split_srcs[split_nr].len_dw || ++split_nr < 2) {
               assert(!is_src_1 || split_nr != 0);
               split_srcs[split_nr] = (struct jay_split_src){
                  file, reg, len_dw, block_nr, is_src_1
               };
            }
         }

         unsigned grf_size_B = jay_grf_size_B(func->shader);
         unsigned grf_offset_B = jay_reg_offset_B(func->shader, I, s);
         unsigned grf_nr = grf_offset_B / grf_size_B;
         assert(grf_offset_B % grf_size_B == 0 && "src alignment");

         if (file == UGPR) {
            len_dw /= jay_ugpr_per_grf(func->shader);
         } else {
            len_dw *= jay_grf_per_gpr_at_width(func->shader, simd);
         }

         /* If we ever get > 256 GRFs, make partitioning guarantee this */
         assert(grf_nr + len_dw - 1 <= UINT8_MAX);

         for (unsigned r = 0; r < len_dw; ++r) {
            gather_locs[gather_nr++] = grf_nr + r;
         }
      }

      /* Assign at dword granularity, going any smaller has no added benefit */
      gather_nr = DIV_ROUND_UP(gather_nr, 4);

      if (split_nr < 2) {
         /* If we have 2 contiguous blocks, convert to split-SEND */
         jay_shrink_isa_sources(I, 5);
         jay_set_send_split(I, split_srcs[1].is_src_1 ? 4 : 5);
         I->src[2] = jay_null();

         for (unsigned i = 0; i < 2; ++i) {
            const struct jay_split_src *r = &split_srcs[i];
            I->src[3 + i] =
               r->len_dw ? jay_bare_regs(r->file, 16, r->reg, r->len_dw * 2) :
                           jay_null();
         }

         gather_nr = 0;
      } else {
         num_regs += gather_nr;
         min_align = MAX2(min_align, 2 - gather_nr % 2);
      }
   }

   if (num_regs == 0) {
      return;
   }

   jay_builder b = jay_init_builder(func, jay_before_inst(I));

   /* Choose the gather registers round-robin to avoid serializing messages. */
   unsigned first = align(*next_gather, min_align);
   unsigned last = num_regs + first;
   unsigned units = jay_size_regs(JAY_SIZE_32);
   assert(num_regs * units <= max_gathers);

   if (last * units > max_gathers) {
      first = 0;
      last = num_regs;
   }

   if (func->shader->use_efficient_64bit) {
      /* If Efficient64 is enabled we use these for indirect descriptors.
       *
       * With the new Xe3p regioning restrictions, we cannot use a single
       * MOV to do this unless we chose an ARF subregister number that matches
       * the GRF subregister number.
       *
       * TODO: Proper RA for these, respecting the above restriction
       */
      for (unsigned i = 0; i < 2; ++i) {
         if (jay_is_null(I->src[i])) {
            continue;
         }

         jay_def dst = jay_bare_regs(GATHER, 16, first * units, 2 * units);
         assert(dst.reg % (2 * units) == 0 && "qword alignment");

         for (unsigned j = 0; j < 2; ++j) {
            jay_def d = jay_extract_range(dst, j * units, units);
            jay_def s = jay_extract_range(I->src[i], j * units, units);
            jay_set_reg(&d, dst.reg + j * units);
            jay_set_reg(&s, I->src[i].reg + j * units);
            jay_MOV(&b, d, s)->type = JAY_TYPE_U32;
         }

         I->src[i] = dst;

         first += 2;
      }
   }

   if (gather_nr > 0) {
      I->src[2].reg = first * units;

      /* Store the GRF locations in the gather registers for SEND-gather. */
      for (unsigned reg = 0; reg < gather_nr; ++reg) {
         bool qw = (gather_nr - reg) > 1 && (first + reg) % 2 == 0;
         jay_def dst = jay_extract_range(I->src[2], reg, qw ? 2 : 1);
         dst.reg = (first + reg) * units;

         if (qw) {
            jay_MOV_IMM64(&b, dst, *(uint64_t *) &gather_locs[reg++ * 4]);
         } else {
            jay_MOV(&b, dst, *(uint32_t *) &gather_locs[reg * 4]);
         }
      }

      first += gather_nr;
   }

   assert(first == last);
   *next_gather = first;
}

static void
lower_send_desc_mlen(jay_function *func,
                     jay_inst *I,
                     struct util_dynarray *addr_desc_imm)
{
   if (I->op == JAY_OPCODE_PACK_MLEN) {
      assert(!func->shader->use_efficient_64bit);
      assert(jay_base_index(I->dst) != JAY_SENTINEL);
      assert(I->dst.file == J_ADDRESS);

      /* Add the instruction to the array for quick access */
      util_dynarray_append(addr_desc_imm, I);

   } else if (I->op == JAY_OPCODE_SEND) {
      const bool gather = !jay_is_null(I->src[2]);
      assert(gather || jay_num_isa_srcs(I) == 5);
      jay_send_info *info = jay_get_send_info(I);
      unsigned simd = func->shader->dispatch_width >> I->simd_split;
      unsigned lens[3] = {};

      for (unsigned i = 0; i <= jay_num_isa_srcs(I) - 3; ++i) {
         jay_def x = i == 0 ? I->dst : I->src[2 + i];
         unsigned len = jay_num_regs(x);

         if (x.file == UGPR) {
            len = DIV_ROUND_UP(len, jay_ugpr_per_grf(func->shader) * 2);
         } else {
            len = (len * jay_grf_per_gpr_at_width(func->shader, simd)) / 2;
         }

         if (i != 0 && gather) {
            lens[1] += len;
         } else {
            lens[i] = len;
         }
      }

      info->mlen_0 = lens[1];
      info->mlen_1 = lens[2];

      if (!func->shader->use_efficient_64bit) {
         /* Before Xe3p+Efficient64, source lengths are awkwardly packed into
          * the message descriptors instead of two dedicated immediates.
          */
         info->msg_desc_imm |=
            gen_message_desc_encode(func->shader->devinfo, &(gen_message_desc) {
               .response_length = lens[0],
               .msg_length = lens[1],
               .header_present = info->has_header,
            });
         info->msg_desc_imm |=
            (uint64_t) gen_message_ex_desc(func->shader->devinfo, lens[2]) << 32;

         /* And we may have to generate some extra arithmetic if a descriptor
          * is indirect to OR the final length values into it using the ALU.
          */
         for (unsigned i = 0; i < 2; ++i) {
            if (jay_is_null(I->src[i])) {
               continue;
            }

            if (i != 0 && jay_send_bindless(I)) {
               /* We have both an address register and an immediate for
                * extended descriptor, the ex_mlen is packed into the immediate
                * and we can leave the address register alone.
                */
               assert(I->src[i].file == J_ADDRESS);
               continue;
            }

            if (jay_base_index(I->src[i]) == JAY_SENTINEL) {
               /* Skip non-SSA address register users (spills/fills) */
               continue;
            }

            jay_inst *pack_mlen = NULL;

            util_dynarray_foreach(addr_desc_imm, jay_inst *, etr) {
               if (jay_defs_equivalent((*etr)->dst, I->src[i])) {
                  pack_mlen = *etr;
                  util_dynarray_delete_unordered_ptr(addr_desc_imm,
                                                     jay_inst *, etr);
                  break;
               }
            }

            assert(pack_mlen && "should've found something");
            assert(jay_is_null(pack_mlen->src[1]));

            uint32_t bits = (uint32_t) (info->msg_desc_imm >> (i * 32));

            /* Convert the PACK_MLEN to an instruction that ORs the dynamic
             * and immediate portions and stores it in the register.
             *
             * XXX: This obviously produces some duplicated instructions
             */
            if (jay_is_imm(pack_mlen->src[0])) {
               bits |= jay_as_uint(pack_mlen->src[0]);
               pack_mlen->op = JAY_OPCODE_MOV;
               pack_mlen->src[0] = jay_imm(bits);
               jay_shrink_isa_sources(pack_mlen, 1);
            } else if (bits) {
               pack_mlen->op = JAY_OPCODE_OR;
               pack_mlen->src[1] = jay_imm(bits);
            } else {
               pack_mlen->op = JAY_OPCODE_MOV;
               jay_shrink_isa_sources(pack_mlen, 1);
            }
         }
      }
   }
}

static void
pass(jay_function *func)
{
   struct util_dynarray addr_desc_imm = { 0 };

   unsigned max_gathers =
      jay_num_gathers(func->shader) / jay_size_regs(JAY_SIZE_32);

   if (func->shader->use_efficient_64bit) {
      /* For Efficient64 we reserve the last qword of scalar registers for
       * spilling by ABI. Check jay_lower_spill for more details.
       *
       * We could theoretically reload these at any time from the reloc
       * constants instead of completely reserving the scalar register if
       * we eventually run into some kind of shortage.
       */
      max_gathers -= 2 * jay_size_regs(JAY_SIZE_32);
   }

   jay_foreach_block(func, block) {
      /* Reduce gather register conflicts across blocks by choosing a random
       * starting point for each block.
       */
      unsigned next_gather = hash_block_index(block) % (max_gathers - 1);

      jay_foreach_inst_in_block_safe(block, I) {
         lower_send_gathers(func, I, &next_gather, max_gathers);
         lower_send_desc_mlen(func, I, &addr_desc_imm);
      }
   }

   assert(!addr_desc_imm.size);
   util_dynarray_fini(&addr_desc_imm);
}

JAY_DEFINE_FUNCTION_PASS(jay_lower_send, pass)
