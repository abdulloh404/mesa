/*
 * Copyright © 2018 Google
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef ACO_INTERFACE_H
#define ACO_INTERFACE_H

#include "aco_shader_info.h"

#include "nir_defines.h"
#include "util/shader_stats.h"

#include "ac_binary.h"
#include "ac_shader_debug_info.h"
#include "amd_family.h"
#ifdef __cplusplus
extern "C" {
#endif

struct nir_parameter;
typedef struct nir_parameter nir_parameter;
struct aco_shader_info;
struct aco_vs_prolog_info;
struct aco_ps_epilog_info;
struct radeon_info;

typedef struct {
   struct ac_shader_config config;
   unsigned wave_size;

   const struct amd_stats* stats;

   const uint32_t* code;
   uint32_t code_dw;
   uint32_t exec_size;

   /* Part of [code,code+code_dw) */
   const uint8_t* constants;
   uint32_t constants_size;

   const char* ir_str;
   unsigned ir_size;

   const char* disasm_str;
   unsigned disasm_size;

   const struct aco_symbol* symbols;
   unsigned num_symbols;

   const struct ac_shader_debug_info* debug_info;
   unsigned debug_info_count;
} aco_callback_params;

typedef void(aco_callback)(void** priv_ptr, const aco_callback_params* params);

/* ELF user-data mapping ABI values:
 * https://llvm.org/docs/AMDGPUUsage.html#amdgpu-amdpal-code-object-user-data-section
 */
enum {
   ACO_ELF_OSABI = 65,
   ACO_ELF_ABIVERSION = 0,
   ACO_ELF_USER_DATA_COUNT = 32,
   ACO_ELF_MAX_STAGES = 2,
   ACO_ELF_MAX_PS_INPUTS = 32,
   ACO_ELF_USER_DATA_INVALID = 0xffffffffu,
   ACO_ELF_USER_DATA_GLOBAL_TABLE = 0x10000000u,
   ACO_ELF_USER_DATA_PER_SHADER_TABLE = 0x10000001u,
   ACO_ELF_USER_DATA_SPILL_TABLE = 0x10000002u,
   ACO_ELF_USER_DATA_BASE_VERTEX = 0x10000003u,
   ACO_ELF_USER_DATA_BASE_INSTANCE = 0x10000004u,
   ACO_ELF_USER_DATA_DRAW_INDEX = 0x10000005u,
   ACO_ELF_USER_DATA_WORKGROUP = 0x10000006u,
   ACO_ELF_USER_DATA_ESGS_LDS_SIZE = 0x1000000Au,
   ACO_ELF_USER_DATA_VIEW_ID = 0x1000000Bu,
   ACO_ELF_USER_DATA_STREAMOUT_TABLE = 0x1000000Cu,
   ACO_ELF_USER_DATA_VERTEX_BUFFER_TABLE = 0x1000000Fu,
};

typedef struct {
   bool has_vs;
   bool has_ps;

   uint32_t gs_vgpr_comp_cnt;
   uint32_t es_vgpr_comp_cnt;
   uint32_t vgt_gs_max_vert_out;
   uint32_t es_verts_per_subgroup;
   uint32_t gs_prims_per_subgroup;
   uint32_t gs_inst_prims_per_subgrp;
   uint32_t max_verts_per_subgroup;
   uint32_t prim_amp_factor;
   uint32_t threads_per_subgroup;
   uint32_t spi_shader_idx_format;
   uint8_t spi_shader_pos_format[5];
   uint32_t vs_export_count;
   uint32_t prim_export_count;
   bool no_pc_export;
   uint32_t es_stage_en;
   bool gs_stage_en;
   uint32_t vs_stage_en;
   uint32_t max_primgroup_in_wave;
   bool primgen_en;
   bool primgen_passthru_en;
   bool primgen_passthru_no_msg;
   bool ngg_wave_id_en;
   const char* gs_out_prim_type;
   bool vgt_primitive_id_en;
   bool ngg_disable_provok_reuse;
   bool vgt_draw_prim_payload_en;
   bool use_vtx_point_size;
   bool use_vtx_render_target_indx;
   bool use_vtx_viewport_indx;
   bool use_vtx_vrs_rate;
   bool vs_out_misc_vec_ena;
   bool vs_out_misc_side_bus_ena;
   bool vs_out_cc_dist0_vec_ena;
   bool vs_out_cc_dist1_vec_ena;
   uint8_t clip_dist_ena;
   uint8_t cull_dist_ena;
   bool rasterizer_kill;

   uint32_t spi_ps_input_ena;
   uint32_t spi_ps_input_addr;
   uint32_t num_interps;
   uint32_t num_prim_interp;
   bool param_gen;
   uint32_t spi_shader_z_format;
   uint32_t spi_shader_col_format;
   uint32_t cb_shader_mask;
   uint32_t z_order;
   uint32_t conservative_z_export;
   bool z_export_enable;
   bool stencil_test_val_export_enable;
   bool kill_enable;
   bool mask_export_enable;
   bool exec_on_hier_fail;
   bool exec_on_noop;
   bool alpha_to_mask_disable;
   bool depth_before_shader;
   bool primitive_ordered_pixel_shader;
   bool pre_shader_depth_coverage_enable;
   bool ps_iter_sample;
   bool ps_load_provoking_vtx;
   bool baryc_front_face_all_bits;
   uint32_t baryc_pos_float_location;
   uint32_t num_ps_inputs;
   uint32_t ps_input_cntl[ACO_ELF_MAX_PS_INPUTS];
} aco_elf_graphics_registers;

