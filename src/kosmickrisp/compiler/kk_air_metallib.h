/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Pure C11 macOS 26.0+ MTLB v2.8 (.metallib) container writer.
 */

#ifndef KK_AIR_METALLIB_H
#define KK_AIR_METALLIB_H

#include "kk_air_bitcode.h"

#define KK_AIR_LAYR_RENDER_TARGET 0x21u

/*
 * Packages a finished kk_air_bitstream into a complete macOS 26.0+ MTLB v2.8
 * .metallib binary image ready for [MTLDevice newLibraryWithData:error:].
 *
 * Caller owns the returned heap buffer (free with free()).
 */
uint8_t *kk_air_build_metallib(const struct kk_air_bitstream *bs,
                               const char *entry_name,
                               enum kk_air_shader_stage stage,
                               size_t *out_metallib_size);

/* Extended container writer: layr_flags != 0 appends Apple's 1-byte LAYR tag
 * (0x21 for vertex shaders writing [[render_target_array_index]]). */
uint8_t *kk_air_build_metallib_ex(const struct kk_air_bitstream *bs,
                                  const char *entry_name,
                                  enum kk_air_shader_stage stage,
                                  uint8_t layr_flags,
                                  size_t *out_metallib_size);

#endif /* KK_AIR_METALLIB_H */
