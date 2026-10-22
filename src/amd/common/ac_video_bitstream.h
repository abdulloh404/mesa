/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef AC_VIDEO_BITSTREAM_H
#define AC_VIDEO_BITSTREAM_H

#include "ac_cmdbuf.h"

struct ac_video_bitstream {
   bool emulation_prevention;
   uint32_t shifter;
   uint32_t bits_in_shifter;
   uint32_t num_zeros;
   uint32_t byte_index;
   uint32_t bits_output;
   uint32_t bits_size;
   uint8_t *buf;
   struct ac_cmdbuf *cs;
};

void ac_video_bs_reset(struct ac_video_bitstream *bs, uint8_t *out, struct ac_cmdbuf *cs);
void ac_video_bs_set_emulation_prevention(struct ac_video_bitstream *bs, bool set);
void ac_video_bs_byte_align(struct ac_video_bitstream *bs);
void ac_video_bs_flush_headers(struct ac_video_bitstream *bs);

void ac_video_bs_code_fixed_bits(struct ac_video_bitstream *bs, uint32_t value, uint32_t num_bits);
void ac_video_bs_code_ue(struct ac_video_bitstream *bs, uint32_t value);
void ac_video_bs_code_se(struct ac_video_bitstream *bs, int32_t value);
void ac_video_bs_code_uvlc(struct ac_video_bitstream *bs, uint32_t value);
void ac_video_bs_code_ns(struct ac_video_bitstream *bs, uint32_t value, uint32_t max);

#endif
