/*
 * Copyright © 2021 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#include "ir3_ra.h"
#include "ir3_shader.h"

struct copy_src {
   unsigned flags;
   union {
      uint32_t imm;
      physreg_t reg;
      unsigned const_num;
   };
};

struct copy_entry {
   physreg_t dst;
   unsigned flags;
   bool done;

   struct copy_src src;
};

static unsigned
copy_entry_size(const struct copy_entry *entry)
{
   return (entry->flags & IR3_REG_HALF) ? 1 : 2;
}

static struct copy_src
get_copy_src(const struct ir3_register *reg, unsigned offset)
{
   if (reg->flags & IR3_REG_IMMED) {
      return (struct copy_src){
         .flags = IR3_REG_IMMED,
         .imm = reg->uim_val,
      };
   } else if (reg->flags & IR3_REG_CONST) {
      return (struct copy_src){
         .flags = IR3_REG_CONST,
         .const_num = reg->num,
      };
   } else {
      return (struct copy_src){
         .flags = 0,
         .reg = ra_reg_get_physreg(reg) + offset,
      };
   }
}

static void
do_xor(struct ir3_builder *b, unsigned dst_num, unsigned src1_num,
       unsigned src2_num, unsigned flags)
{
   struct ir3_instruction *xor = ir3_build_instr(b, OPC_XOR_B, 1, 2);
   ir3_dst_create(xor, dst_num, flags);
   ir3_src_create(xor, src1_num, flags);
   ir3_src_create(xor, src2_num, flags);
}

static type_t
get_copy_type(unsigned flags)
{
   return (flags & IR3_REG_HALF) ? TYPE_U16 : TYPE_U32;
}

static void
do_swz(struct ir3_builder *b, unsigned dst1_num, unsigned dst2_num,
       unsigned src1_num, unsigned src2_num, unsigned flags)
{
   struct ir3_instruction *swz = ir3_build_instr(b, OPC_SWZ, 2, 2);
   ir3_dst_create(swz, dst1_num, flags);
   ir3_dst_create(swz, dst2_num, flags);
   ir3_src_create(swz, src1_num, flags);
   ir3_src_create(swz, src2_num, flags);
   type_t type = get_copy_type(flags);
   swz->cat1.dst_type = type;
   swz->cat1.src_type = type;
   swz->repeat = 1;
}

static void
do_gat(struct ir3_builder *b, unsigned dst_num, unsigned src1_num,
       unsigned src2_num, unsigned src3_num, unsigned src4_num, unsigned flags)
{
   struct ir3_instruction *gat = ir3_build_instr(b, OPC_GAT, 1, 4);
   ir3_dst_create(gat, dst_num, flags)->wrmask = 0xf;
   ir3_src_create(gat, src1_num, flags);
   ir3_src_create(gat, src2_num, flags);
   ir3_src_create(gat, src3_num, flags);
   ir3_src_create(gat, src4_num, flags);
   type_t type = get_copy_type(flags);
   gat->cat1.src_type = type;
   gat->cat1.dst_type = type;
   gat->repeat = 3;
}

static void
do_sct(struct ir3_builder *b, unsigned dst1_num, unsigned dst2_num, unsigned
      dst3_num, unsigned dst4_num, unsigned src_num, unsigned flags)
{
   struct ir3_instruction *sct = ir3_build_instr(b, OPC_SCT, 4, 1);
   ir3_dst_create(sct, dst1_num, flags);
   ir3_dst_create(sct, dst2_num, flags);
   ir3_dst_create(sct, dst3_num, flags);
   ir3_dst_create(sct, dst4_num, flags);
   ir3_src_create(sct, src_num, flags)->wrmask = 0xf;
   type_t type = get_copy_type(flags);
   sct->cat1.src_type = type;
   sct->cat1.dst_type = type;
   sct->repeat = 3;
}

static void
do_swap(struct ir3_compiler *compiler, struct ir3_builder *b,
        const struct copy_entry *entry)
{
   assert(!entry->src.flags);

   if (entry->flags & IR3_REG_HALF) {
      const unsigned half_size =
         (entry->flags & IR3_REG_SHARED) ? RA_SHARED_HALF_SIZE : RA_HALF_SIZE;

      /* We currently make sure to never emit parallel copies where the
       * source/destination is a half-reg above the range accessable to half
       * registers. However, when a full-reg source overlaps a half-reg
       * destination or vice versa, it can be very, very complicated to come
       * up with a series of "legal" swaps and copies to resolve the
       * parallel copy. So here we provide a fallback to implement the
       * "illegal" swap instead. This may also be useful for implementing
       * "spilling" half-regs to the inaccessable space.
       */
      if (entry->src.reg >= half_size) {
         /* Choose a temporary that doesn't overlap src or dst */
         physreg_t tmp = entry->dst < 2 ? 2 : 0;

         /* Swap src and the temporary */
         do_swap(compiler, b,
                 &(struct copy_entry){
                    .src = {.reg = entry->src.reg & ~1u},
                    .dst = tmp,
                    .flags = entry->flags & ~IR3_REG_HALF,
                 });

         /* If src and dst are within the same full register, then swapping src
          * with tmp above will also move dst to tmp. Account for that here.
          */
         unsigned dst =
            (entry->src.reg & ~1u) == (entry->dst & ~1u) ?
            tmp + (entry->dst & 1u) : entry->dst;

         /* Do the original swap with src replaced with tmp */
         do_swap(compiler, b,
                 &(struct copy_entry){
                    .src = {.reg = tmp + (entry->src.reg & 1)},
                    .dst = dst,
                    .flags = entry->flags,
                 });

         /* Swap src and the temporary back */
         do_swap(compiler, b,
                 &(struct copy_entry){
                    .src = {.reg = entry->src.reg & ~1u},
                    .dst = tmp,
                    .flags = entry->flags & ~IR3_REG_HALF,
                 });
         return;
      }

      /* If dst is not addressable, we only need to swap the arguments and
       * let the case above handle it.
       */
      if (entry->dst >= half_size) {
         do_swap(compiler, b,
                 &(struct copy_entry){
                    .src = {.reg = entry->dst},
                    .dst = entry->src.reg,
                    .flags = entry->flags,
                 });
         return;
      }
   }

   unsigned src_num = ra_physreg_to_num(entry->src.reg, entry->flags);
   unsigned dst_num = ra_physreg_to_num(entry->dst, entry->flags);

   /* a5xx+ is known to support swz, which enables us to swap two registers
    * in-place. If unsupported we emulate it using the xor trick.
    */
   if (!compiler->has_multi_mov) {
      do_xor(b, dst_num, dst_num, src_num, entry->flags);
      do_xor(b, src_num, src_num, dst_num, entry->flags);
      do_xor(b, dst_num, dst_num, src_num, entry->flags);
   } else {
      do_swz(b, dst_num, src_num, src_num, dst_num, entry->flags);
   }
}

