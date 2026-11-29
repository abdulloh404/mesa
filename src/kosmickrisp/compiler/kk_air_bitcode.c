/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Pure C11 LLVM Bitstream v2 writer and 20-byte 0x0B17C0DE wrapper
 * for Apple AIR 2.8 (macOS 26.0+).
 */

#include "kk_air_bitcode.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

static bool
kk_air_bs_reserve(struct kk_air_bitstream *bs, size_t extra_bytes)
{
   if (bs->oom)
      return false;
   if (bs->size + extra_bytes <= bs->capacity)
      return true;
   size_t new_cap = bs->capacity ? bs->capacity * 2 : 4096;
   while (new_cap < bs->size + extra_bytes)
      new_cap *= 2;
   uint8_t *new_data = realloc(bs->data, new_cap);
   if (!new_data) {
      bs->oom = true;
      return false;
   }
   bs->data = new_data;
   bs->capacity = new_cap;
   return true;
}

static void
kk_air_bs_append_u32_le(struct kk_air_bitstream *bs, uint32_t word)
{
   if (!kk_air_bs_reserve(bs, 4))
      return;
   bs->data[bs->size + 0] = (uint8_t)(word & 0xFFu);
   bs->data[bs->size + 1] = (uint8_t)((word >> 8) & 0xFFu);
   bs->data[bs->size + 2] = (uint8_t)((word >> 16) & 0xFFu);
   bs->data[bs->size + 3] = (uint8_t)((word >> 24) & 0xFFu);
   bs->size += 4;
}

static void
kk_air_bs_patch_u32_le(struct kk_air_bitstream *bs, size_t offset, uint32_t word)
{
   if (bs->oom)
      return;
   assert(offset + 4 <= bs->size);
   bs->data[offset + 0] = (uint8_t)(word & 0xFFu);
   bs->data[offset + 1] = (uint8_t)((word >> 8) & 0xFFu);
   bs->data[offset + 2] = (uint8_t)((word >> 16) & 0xFFu);
   bs->data[offset + 3] = (uint8_t)((word >> 24) & 0xFFu);
}

void
kk_air_bs_init(struct kk_air_bitstream *bs)
{
   memset(bs, 0, sizeof(*bs));
   bs->cur_abbrev_width = 2; /* LLVM bitstream root width is always 2 */

   /* Magic 4 bytes: 'B', 'C', 0xC0, 0xDE */
   if (!kk_air_bs_reserve(bs, 4))
      return;
   bs->data[0] = 'B';
   bs->data[1] = 'C';
   bs->data[2] = 0xC0;
   bs->data[3] = 0xDE;
   bs->size = 4;
}

void
kk_air_bs_finish(struct kk_air_bitstream *bs)
{
   if (bs->oom)
      return;
   kk_air_bs_align32(bs);
}

void
kk_air_bs_emit_bits(struct kk_air_bitstream *bs, uint64_t val, uint32_t num_bits)
{
   assert(num_bits <= 64);
   while (num_bits > 0) {
      uint32_t bits_to_write = 32 - bs->bit_pos;
      if (bits_to_write > num_bits)
         bits_to_write = num_bits;

      uint64_t mask = (bits_to_write == 64) ? ~0ULL : ((1ULL << bits_to_write) - 1ULL);
      bs->bit_buf |= (val & mask) << bs->bit_pos;
      bs->bit_pos += bits_to_write;

      val >>= bits_to_write;
      num_bits -= bits_to_write;

      if (bs->bit_pos == 32) {
         kk_air_bs_append_u32_le(bs, (uint32_t)bs->bit_buf);
         bs->bit_buf = 0;
         bs->bit_pos = 0;
      }
   }
}

void
kk_air_bs_emit_vbr(struct kk_air_bitstream *bs, uint64_t val, uint32_t width)
{
   assert(width >= 2 && width <= 32);
   uint64_t chunk_mask = (1ULL << (width - 1)) - 1ULL;
   uint64_t cont_bit = 1ULL << (width - 1);

   while (val > chunk_mask) {
      kk_air_bs_emit_bits(bs, (val & chunk_mask) | cont_bit, width);
      val >>= (width - 1);
   }
   kk_air_bs_emit_bits(bs, val & chunk_mask, width);
}

