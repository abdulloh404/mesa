/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Pure C11 LLVM Bitstream v2 writer and 20-byte 0x0B17C0DE wrapper
 * for Apple AIR 2.8 (macOS 26.0+).
 */

#ifndef KK_AIR_BITCODE_H
#define KK_AIR_BITCODE_H

#include "kk_air_types.h"

#define KK_AIR_MAX_BLOCK_DEPTH 16

struct kk_air_block_frame {
   uint32_t prev_abbrev_width;
   size_t   size_word_byte_offset;
};

struct kk_air_bitstream {
   uint8_t *data;
   size_t   size;
   size_t   capacity;

   uint64_t bit_buf;
   uint32_t bit_pos; /* 0..31 */
   uint32_t cur_abbrev_width;

   struct kk_air_block_frame stack[KK_AIR_MAX_BLOCK_DEPTH];
   uint32_t stack_depth;
   bool     oom;
};

void kk_air_bs_init(struct kk_air_bitstream *bs);
void kk_air_bs_finish(struct kk_air_bitstream *bs);

/* Low-level bit & VBR primitives */
void kk_air_bs_emit_bits(struct kk_air_bitstream *bs, uint64_t val, uint32_t num_bits);
void kk_air_bs_emit_vbr(struct kk_air_bitstream *bs, uint64_t val, uint32_t width);
void kk_air_bs_emit_signed_vbr(struct kk_air_bitstream *bs, int64_t val, uint32_t width);
void kk_air_bs_align32(struct kk_air_bitstream *bs);

/* Block management */
void kk_air_bs_enter_block(struct kk_air_bitstream *bs,
                           uint32_t block_id,
                           uint32_t new_abbrev_width);
void kk_air_bs_exit_block(struct kk_air_bitstream *bs);

/* Record emission */
void kk_air_bs_emit_record(struct kk_air_bitstream *bs,
                           uint32_t code,
                           const uint64_t *ops,
                           size_t num_ops);
void kk_air_bs_emit_record_str(struct kk_air_bitstream *bs,
                               uint32_t code,
                               const char *str);
void kk_air_bs_emit_record_id_str(struct kk_air_bitstream *bs,
                                  uint32_t code,
                                  uint64_t id,
                                  const char *str);
void kk_air_bs_emit_blob_record(struct kk_air_bitstream *bs,
                                uint32_t code,
                                const void *blob,
                                size_t blob_len);

/* Wrap raw BC\xc0\xde bitstream in 20-byte 0x0B17C0DE header + 16-byte padding */
uint8_t *kk_air_wrap_bitcode(const struct kk_air_bitstream *bs, size_t *out_mdsz);

#endif /* KK_AIR_BITCODE_H */