static struct ir3_instruction *
do_copy(struct ir3_compiler *compiler, struct ir3_builder *b,
        const struct copy_entry *entry)
{
   if (entry->flags & IR3_REG_HALF) {
      /* We never generate copies outside of the range of half registers. */
      ASSERTED const unsigned half_size =
         (entry->flags & IR3_REG_SHARED) ? RA_SHARED_HALF_SIZE : RA_HALF_SIZE;
      assert(entry->dst < half_size);
      assert(entry->src.flags || entry->src.reg < half_size);
   }

   unsigned src_num = ra_physreg_to_num(entry->src.reg, entry->flags);
   unsigned dst_num = ra_physreg_to_num(entry->dst, entry->flags);

   struct ir3_instruction *mov = ir3_build_instr(b, OPC_MOV, 1, 1);
   ir3_dst_create(mov, dst_num, entry->flags);
   if (entry->src.flags & (IR3_REG_IMMED | IR3_REG_CONST))
      ir3_src_create(mov, INVALID_REG, (entry->flags & IR3_REG_HALF) | entry->src.flags);
   else
      ir3_src_create(mov, src_num, entry->flags);
   type_t type = get_copy_type(entry->flags);
   mov->cat1.dst_type = type;
   mov->cat1.src_type = type;
   if (entry->src.flags & IR3_REG_IMMED)
      mov->srcs[0]->uim_val = entry->src.imm;
   else if (entry->src.flags & IR3_REG_CONST)
      mov->srcs[0]->num = entry->src.const_num;
   return mov;
}