typedef struct {
   uint32_t e_flags;
   const char* isa_name;
   const char* pipeline_type;
   const char* api_shader;
   const char* hw_stage;
   const char* entry_symbol;
   uint64_t pipeline_hash[2];
   uint64_t shader_hash[2];
   uint32_t user_data_limit;
   uint32_t spill_threshold;
   uint32_t user_sgprs;
   uint32_t user_data_reg_map[ACO_ELF_USER_DATA_COUNT];
   uint32_t threadgroup_dims[3];
   uint32_t sgpr_limit;
   uint32_t vgpr_limit;
   uint32_t checksum_value;
   uint32_t excp_en;
   bool compute;
   bool tgid_x_en;
   bool tgid_y_en;
   bool tgid_z_en;
   bool tg_size_en;
   uint32_t tidig_comp_cnt;
   bool mem_ordered;
   bool forward_progress;
   bool scratch_en;
   bool debug_mode;
   bool trap_present;
   bool ieee_mode;
   bool image_op;
   bool uses_uavs;
   bool writes_uavs;
   bool writes_depth;
   bool uses_prim_id;
   aco_elf_graphics_registers gfx;
} aco_elf_metadata;

typedef struct {
   struct ac_shader_config config;
   unsigned wave_size;
   const uint32_t* code;
   uint32_t code_dw;
   uint32_t exec_size;
} aco_elf_code;

struct aco_elf_input {
   aco_elf_code codes[ACO_ELF_MAX_STAGES];
   aco_elf_metadata metas[ACO_ELF_MAX_STAGES];
   unsigned num_shaders;
};

void aco_elf_begin(struct aco_elf_input* elf_input);

bool aco_elf_add_shader(struct aco_elf_input* elf_input, const aco_elf_code* code,
                        const aco_elf_metadata* meta);

/* Note that this doesn't include the aco_symbol list or any debug info. */
size_t aco_elf_finalize(const struct aco_elf_input* elf_input, void** out);

void aco_compile_shader(const struct aco_compiler_options* options,
                        const struct aco_shader_info* info, unsigned shader_count,
                        struct nir_shader* const* shaders, const struct ac_shader_args* args,
                        aco_callback* build_binary, void** binary);

void aco_compile_vs_prolog(const struct aco_compiler_options* options,
                           const struct aco_shader_info* info,
                           const struct aco_vs_prolog_info* prolog_info,
                           const struct ac_shader_args* args, aco_callback* build_prolog,
                           void** binary);

void aco_compile_ps_epilog(const struct aco_compiler_options* options,
                           const struct aco_shader_info* info,
                           const struct aco_ps_epilog_info* epilog_info,
                           const struct ac_shader_args* args, aco_callback* build_epilog,
                           void** binary);

void aco_compile_ps_prolog(const struct aco_compiler_options* options,
                           const struct aco_shader_info* info,
                           const struct aco_ps_prolog_info* pinfo,
                           const struct ac_shader_args* args, aco_callback* build_prolog,
                           void** binary);

void aco_compile_trap_handler(const struct aco_compiler_options* options,
                              const struct aco_shader_info* info, const struct ac_shader_args* args,
                              aco_callback* build_binary, void** binary);

uint64_t aco_get_codegen_flags();

bool aco_is_gpu_supported(const struct radeon_info* info);

void aco_print_asm(const struct radeon_info* info, unsigned wave_size, uint32_t* binary,
                   unsigned num_dw);

#ifdef __cplusplus
}
#endif

#endif