void
kk_air_bs_emit_signed_vbr(struct kk_air_bitstream *bs, int64_t val, uint32_t width)
{
   /* ZigZag encoding: positive val -> val << 1; negative val -> ((-val) << 1) | 1 */
   uint64_t uval;
   if (val >= 0) {
      uval = ((uint64_t)val) << 1;
   } else {
      uval = ((0ULL - (uint64_t)val) << 1) | 1ULL;
   }
   kk_air_bs_emit_vbr(bs, uval, width);
}

void
kk_air_bs_align32(struct kk_air_bitstream *bs)
{
   if (bs->bit_pos > 0) {
      kk_air_bs_append_u32_le(bs, (uint32_t)bs->bit_buf);
      bs->bit_buf = 0;
      bs->bit_pos = 0;
   }
}

void
kk_air_bs_enter_block(struct kk_air_bitstream *bs,
                      uint32_t block_id,
                      uint32_t new_abbrev_width)
{
   assert(bs->stack_depth < KK_AIR_MAX_BLOCK_DEPTH);

   /* 1. Emit fixed abbrev: ENTER_SUBBLOCK (1) */
   kk_air_bs_emit_bits(bs, KK_LLVM_ENTER_SUBBLOCK, bs->cur_abbrev_width);

   /* 2. Emit block ID as VBR(8) */
   kk_air_bs_emit_vbr(bs, block_id, 8);

   /* 3. Emit new abbrev width as VBR(4) */
   kk_air_bs_emit_vbr(bs, new_abbrev_width, 4);

   /* 4. Align bitstream to 32-bit word boundary */
   kk_air_bs_align32(bs);

   /* 5. Reserve 32-bit slot for block word length */
   size_t size_offset = bs->size;
   kk_air_bs_append_u32_le(bs, 0);

   /* 6. Push to stack */
   struct kk_air_block_frame *frame = &bs->stack[bs->stack_depth++];
   frame->prev_abbrev_width = bs->cur_abbrev_width;
   frame->size_word_byte_offset = size_offset;

   bs->cur_abbrev_width = new_abbrev_width;
}

void
kk_air_bs_exit_block(struct kk_air_bitstream *bs)
{
   assert(bs->stack_depth > 0);

   /* 1. Emit END_BLOCK (0) */
   kk_air_bs_emit_bits(bs, KK_LLVM_END_BLOCK, bs->cur_abbrev_width);

   /* 2. Align to 32-bit boundary */
   kk_air_bs_align32(bs);

   /* 3. Pop stack frame */
   struct kk_air_block_frame *frame = &bs->stack[--bs->stack_depth];
   bs->cur_abbrev_width = frame->prev_abbrev_width;

   /* 4. Patch the 32-bit block word length: words following the header word */
   size_t body_bytes = bs->size - (frame->size_word_byte_offset + 4);
   assert((body_bytes % 4) == 0);
   uint32_t body_words = (uint32_t)(body_bytes / 4);
   kk_air_bs_patch_u32_le(bs, frame->size_word_byte_offset, body_words);
}

void
kk_air_bs_emit_record(struct kk_air_bitstream *bs,
                      uint32_t code,
                      const uint64_t *ops,
                      size_t num_ops)
{
   /* Unabbreviated record: code 3 in current abbrev width */
   kk_air_bs_emit_bits(bs, KK_LLVM_UNABBREV_RECORD, bs->cur_abbrev_width);
   kk_air_bs_emit_vbr(bs, code, 6);
   kk_air_bs_emit_vbr(bs, num_ops, 6);
   for (size_t i = 0; i < num_ops; ++i) {
      kk_air_bs_emit_vbr(bs, ops[i], 6);
   }
}

void
kk_air_bs_emit_record_str(struct kk_air_bitstream *bs,
                          uint32_t code,
                          const char *str)
{
   size_t len = strlen(str);
   uint64_t *ops = malloc((len ? len : 1) * sizeof(uint64_t));
   if (!ops) {
      bs->oom = true;
      return;
   }
   for (size_t i = 0; i < len; ++i)
      ops[i] = (uint8_t)str[i];
   kk_air_bs_emit_record(bs, code, ops, len);
   free(ops);
}