struct copy_ctx {
   /* For each physreg, the number of pending copy entries that use it as a
    * source. Once this drops to zero, then the physreg is unblocked and can
    * be moved to.
    */
   unsigned physreg_use_count[RA_MAX_FILE_SIZE];

   /* For each physreg, the pending copy_entry that uses it as a dest. */
   struct copy_entry *physreg_dst[RA_MAX_FILE_SIZE];

   struct copy_entry entries[RA_MAX_FILE_SIZE];
   unsigned entry_count;

   struct ir3_compiler *compiler;
};

static bool
entry_blocked(struct copy_entry *entry, struct copy_ctx *ctx)
{
   for (unsigned i = 0; i < copy_entry_size(entry); i++) {
      if (ctx->physreg_use_count[entry->dst + i] != 0)
         return true;
   }

   return false;
}

static unsigned
num_uses(struct copy_entry **entries, unsigned nentries, physreg_t reg)
{
   unsigned uses = 0;

   for (unsigned i = 0; i < nentries; i++) {
      struct copy_entry *entry = entries[i];

      for (unsigned j = 0; j < copy_entry_size(entry); j++) {
         if (entry->src.reg + j == reg) {
            uses++;
            break;
         }
      }
   }

   return uses;
}

/* Are these entries blocked when executed in parallel? That is, entries are not
 * considered blocked if they are only blocked by other entries in the given
 * list, only if they are blocked by entries not in the list.
 */
static bool
entries_blocked(struct copy_ctx *ctx, struct copy_entry **entries,
                unsigned nentries)
{
   for (unsigned i = 0; i < nentries; i++) {
      struct copy_entry *entry = entries[i];

      for (unsigned j = 0; j < copy_entry_size(entry); j++) {
         physreg_t dst = entry->dst + j;
         unsigned all_uses = ctx->physreg_use_count[dst];

         if (all_uses) {
            unsigned this_uses = num_uses(entries, nentries, dst);
            assert(this_uses <= all_uses);

            unsigned external_uses = all_uses - this_uses;

            if (external_uses) {
               return true;
            }
         }
      }
   }

   return false;
}

static void
mark_done(struct copy_entry *entry, struct copy_ctx *ctx)
{
   for (unsigned j = 0; j < copy_entry_size(entry); j++) {
      if (!entry->src.flags)
         ctx->physreg_use_count[entry->src.reg + j]--;
      ctx->physreg_dst[entry->dst + j] = NULL;
   }

   entry->done = true;
}

static void
mark_all_done(struct copy_ctx *ctx, struct copy_entry **entries,
              unsigned nentries)
{
   for (unsigned i = 0; i < nentries; i++) {
      mark_done(entries[i], ctx);
   }
}

static void
gat_copies(struct copy_ctx *ctx, struct ir3_builder *b,
           struct copy_entry **entries)
{
   unsigned flags = entries[0]->flags;
   do_gat(b, ra_physreg_to_num(entries[0]->dst, flags),
          ra_physreg_to_num(entries[0]->src.reg, flags),
          ra_physreg_to_num(entries[1]->src.reg, flags),
          ra_physreg_to_num(entries[2]->src.reg, flags),
          ra_physreg_to_num(entries[3]->src.reg, flags), flags);
   mark_all_done(ctx, entries, 4);
}

static void
sct_copies(struct copy_ctx *ctx, struct ir3_builder *b,
           struct copy_entry **entries)
{
   unsigned flags = entries[0]->flags;
   do_sct(b, ra_physreg_to_num(entries[0]->dst, flags),
          ra_physreg_to_num(entries[1]->dst, flags),
          ra_physreg_to_num(entries[2]->dst, flags),
          ra_physreg_to_num(entries[3]->dst, flags),
          ra_physreg_to_num(entries[0]->src.reg, flags), flags);
   mark_all_done(ctx, entries, 4);
}

static bool
gat_sct_compatible(struct copy_entry *prev_entry, struct copy_entry *entry,
                   bool gat)
{
   assert(!prev_entry->src.flags && !entry->src.flags);

   if (prev_entry->flags != entry->flags) {
      return false;
   }

   if (gat) {
      return entry->dst == prev_entry->dst + copy_entry_size(prev_entry);
   } else {
      return entry->src.reg ==
             prev_entry->src.reg + copy_entry_size(prev_entry);
   }
}

