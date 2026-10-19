/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_ELF_PIPELINE_LAYOUT_H
#define RADV_ELF_PIPELINE_LAYOUT_H

#include "radv_constants.h"

#include "compiler/shader_enums.h"

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>

struct radv_graphics_state_key;

#define RADV_ELF_USER_DATA_COUNT                   32
#define RADV_ELF_CS_USER_SGPRS                     16
#define RADV_ELF_GFX_USER_SGPRS                    32
#define RADV_ELF_MAX_SPILL_ENTRIES                 160
#define RADV_ELF_USER_DATA_INVALID                 UINT16_MAX
#define RADV_ELF_NO_SPILL                          UINT16_MAX
#define RADV_ELF_MAX_BINDINGS                      64
#define RADV_ELF_COMBINED_IMAGE_SAMPLER_SIZE       48
#define RADV_ELF_DYNAMIC_DESC_DWORDS               4
/* Combined image+sampler is 32-byte image + 16-byte sampler. */
#define RADV_ELF_DESCRIPTOR_BINDING_ALIGN          8
#define RADV_ELF_MAX_STATIC_BINDINGS               128

#define RADV_ELF_GLOBAL_TABLE_SLOTS                13
#define RADV_ELF_SRD_DWORDS                        4
#define RADV_ELF_GLOBAL_TABLE_GFX_SCRATCH_SLOT     0
#define RADV_ELF_GLOBAL_TABLE_COMPUTE_SCRATCH_SLOT 1
#define RADV_ELF_GLOBAL_TABLE_VERTEX_ATTR_SLOT     11
#define RADV_ELF_GLOBAL_TABLE_SAMPLE_POS_SLOT      12
#define RADV_ELF_GLOBAL_TABLE_SIZE                 (RADV_ELF_GLOBAL_TABLE_SLOTS * RADV_ELF_SRD_DWORDS * 4)
#define RADV_ELF_SAMPLE_POS_ENTRY_SIZE             16
#define RADV_ELF_SAMPLE_POS_PATTERN_COUNT          16
#define RADV_ELF_SAMPLE_POS_MAX_SAMPLES            16
#define RADV_ELF_SAMPLE_POS_SIZE                                                                                       \
   (RADV_ELF_SAMPLE_POS_PATTERN_COUNT * RADV_ELF_SAMPLE_POS_MAX_SAMPLES * RADV_ELF_SAMPLE_POS_ENTRY_SIZE)

struct radv_elf_set_layout {
   uint16_t dynamic_entry[RADV_ELF_MAX_BINDINGS];
   uint16_t set_ptr_entry;
   uint32_t binding_offset[RADV_ELF_MAX_BINDINGS];
   uint16_t binding_stride[RADV_ELF_MAX_BINDINGS];
   uint32_t table_size;
};

struct radv_elf_user_data_layout {
   bool valid;
   uint16_t push_constant_base;
   uint16_t push_constant_count;
   uint16_t total_entry_count;
   struct radv_elf_set_layout set[MAX_SETS];
};

struct radv_elf_user_data_mapping {
   bool valid;
   uint16_t spill_threshold;
   uint16_t user_data_limit;
   int8_t spill_table_sgpr;
   uint64_t spilled_push_constants;
   uint64_t spilled_dynamic_bindings[MAX_SETS];
   uint32_t spilled_set_ptrs;
};

struct radv_pipeline_layout;
struct radv_shader_info;
struct radv_shader_layout;
struct radv_compiler_info;
struct radv_shader_stage;

void radv_elf_pipeline_layout_init(const VkPipelineLayoutCreateInfo *create_info, struct radv_pipeline_layout *layout);

void radv_elf_determine_spill(const struct radv_elf_user_data_layout *layout, const struct radv_shader_info *info,
                              const struct radv_shader_layout *shader_layout, uint16_t reserved_sgprs,
                              uint16_t max_user_sgprs, struct radv_elf_user_data_mapping *mapping);

bool radv_elf_common_supported(const struct radv_compiler_info *compiler_info, const struct radv_shader_stage *stage,
                               bool is_internal);

bool radv_elf_graphics_pipeline_supported(const struct radv_compiler_info *compiler_info,
                                          const struct radv_shader_stage *stages, VkShaderStageFlagBits active_stages,
                                          const struct radv_graphics_state_key *gfx_state, bool is_internal);

static inline uint16_t
radv_elf_max_user_sgprs(mesa_shader_stage stage)
{
   return (stage == MESA_SHADER_COMPUTE || stage == MESA_SHADER_TASK) ? RADV_ELF_CS_USER_SGPRS
                                                                      : RADV_ELF_GFX_USER_SGPRS;
}

static inline bool
radv_elf_uses_spill(const struct radv_elf_user_data_mapping *mapping)
{
   return mapping->valid && mapping->spill_threshold != RADV_ELF_NO_SPILL;
}

#endif
