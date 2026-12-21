/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef PTX_H
#define PTX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "compiler/nir/nir_defines.h"

#ifdef __cplusplus
extern "C" {
#endif

enum ptx_fatbin_status {
   PTX_FATBIN_OK,
   PTX_FATBIN_NOT_FATBIN,
   PTX_FATBIN_NO_PTX,
   PTX_FATBIN_UNSUPPORTED_COMPRESSION,
   PTX_FATBIN_CORRUPT,
   PTX_FATBIN_OUT_OF_MEMORY,
};

enum ptx_fatbin_status ptx_fatbin_extract(const void *data, size_t size, char **out_text, size_t *out_len,
                                          uint32_t *out_sm);

const char *ptx_fatbin_status_string(enum ptx_fatbin_status status);

struct ptx_module;

struct ptx_param_info {
   const char *name;
   uint32_t offset, size, align;
};

struct ptx_module *ptx_module_parse(const char *text, size_t len);
void ptx_module_destroy(struct ptx_module *mod);
unsigned ptx_module_num_entries(const struct ptx_module *mod);
const char *ptx_module_entry_name(const struct ptx_module *mod, unsigned idx);
int ptx_module_find_entry(const struct ptx_module *mod, const char *name);
unsigned ptx_entry_num_params(const struct ptx_module *mod, unsigned entry);
const struct ptx_param_info *ptx_entry_param(const struct ptx_module *mod, unsigned entry, unsigned idx);
uint32_t ptx_entry_params_size(const struct ptx_module *mod, unsigned entry);
uint32_t ptx_entry_shared_size(const struct ptx_module *mod, unsigned entry);
bool ptx_entry_max_threads(const struct ptx_module *mod, unsigned entry, uint32_t out[3]);
size_t ptx_module_data_size(const struct ptx_module *mod);
void ptx_module_write_data(const struct ptx_module *mod, void *dst);

enum ptx_hw_feature {
   PTX_HW_DOT4_8BIT = 1u << 0,
   PTX_HW_DOT2_16BIT = 1u << 1,
   PTX_HW_PACKED_FP16 = 1u << 2,
   PTX_HW_FP8 = 1u << 3,
   PTX_HW_FLOAT_ATOMICS = 1u << 4,
   PTX_HW_FP8_DOT4 = 1u << 5,
   PTX_HW_F16_DOT2 = 1u << 6,
   /* 16x16x16 f16 and 16x16x32 fp8 subgroup cooperative matrices (nir_cmat_*). */
   PTX_HW_CMAT_F16 = 1u << 7,
   PTX_HW_CMAT_FP8 = 1u << 8,
};

/* How the driver's cooperative matrix lowering spreads a 16x16 matrix over the lanes of a
 * 32-wide subgroup. Known layouts enable building A/B operands and moving f32 accumulators
 * without a round trip through nir_cmat_load/store. */
enum ptx_cmat_lane_layout {
   PTX_CMAT_LANES_UNKNOWN,
   /* A/B: lane L holds row (or column) L & 15 and all 16 k elements; C/D: lane L holds
    * column L & 15 and rows 8 * (L >> 4) + i, 8 rows per lane. */
   PTX_CMAT_LANES_AMD_GFX11,
   /* A/B: lane L holds row (or column) L & 15 and k = 8 * (L >> 4) + 0..7; C/D as GFX11. */
   PTX_CMAT_LANES_AMD_GFX12,
};

struct ptx_to_nir_options {
   uint32_t hw_features;
   unsigned subgroup_size;
   unsigned block_threads;
   /* Shared memory requested at launch, placed after the kernel's static allocation. */
   unsigned dynamic_shared_bytes;
   /* Available workgroup shared memory; bounds the mma operand staging buffers. */
   unsigned max_shared_bytes;
   enum ptx_cmat_lane_layout cmat_lane_layout;
   /* Optional hardware byte permute: the result byte i is byte sel[i] of the 8 bytes of {hi, lo}. */
   nir_def *(*byte_perm)(nir_builder *b, nir_def *hi, nir_def *lo, nir_def *sel);
   /* Stop after instruction emission to only check that the entry is supported. */
   bool probe;
};

enum ptx_debug_flags {
   PTX_DEBUG_PTX = 1 << 0,
   PTX_DEBUG_NIR = 1 << 1,
   PTX_DEBUG_DUMP = 1 << 2,
   PTX_DEBUG_SATFINITE = 1 << 3,
};

uint64_t ptx_debug_flags(void);

uint32_t ptx_hw_features_from_string(const char *str);
const char *ptx_hw_feature_names(void);

nir_shader *ptx_to_nir(const struct ptx_module *mod, const char *entry_point_name,
                       const struct ptx_to_nir_options *options, const nir_shader_compiler_options *nir_options);

#ifdef __cplusplus
}
#endif

#endif