static int
cmp_multimov_common(const struct copy_entry *cp1, const struct copy_entry *cp2)
{
   /* Sort done copies last so we can stop processing once we encounter one. */
   if (cp1->done != cp2->done) {
      return cp1->done - cp2->done;
   }

   /* gat/sct/swz don't support const/imm so sort those last so we can stop
    * processing copies once we encounter one.
    */
   return !!cp1->src.flags - !!cp2->src.flags;
}

static int
cmp_gat(const void *ptr1, const void *ptr2)
{
   const struct copy_entry *cp1 = ptr1;
   const struct copy_entry *cp2 = ptr2;

   int cmp = cmp_multimov_common(cp1, cp2);
   if (cmp) {
      return cmp;
   }

   /* Sort by increasing dst reg. */
   return cp1->dst - cp2->dst;
}

static int
cmp_sct(const void *ptr1, const void *ptr2)
{
   const struct copy_entry *cp1 = ptr1;
   const struct copy_entry *cp2 = ptr2;

   int cmp = cmp_multimov_common(cp1, cp2);
   if (cmp) {
      return cmp;
   }

   /* Sort by increasing src reg. */
   return cp1->src.reg - cp2->src.reg;
}

static bool
try_gat_or_sct_copies(struct copy_ctx *ctx, struct ir3_builder *b, bool gat)
{
   if (!ctx->compiler->has_multi_mov) {
      return false;
   }

   qsort(ctx->entries, ctx->entry_count, sizeof(*ctx->entries),
         gat ? cmp_gat : cmp_sct);

   struct copy_entry *entries[4];
   unsigned n = 0;
   bool progress = false;

   for (unsigned i = 0; i < ctx->entry_count; i++) {
      struct copy_entry *entry = &ctx->entries[i];

      /* Done entries and const/imm entries are sorted last so we can stop once
       * we encounter one.
       */
      if (entry->done || entry->src.flags) {
         break;
      }

      if (n > 0 && !gat_sct_compatible(entries[n - 1], entry, gat)) {
         /* Drop all previous entries since they can never be part of a gat/sct
          * again.
          */
         n = 0;
      }

      entries[n++] = entry;

      if (n == 4) {
         if (entries_blocked(ctx, entries, 4)) {
            /* Drop only the first entry; the rest may still be part of a
             * gat/sct with later entries.
             */
            n--;
            memmove(entries, entries + 1, n * sizeof(entries[0]));
         } else {
            if (gat) {
               gat_copies(ctx, b, entries);
            } else {
               sct_copies(ctx, b, entries);
            }

            progress = true;
            n = 0;
         }
      }
   }

   return progress;
}

static bool
try_gat_copies(struct copy_ctx *ctx, struct ir3_builder *b)
{
   return try_gat_or_sct_copies(ctx, b, true);
}

static bool
try_sct_copies(struct copy_ctx *ctx, struct ir3_builder *b)
{
   return try_gat_or_sct_copies(ctx, b, false);
}

static void
swz_copies(struct copy_ctx *ctx, struct ir3_builder *b,
           struct copy_entry **entries)
{
   unsigned flags = entries[0]->flags;
   do_swz(b, ra_physreg_to_num(entries[0]->dst, flags),
          ra_physreg_to_num(entries[1]->dst, flags),
          ra_physreg_to_num(entries[0]->src.reg, flags),
          ra_physreg_to_num(entries[1]->src.reg, flags), flags);
   mark_all_done(ctx, entries, 2);
}

static int
cmp_swz(const void *ptr1, const void *ptr2)
{
   const struct copy_entry *cp1 = ptr1;
   const struct copy_entry *cp2 = ptr2;

   int cmp = cmp_multimov_common(cp1, cp2);
   if (cmp) {
      return cmp;
   }

   /* Sort by flags (halfness) so that we can stop processing once we encounter
    * incompatible copies.
    */
   return cp1->flags - cp2->flags;
}