void
kk_air_bs_emit_record_id_str(struct kk_air_bitstream *bs,
                             uint32_t code,
                             uint64_t id,
                             const char *str)
{
   size_t len = strlen(str);
   uint64_t *ops = malloc((len + 1) * sizeof(uint64_t));
   if (!ops) {
      bs->oom = true;
      return;
   }
   ops[0] = id;
   for (size_t i = 0; i < len; ++i)
      ops[i + 1] = (uint8_t)str[i];
   kk_air_bs_emit_record(bs, code, ops, len + 1);
   free(ops);
}

void
kk_air_bs_emit_blob_record(struct kk_air_bitstream *bs,
                           uint32_t code,
                           const void *blob,
                           size_t blob_len)
{
   /* Emit custom define abbrev: [code (literal), blob] */
   kk_air_bs_emit_bits(bs, KK_LLVM_DEFINE_ABBREV, bs->cur_abbrev_width);
   kk_air_bs_emit_vbr(bs, 2, 5); /* 2 operands */

   /* Op 0: Literal (is_payload=0, value=code) */
   kk_air_bs_emit_bits(bs, 1, 1); /* literal */
   kk_air_bs_emit_vbr(bs, code, 8);

   /* Op 1: Blob */
   kk_air_bs_emit_bits(bs, 0, 1);
   kk_air_bs_emit_bits(bs, 5, 3); /* 5 = Blob */

   /* Now emit the record using abbrev ID 4 (FIRST_APP_ABBREV) */
   kk_air_bs_emit_bits(bs, KK_LLVM_FIRST_APP_ABBREV, bs->cur_abbrev_width);
   kk_air_bs_emit_vbr(bs, blob_len, 6);
   kk_air_bs_align32(bs);

   if (!kk_air_bs_reserve(bs, blob_len))
      return;
   memcpy(bs->data + bs->size, blob, blob_len);
   bs->size += blob_len;

   /* 32-bit align blob contents in the stream */
   size_t rem = blob_len % 4;
   if (rem != 0) {
      size_t pad = 4 - rem;
      if (!kk_air_bs_reserve(bs, pad))
         return;
      memset(bs->data + bs->size, 0, pad);
      bs->size += pad;
   }
}

uint8_t *
kk_air_wrap_bitcode(const struct kk_air_bitstream *bs, size_t *out_mdsz)
{
   if (bs->oom || !bs->data) {
      *out_mdsz = 0;
      return NULL;
   }
   size_t bc_size = bs->size;
   size_t total_size = KK_AIR_BC_WRAPPER_SIZE + bc_size + 16;
   uint8_t *wrapped = calloc(1, total_size);
   if (!wrapped) {
      *out_mdsz = 0;
      return NULL;
   }

   /* 20-byte wrapper header:
    * 0..3:   0x0B17C0DE (LE)
    * 4..7:   Version (0)
    * 8..11:  Offset to bitcode (20 = 0x14)
    * 12..15: Size of bitcode in bytes
    * 16..19: CPUType (0xFFFFFFFF = any)
    */
   uint32_t magic   = KK_AIR_BC_WRAPPER_MAGIC;
   uint32_t version = 0;
   uint32_t offset  = KK_AIR_BC_WRAPPER_SIZE;
   uint32_t bsize   = (uint32_t)bc_size;
   uint32_t cputype = KK_AIR_BC_CPU_TYPE_ANY;

   memcpy(wrapped + 0,  &magic,   4);
   memcpy(wrapped + 4,  &version, 4);
   memcpy(wrapped + 8,  &offset,  4);
   memcpy(wrapped + 12, &bsize,   4);
   memcpy(wrapped + 16, &cputype, 4);

   memcpy(wrapped + KK_AIR_BC_WRAPPER_SIZE, bs->data, bc_size);

   *out_mdsz = total_size;
   return wrapped;
}