static bool
try_swz_copies(struct copy_ctx *ctx, struct ir3_builder *b)
{
   if (!ctx->compiler->has_multi_mov) {
      return false;
   }

   qsort(ctx->entries, ctx->entry_count, sizeof(*ctx->entries), cmp_swz);

   bool progress = false;

   for (unsigned i = 0; i < ctx->entry_count; i++) {
      struct copy_entry *entries[2] = {&ctx->entries[i], NULL};

      /* Done entries and const/imm entries are sorted last so we can stop once
       * we encounter one.
       */
      if (entries[0]->done || entries[0]->src.flags) {
         break;
      }

      for (unsigned j = i + 1; j < ctx->entry_count; j++) {
         entries[1] = &ctx->entries[j];

         if (entries[1]->done || entries[1]->src.flags ||
             entries[0]->flags != entries[1]->flags) {
            break;
         }

         if (!entries_blocked(ctx, entries, 2)) {
            swz_copies(ctx, b, entries);
            progress = true;
            break;
         }
      }
   }

   return progress;
}

static unsigned
get_copy_src_reg_num(const struct copy_entry *entry)
{
   assert(!(entry->src.flags & IR3_REG_IMMED));

   if (entry->src.flags & IR3_REG_CONST) {
      return entry->src.const_num;
   }

   return ra_physreg_to_num(entry->src.reg, entry->src.flags);
}

static void
mov_copies(struct copy_ctx *ctx, struct ir3_builder *b,
           struct copy_entry **entries, unsigned nentries)
{
   assert(nentries >= 1 && nentries <= 4);

   struct ir3_instruction *movs[4];

   for (unsigned i = 0; i < nentries; i++) {
      assert(!entry_blocked(entries[i], ctx));
      movs[i] = do_copy(ctx->compiler, b, entries[i]);
   }

   ir3_instr_create_rpt(movs, nentries);
   mark_all_done(ctx, entries, nentries);
}

static int
cmp_mov(const void *ptr1, const void *ptr2)
{
   const struct copy_entry *cp1 = ptr1;
   const struct copy_entry *cp2 = ptr2;

   /* Sort done copies last so we can stop processing once we encounter one. */
   if (cp1->done != cp2->done) {
      return cp1->done - cp2->done;
   }

   /* Sort by increasing dst reg. */
   return cp1->dst - cp2->dst;
}

static bool
try_mov_copies(struct copy_ctx *ctx, struct ir3_builder *b)
{
   qsort(ctx->entries, ctx->entry_count, sizeof(*ctx->entries), cmp_mov);

   bool progress = false;
   struct copy_entry *entries[4];
   unsigned n = 0;
   bool needs_r = false;

   for (unsigned i = 0; i < ctx->entry_count; i++) {
      struct copy_entry *entry = &ctx->entries[i];

      /* Done entries are sorted last so we can stop once we encounter one. */
      if (entry->done) {
         break;
      }

      if (entry_blocked(entry, ctx)) {
         if (n > 0) {
            mov_copies(ctx, b, entries, n);
            n = 0;
            progress = true;
         }

         continue;
      }

      if (n > 0) {
         struct copy_entry *first = entries[0];
         bool can_rpt = entry->flags == first->flags &&
                        entry->src.flags == first->src.flags &&
                        entry->dst == first->dst + copy_entry_size(first) * n;

         if (can_rpt) {
            if (first->src.flags & IR3_REG_IMMED) {
               can_rpt &= entry->src.imm == first->src.imm;
            } else {
               unsigned first_reg = get_copy_src_reg_num(first);
               unsigned entry_reg = get_copy_src_reg_num(entry);
               bool equal = entry_reg == first_reg;
               bool rpted = entry_reg == first_reg + n;

               if (!equal && !rpted) {
                  can_rpt = false;
               } else if (n == 1) {
                  needs_r = rpted;
               } else if (rpted != needs_r) {
                  can_rpt = false;
               }
            }
         }

         if (!can_rpt) {
            mov_copies(ctx, b, entries, n);
            n = 0;
            progress = true;
         }
      }

      entries[n++] = entry;

      if (n == 4) {
         mov_copies(ctx, b, entries, 4);
         n = 0;
         progress = true;
      }
   }

   if (n > 0) {
      mov_copies(ctx, b, entries, n);
      progress = true;
   }

   return progress;
}

static int
cmp_resolve_cycles(const void *ptr1, const void *ptr2)
{
   const struct copy_entry *cp1 = ptr1;
   const struct copy_entry *cp2 = ptr2;

   /* Copies from const/imm cannot be part of a cycle but they can be blocked on
    * a register that is part of a cycle. This can happen with a copy to a half
    * register whose containing full register is part of a cycle. Handle these
    * copies last so that the cycle is resolved, and hence the entry unblocked,
    * once we handle them.
    */
   if (!cp1->src.flags != !cp2->src.flags) {
      return !cp2->src.flags - !cp1->src.flags;
   }

   /* Swapping half copies whose dst partially overlaps with an outstanding full
    * copy would require us to split that full copy. Prevent this by handling
    * half copies last.
    */
   return !!(cp1->flags & IR3_REG_HALF) - !!(cp2->flags & IR3_REG_HALF);
}

static void
_handle_copies(struct ir3_builder *b, struct copy_ctx *ctx)
{
   /* Set up the bookkeeping */
   memset(ctx->physreg_dst, 0, sizeof(ctx->physreg_dst));
   memset(ctx->physreg_use_count, 0, sizeof(ctx->physreg_use_count));

   for (unsigned i = 0; i < ctx->entry_count; i++) {
      struct copy_entry *entry = &ctx->entries[i];

      /* Filter-out self copies. */
      if (!entry->src.flags && entry->dst == entry->src.reg) {
         entry->done = true;
         continue;
      }

      for (unsigned j = 0; j < copy_entry_size(entry); j++) {
         if (!entry->src.flags)
            ctx->physreg_use_count[entry->src.reg + j]++;

         /* Copies should not have overlapping destinations. */
         assert(!ctx->physreg_dst[entry->dst + j]);
         ctx->physreg_dst[entry->dst + j] = entry;
      }
   }

   bool progress = true;
   while (progress) {
      progress = false;

      /* Step 1: resolve paths in the transfer graph. This means finding
       * copies whose destination aren't blocked by something else and then
       * emitting them, continuing this process until every copy is blocked
       * and there are only cycles left.
       *
       * We start by trying to lower copies to gat/sct as those will result in
       * the largest code size reduction and might be able to resolve cycles up
       * to length 4. Then swz for similar reasons and finally (potentially
       * repeated) mov.
       *
       * TODO: We should note that src is also available in dst to unblock
       * cycles that src is involved in.
       */

      progress |= try_gat_copies(ctx, b);
      if (progress) {
         continue;
      }

      progress |= try_sct_copies(ctx, b);
      if (progress) {
         continue;
      }

      progress |= try_swz_copies(ctx, b);
      if (progress) {
         continue;
      }

      progress |= try_mov_copies(ctx, b);
   }

   /* Step 2: resolve cycles through swapping.
    *
    * At this point, the transfer graph should consist of only cycles.
    * The reason is that, given any physreg n_1 that's the source of a
    * remaining entry, it has a destination n_2, which (because every
    * copy is blocked) is the source of some other copy whose destination
    * is n_3, and so we can follow the chain until we get a cycle. If we
    * reached some other node than n_1:
    *
    *  n_1 -> n_2 -> ... -> n_i
    *          ^             |
    *          |-------------|
    *
    *  then n_2 would be the destination of 2 copies, which is illegal
    *  (checked above in an assert). So n_1 must be part of a cycle:
    *
    *  n_1 -> n_2 -> ... -> n_i
    *  ^                     |
    *  |---------------------|
    *
    *  and this must be only cycle n_1 is involved in, because any other
    *  path starting from n_1 would also have to end in n_1, resulting in
    *  a node somewhere along the way being the destination of 2 copies
    *  when the 2 paths merge.
    *
    *  The way we resolve the cycle is through picking a copy (n_1, n_2)
    *  and swapping n_1 and n_2. This moves n_1 to n_2, so n_2 is taken
    *  out of the cycle:
    *
    *  n_1 -> ... -> n_i
    *  ^              |
    *  |--------------|
    *
    *  and we can keep repeating this until the cycle is empty.
    *
    *  Note that there may still be copies from const/imm that are not part of a
    *  cycle but are blocked by one. We simply handle those last after resolving
    *  cycles so that they are unblocked.
    */

   qsort(ctx->entries, ctx->entry_count, sizeof(ctx->entries[0]),
         cmp_resolve_cycles);

   for (unsigned i = 0; i < ctx->entry_count; i++) {
      struct copy_entry *entry = &ctx->entries[i];
      if (entry->done)
         continue;

      if (entry->src.flags) {
         assert(!entry_blocked(entry, ctx));
         do_copy(ctx->compiler, b, entry);
         mark_done(entry, ctx);
         continue;
      }

      /* catch trivial copies */
      if (entry->dst == entry->src.reg) {
         mark_done(entry, ctx);
         continue;
      }

      do_swap(ctx->compiler, b, entry);

      /* Update sources of blocking copies.
       *
       * Note: at this point, every blocking copy's source should be
       * contained within our destination.
       */
      for (unsigned j = 0; j < ctx->entry_count; j++) {
         struct copy_entry *blocking = &ctx->entries[j];
         if (blocking->done || blocking->src.flags)
            continue;
         if (blocking->src.reg >= entry->dst &&
             blocking->src.reg < entry->dst + copy_entry_size(entry)) {
            unsigned old_blocking_reg = blocking->src.reg;
            blocking->src.reg =
               entry->src.reg + (blocking->src.reg - entry->dst);

            /* Update use count of the old and new src. Note that this isn't
             * strictly necessary for the copy resolving algorithm but we need
             * it for the !entry_blocked() assert when handling imm/const
             * copies.
             */
            for (unsigned j = 0; j < copy_entry_size(blocking); j++) {
               ctx->physreg_use_count[old_blocking_reg + j]--;
               ctx->physreg_use_count[blocking->src.reg + j]++;
            }
         }
      }

      mark_done(entry, ctx);
   }
}

static void
handle_copies(struct ir3_shader_variant *v, struct ir3_cursor cursor,
              struct copy_entry *entries, unsigned entry_count)
{
   struct copy_ctx ctx = {.compiler = v->compiler};
   struct ir3_builder b = ir3_builder_at(cursor);

   /* handle shared copies first */
   ctx.entry_count = 0;
   for (unsigned i = 0; i < entry_count; i++) {
      if (entries[i].flags & IR3_REG_SHARED)
         ctx.entries[ctx.entry_count++] = entries[i];
   }
   _handle_copies(&b, &ctx);

   if (v->mergedregs) {
      /* Half regs and full regs are in the same file, so handle everything
       * at once.
       */
      ctx.entry_count = 0;
      for (unsigned i = 0; i < entry_count; i++) {
         if (!(entries[i].flags & IR3_REG_SHARED))
            ctx.entries[ctx.entry_count++] = entries[i];
      }
      _handle_copies(&b, &ctx);
   } else {
      /* There may be both half copies and full copies, so we have to split
       * them up since they don't interfere.
       */
      ctx.entry_count = 0;
      for (unsigned i = 0; i < entry_count; i++) {
         if (entries[i].flags & IR3_REG_HALF)
            ctx.entries[ctx.entry_count++] = entries[i];
      }
      _handle_copies(&b, &ctx);

      ctx.entry_count = 0;
      for (unsigned i = 0; i < entry_count; i++) {
         if (!(entries[i].flags & (IR3_REG_HALF | IR3_REG_SHARED)))
            ctx.entries[ctx.entry_count++] = entries[i];
      }
      _handle_copies(&b, &ctx);
   }
}

void
ir3_lower_copies(struct ir3_shader_variant *v)
{
   DECLARE_ARRAY(struct copy_entry, copies);
   copies_count = copies_sz = 0;
   copies = NULL;

   foreach_block (block, &v->ir->block_list) {
      foreach_instr_safe (instr, &block->instr_list) {
         if (instr->opc == OPC_META_PARALLEL_COPY) {
            copies_count = 0;
            for (unsigned i = 0; i < instr->dsts_count; i++) {
               struct ir3_register *dst = instr->dsts[i];
               struct ir3_register *src = instr->srcs[i];
               unsigned flags = dst->flags & (IR3_REG_HALF | IR3_REG_SHARED);
               unsigned dst_physreg = ra_reg_get_physreg(dst);
               for (unsigned j = 0; j < reg_elems(dst); j++) {
                  array_insert(
                     NULL, copies,
                     (struct copy_entry){
                        .dst = dst_physreg + j * reg_elem_size(dst),
                        .src = get_copy_src(src, j * reg_elem_size(dst)),
                        .flags = flags,
                     });
               }
            }
            handle_copies(v, ir3_before_instr(instr), copies, copies_count);
            list_del(&instr->node);
         } else if (instr->opc == OPC_META_COLLECT) {
            copies_count = 0;
            struct ir3_register *dst = instr->dsts[0];
            unsigned flags = dst->flags & (IR3_REG_HALF | IR3_REG_SHARED);
            for (unsigned i = 0; i < instr->srcs_count; i++) {
               struct ir3_register *src = instr->srcs[i];
               if ((src->flags & (IR3_REG_CONST | IR3_REG_IMMED)) ||
                   src->num != INVALID_REG) {
                  array_insert(NULL, copies,
                               (struct copy_entry){
                                  .dst = ra_num_to_physreg(dst->num + i, flags),
                                  .src = get_copy_src(src, 0),
                                  .flags = flags,
                               });
               }
            }
            handle_copies(v, ir3_before_instr(instr), copies, copies_count);
            list_del(&instr->node);
         } else if (instr->opc == OPC_META_SPLIT) {
            copies_count = 0;
            struct ir3_register *dst = instr->dsts[0];
            struct ir3_register *src = instr->srcs[0];
            unsigned flags = src->flags & (IR3_REG_HALF | IR3_REG_SHARED);
            array_insert(NULL, copies,
                         (struct copy_entry){
                            .dst = ra_reg_get_physreg(dst),
                            .src = get_copy_src(
                               src, instr->split.off * reg_elem_size(dst)),
                            .flags = flags,
                         });
            handle_copies(v, ir3_before_instr(instr), copies, copies_count);
            list_del(&instr->node);
         } else if (instr->opc == OPC_META_PHI) {
            list_del(&instr->node);
         } else if (instr->opc == OPC_MOV) {
            /* There seems to be a HW bug where moves where the source is 16-bit
             * non-shared and the destination is 16-bit shared don't work when
             * only fibers 64-127 are active. We work around it by instead
             * generating a narrowing mov, which only works with even-numbered
             * registers (i.e. .x and .z), but for odd numbers we can swap the
             * components of the normal src and its even neighbor and then
             * unswap afterwords to make it work for everything.
             */
            if (IR3_QUIRK(v->compiler, QCTDD06363318_movs_half) &&
                (instr->dsts[0]->flags & IR3_REG_SHARED) &&
                (instr->dsts[0]->flags & IR3_REG_HALF) &&
                !(instr->srcs[0]->flags & (IR3_REG_SHARED | IR3_REG_IMMED |
                                           IR3_REG_CONST)) &&
                (instr->srcs[0]->flags & IR3_REG_HALF)) {
               unsigned src_num = instr->srcs[0]->num;
               unsigned dst_num = instr->dsts[0]->num;

               for (unsigned i = 0; i <= instr->repeat; i++,
                    src_num++, dst_num++) {
                  if (src_num & 1) {
                     assert(v->compiler->has_multi_mov);

                     for (unsigned i = 0; i < 2; i++) {
                        struct ir3_cursor cursor = i == 0
                                                      ? ir3_before_instr(instr)
                                                      : ir3_after_instr(instr);
                        struct ir3_builder b = ir3_builder_at(cursor);
                        do_swz(&b, src_num - 1, src_num, src_num, src_num - 1,
                               IR3_REG_HALF);
                     }
                  }

                  struct ir3_instruction *mov = ir3_instr_create_at(
                     ir3_before_instr(instr), OPC_MOV, 1, 1);

                  ir3_dst_create(mov, dst_num, instr->dsts[0]->flags);
                  ir3_src_create(mov, src_num / 2,
                                 instr->srcs[0]->flags & ~IR3_REG_HALF);

                  /* Float conversions are banned in this case in
                   * ir3_valid_flags(), so we only have to worry about normal
                   * non-converting moves.
                   */
                  assert(instr->cat1.src_type == TYPE_U16 ||
                         instr->cat1.src_type == TYPE_S16);
                  mov->cat1.src_type = TYPE_U32;
                  mov->cat1.dst_type = TYPE_U16;
               }

               list_del(&instr->node);
            }
         }
      }
   }

   ralloc_free(copies);
}
