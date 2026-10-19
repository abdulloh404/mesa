/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "aco_interface.h"

#if AMD_LLVM_AVAILABLE
#include "util/u_dynarray.h"
#include "util/u_math.h"

#include <llvm/BinaryFormat/ELF.h>

#include "ac_msgpack.h"
#include <stdlib.h>
#include <string.h>
#endif

void
aco_elf_begin(struct aco_elf_input* elf_input)
{
   elf_input->num_shaders = 0;
}

bool
aco_elf_add_shader(struct aco_elf_input* elf_input, const aco_elf_code* code,
                   const aco_elf_metadata* meta)
{
   if (!code || !meta || elf_input->num_shaders >= ACO_ELF_MAX_STAGES)
      return false;

   unsigned i = elf_input->num_shaders++;
   elf_input->codes[i] = *code;
   elf_input->metas[i] = *meta;
   return true;
}

#if AMD_LLVM_AVAILABLE
using namespace llvm::ELF;

struct aco_elf_section {
   Elf64_Shdr header;
   const void* data;
   unsigned align;
   unsigned index;
};

struct aco_elf_writer {
   util_dynarray strtab;
   unsigned strtab_index;
   unsigned shstrtab_index;

   unsigned num_sections;
   struct aco_elf_section sections[64];
};

static const char shstrtab_data[] = "\0.shstrtab\0.strtab\0.text\0.note\0.symtab";

#define SHSTR_SHSTRTAB 1
#define SHSTR_STRTAB   11
#define SHSTR_TEXT     19
#define SHSTR_NOTE     25
#define SHSTR_SYMTAB   31

static unsigned
aco_elf_add_string(struct aco_elf_writer* writer, const char* str)
{
   unsigned res = util_dynarray_num_elements(&writer->strtab, char);
   util_dynarray_append_array(&writer->strtab, char, str, strlen(str) + 1);

   struct aco_elf_section* strtab = &writer->sections[writer->strtab_index];
   strtab->header.sh_size = util_dynarray_num_elements(&writer->strtab, char);
   strtab->data = writer->strtab.data;

   return res;
}

static struct aco_elf_section*
aco_elf_add_section(struct aco_elf_writer* writer, Elf64_Shdr header, unsigned align,
                    const void* data)
{
   assert(writer->num_sections < ARRAY_SIZE(writer->sections));
   struct aco_elf_section* section = &writer->sections[writer->num_sections];
   section->header = header;
   section->data = data;
   section->align = align;
   section->index = writer->num_sections++;
   return section;
}

static void
aco_elf_init(struct aco_elf_writer* writer)
{
   memset(writer, 0, sizeof(*writer));

   util_dynarray_init(&writer->strtab, NULL);

   Elf64_Shdr shdr = {0};
   shdr.sh_type = SHT_NULL;
   aco_elf_add_section(writer, shdr, 1, NULL);

   shdr.sh_name = SHSTR_SHSTRTAB;
   shdr.sh_type = SHT_STRTAB;
   shdr.sh_addralign = 1;
   shdr.sh_size = sizeof(shstrtab_data);
   writer->shstrtab_index = aco_elf_add_section(writer, shdr, 1, shstrtab_data)->index;

   shdr.sh_name = SHSTR_STRTAB;
   shdr.sh_size = 0;
   writer->strtab_index = aco_elf_add_section(writer, shdr, 1, NULL)->index;
   aco_elf_add_string(writer, "");
}

static void
aco_elf_finish(struct aco_elf_writer* writer)
{
   util_dynarray_fini(&writer->strtab);
}

static size_t
aco_elf_get_size(struct aco_elf_writer* writer)
{
   size_t size = sizeof(Elf64_Ehdr) + writer->num_sections * sizeof(Elf64_Shdr);
   for (unsigned i = 1; i < writer->num_sections; i++) {
      size = align64(size, writer->sections[i].align);
      size += writer->sections[i].header.sh_size;
   }
   return size;
}

static void
aco_elf_write(struct aco_elf_writer* writer, uint64_t e_flags, uint8_t* dst)
{
   /* See https://man.archlinux.org/man/elf.5.en. */
   Elf64_Ehdr* ehdr = (Elf64_Ehdr*)dst;
   ehdr->e_ident[EI_MAG0] = ElfMagic[0];
   ehdr->e_ident[EI_MAG1] = ElfMagic[1];
   ehdr->e_ident[EI_MAG2] = ElfMagic[2];
   ehdr->e_ident[EI_MAG3] = ElfMagic[3];
   ehdr->e_ident[EI_CLASS] = ELFCLASS64;
   ehdr->e_ident[EI_DATA] = ELFDATA2LSB;
   ehdr->e_ident[EI_VERSION] = EV_CURRENT;
   ehdr->e_ident[EI_OSABI] = ACO_ELF_OSABI;
   ehdr->e_ident[EI_ABIVERSION] = ACO_ELF_ABIVERSION;
   memset(ehdr->e_ident + EI_PAD, 0, EI_NIDENT - EI_PAD);
   ehdr->e_type = ET_REL;
   ehdr->e_machine = EM_AMDGPU;
   ehdr->e_version = EV_CURRENT;
   ehdr->e_entry = 0;
   ehdr->e_flags = e_flags;
   ehdr->e_ehsize = sizeof(Elf64_Ehdr);
   ehdr->e_phentsize = 0;
   ehdr->e_phnum = 0;
   ehdr->e_shentsize = sizeof(Elf64_Shdr);
   ehdr->e_shnum = writer->num_sections;
   ehdr->e_shstrndx = writer->shstrtab_index;
   ehdr->e_phoff = 0;
   ehdr->e_shoff = sizeof(Elf64_Ehdr);

   Elf64_Shdr* shdr = (Elf64_Shdr*)(dst + ehdr->e_shoff);
   size_t data_offset = ehdr->e_shoff + writer->num_sections * sizeof(Elf64_Shdr);

   shdr[0] = writer->sections[0].header;
   for (unsigned i = 1; i < writer->num_sections; i++) {
      data_offset = align64(data_offset, writer->sections[i].align);

      shdr[i] = writer->sections[i].header;
      shdr[i].sh_offset = data_offset;
      if (shdr[i].sh_size)
         memcpy(dst + data_offset, writer->sections[i].data, shdr[i].sh_size);

      data_offset += shdr[i].sh_size;
   }
}

static const char* const spi_ps_input_bit_names[16] = {
   ".persp_sample_ena",  ".persp_center_ena",  ".persp_centroid_ena",  ".persp_pull_model_ena",
   ".linear_sample_ena", ".linear_center_ena", ".linear_centroid_ena", ".line_stipple_tex_ena",
   ".pos_x_float_ena",   ".pos_y_float_ena",   ".pos_z_float_ena",     ".pos_w_float_ena",
   ".front_face_ena",    ".ancillary_ena",     ".sample_coverage_ena", ".pos_fixed_pt_ena",
};

static void
mp_key(struct ac_msgpack* mp, const char* k)
{
   ac_msgpack_add_fixstr(mp, k);
}

static void
mp_u(struct ac_msgpack* mp, const char* k, uint64_t v)
{
   mp_key(mp, k);
   ac_msgpack_add_uint(mp, v);
}

static void
mp_b(struct ac_msgpack* mp, const char* k, bool v)
{
   mp_key(mp, k);
   ac_msgpack_add_bool(mp, v);
}

static void
mp_s(struct ac_msgpack* mp, const char* k, const char* v)
{
   mp_key(mp, k);
   ac_msgpack_add_fixstr(mp, v);
}

static void
mp_hash(struct ac_msgpack* mp, const char* k, const uint64_t hash[2])
{
   mp_key(mp, k);
   ac_msgpack_add_fixarray_op(mp, 2);
   ac_msgpack_add_uint(mp, hash[0]);
   ac_msgpack_add_uint(mp, hash[1]);
}

static void
mp_ps_input_bits(struct ac_msgpack* mp, const char* key, uint32_t bits)
{
   mp_key(mp, key);
   ac_msgpack_add_fixmap_op(mp, 16);
   for (unsigned i = 0; i < 16; i++)
      mp_b(mp, spi_ps_input_bit_names[i], bits & (1u << i));
}

static uint32_t
scratch_per_thread(const aco_elf_code* code)
{
   unsigned wave = code->wave_size ? code->wave_size : 32;
   return code->config.scratch_bytes_per_wave / wave;
}

enum {
   HW_STAGE_COMMON_KEY_COUNT = 26,
   HW_STAGE_COMPUTE_KEY_COUNT = 1,
};

static void
emit_hw_stage(struct ac_msgpack* mp, const aco_elf_code* code, const aco_elf_metadata* meta)
{
   const char* entry = meta->entry_symbol;
   unsigned hw_keys = HW_STAGE_COMMON_KEY_COUNT;
   if (meta->compute)
      hw_keys += HW_STAGE_COMPUTE_KEY_COUNT;

   ac_msgpack_add_fixmap_op(mp, hw_keys);
   mp_u(mp, ".checksum_value", meta->checksum_value);
   mp_b(mp, ".debug_mode", meta->debug_mode);
   mp_s(mp, ".entry_point", entry);
   mp_s(mp, ".entry_point_symbol", entry);
   mp_u(mp, ".excp_en", meta->excp_en);
   mp_u(mp, ".float_mode", code->config.float_mode);
   mp_b(mp, ".ieee_mode", meta->ieee_mode);
   mp_b(mp, ".image_op", meta->image_op);
   mp_u(mp, ".lds_size", code->config.lds_size);
   mp_b(mp, ".mem_ordered", meta->mem_ordered);
   mp_b(mp, ".scratch_en", meta->scratch_en || code->config.scratch_bytes_per_wave > 0);
   mp_u(mp, ".scratch_memory_size", scratch_per_thread(code));
   mp_u(mp, ".sgpr_count", code->config.num_sgprs);
   mp_u(mp, ".sgpr_limit", meta->sgpr_limit);
   mp_b(mp, ".trap_present", meta->trap_present);
   mp_key(mp, ".user_data_reg_map");
   ac_msgpack_add_fixarray_op(mp, ACO_ELF_USER_DATA_COUNT);
   for (unsigned i = 0; i < ACO_ELF_USER_DATA_COUNT; i++)
      ac_msgpack_add_uint(mp, meta->user_data_reg_map[i]);
   mp_u(mp, ".user_sgprs", meta->user_sgprs);
   mp_u(mp, ".vgpr_count", code->config.num_vgprs);
   mp_u(mp, ".vgpr_limit", meta->vgpr_limit);
   mp_u(mp, ".wavefront_size", code->wave_size);
   mp_b(mp, ".wgp_mode", code->config.wgp_mode);
   mp_b(mp, ".forward_progress", meta->forward_progress);
   mp_b(mp, ".uses_uavs", meta->uses_uavs);
   mp_b(mp, ".writes_uavs", meta->writes_uavs);
   mp_b(mp, ".writes_depth", meta->writes_depth);
   mp_b(mp, ".uses_prim_id", meta->uses_prim_id);

   if (meta->compute) {
      mp_key(mp, ".threadgroup_dimensions");
      ac_msgpack_add_fixarray_op(mp, 3);
      for (unsigned i = 0; i < 3; i++)
         ac_msgpack_add_uint(mp, meta->threadgroup_dims[i]);
   }
}

static void
emit_col_format(struct ac_msgpack* mp, uint32_t col)
{
   static const char* keys[8] = {
      ".col_0_export_format", ".col_1_export_format", ".col_2_export_format",
      ".col_3_export_format", ".col_4_export_format", ".col_5_export_format",
      ".col_6_export_format", ".col_7_export_format",
   };
   mp_key(mp, ".spi_shader_col_format");
   ac_msgpack_add_fixmap_op(mp, 8);
   for (unsigned i = 0; i < 8; i++)
      mp_u(mp, keys[i], (col >> (i * 4)) & 0xf);
}

static void
emit_cb_shader_mask(struct ac_msgpack* mp, uint32_t mask)
{
   static const char* keys[8] = {
      ".output0_enable", ".output1_enable", ".output2_enable", ".output3_enable",
      ".output4_enable", ".output5_enable", ".output6_enable", ".output7_enable",
   };
   mp_key(mp, ".cb_shader_mask");
   ac_msgpack_add_fixmap_op(mp, 8);
   for (unsigned i = 0; i < 8; i++)
      mp_u(mp, keys[i], (mask >> (i * 4)) & 0xf);
}

static void
emit_ps_input_cntl(struct ac_msgpack* mp, const aco_elf_graphics_registers* gr)
{
   unsigned n = MAX2(gr->num_ps_inputs, 1);
   mp_key(mp, ".spi_ps_input_cntl");
   ac_msgpack_add_fixarray_op(mp, n);
   for (unsigned i = 0; i < n; i++) {
      uint32_t r = i < gr->num_ps_inputs ? gr->ps_input_cntl[i] : 0;
      ac_msgpack_add_fixmap_op(mp, 9);
      mp_u(mp, ".offset", r & 0x3f);
      mp_u(mp, ".default_val", (r >> 8) & 0x3);
      mp_b(mp, ".flat_shade", r & (1u << 10));
      mp_b(mp, ".rotate_pc_ptr", r & (1u << 11));
      mp_b(mp, ".prim_attr", r & (1u << 12));
      mp_b(mp, ".pt_sprite_tex", r & (1u << 17));
      mp_b(mp, ".fp16_interp_mode", r & (1u << 19));
      mp_b(mp, ".attr0_valid", r & (1u << 24));
      mp_b(mp, ".attr1_valid", r & (1u << 25));
   }
}

static void
emit_graphics_registers(struct ac_msgpack* mp, const aco_elf_graphics_registers* vs_regs,
                        const aco_elf_graphics_registers* ps_regs)
{
   unsigned keys = 0;
   if (vs_regs)
      keys += 19;
   if (ps_regs)
      keys += 11;

   mp_key(mp, ".graphics_registers");
   ac_msgpack_add_fixmap_op(mp, keys);

   if (vs_regs) {
      const aco_elf_graphics_registers* gr = vs_regs;

      mp_u(mp, ".gs_vgpr_comp_cnt", gr->gs_vgpr_comp_cnt);
      mp_u(mp, ".es_vgpr_comp_cnt", gr->es_vgpr_comp_cnt);
      mp_u(mp, ".vgt_gs_max_vert_out", gr->vgt_gs_max_vert_out);

      mp_key(mp, ".vgt_gs_onchip_cntl");
      ac_msgpack_add_fixmap_op(mp, 3);
      mp_u(mp, ".es_verts_per_subgroup", gr->es_verts_per_subgroup);
      mp_u(mp, ".gs_prims_per_subgroup", gr->gs_prims_per_subgroup);
      mp_u(mp, ".gs_inst_prims_per_subgrp", gr->gs_inst_prims_per_subgrp);

      mp_key(mp, ".vgt_gs_out_prim_type");
      ac_msgpack_add_fixmap_op(mp, 1);
      mp_s(mp, ".outprim_type", gr->gs_out_prim_type ? gr->gs_out_prim_type : "TriStrip");

      mp_u(mp, ".max_verts_per_subgroup", gr->max_verts_per_subgroup);

      mp_key(mp, ".ge_ngg_subgrp_cntl");
      ac_msgpack_add_fixmap_op(mp, 2);
      mp_u(mp, ".prim_amp_factor", MAX2(gr->prim_amp_factor, 1));
      mp_u(mp, ".threads_per_subgroup", gr->threads_per_subgroup);

      mp_u(mp, ".spi_shader_idx_format", gr->spi_shader_idx_format);

      mp_key(mp, ".spi_shader_pos_format");
      ac_msgpack_add_fixarray_op(mp, 5);
      for (unsigned i = 0; i < 5; i++)
         ac_msgpack_add_uint(mp, gr->spi_shader_pos_format[i]);

      mp_key(mp, ".spi_vs_out_config");
      ac_msgpack_add_fixmap_op(mp, 3);
      mp_b(mp, ".no_pc_export", gr->no_pc_export);
      mp_u(mp, ".vs_export_count", gr->vs_export_count);
      mp_u(mp, ".prim_export_count", gr->prim_export_count);

      static const char* clip_keys[8] = {
         ".clip_dist_ena_0", ".clip_dist_ena_1", ".clip_dist_ena_2", ".clip_dist_ena_3",
         ".clip_dist_ena_4", ".clip_dist_ena_5", ".clip_dist_ena_6", ".clip_dist_ena_7",
      };
      static const char* cull_keys[8] = {
         ".cull_dist_ena_0", ".cull_dist_ena_1", ".cull_dist_ena_2", ".cull_dist_ena_3",
         ".cull_dist_ena_4", ".cull_dist_ena_5", ".cull_dist_ena_6", ".cull_dist_ena_7",
      };
      mp_key(mp, ".pa_cl_vs_out_cntl");
      ac_msgpack_add_fixmap_op(mp, 24);
      for (unsigned i = 0; i < 8; i++) {
         mp_b(mp, clip_keys[i], gr->clip_dist_ena & (1u << i));
         mp_b(mp, cull_keys[i], gr->cull_dist_ena & (1u << i));
      }
      mp_b(mp, ".use_vtx_point_size", gr->use_vtx_point_size);
      mp_b(mp, ".use_vtx_render_target_indx", gr->use_vtx_render_target_indx);
      mp_b(mp, ".use_vtx_viewport_indx", gr->use_vtx_viewport_indx);
      mp_b(mp, ".use_vtx_vrs_rate", gr->use_vtx_vrs_rate);
      mp_b(mp, ".vs_out_misc_vec_ena", gr->vs_out_misc_vec_ena);
      mp_b(mp, ".vs_out_cc_dist0_vec_ena", gr->vs_out_cc_dist0_vec_ena);
      mp_b(mp, ".vs_out_cc_dist1_vec_ena", gr->vs_out_cc_dist1_vec_ena);
      mp_b(mp, ".vs_out_misc_side_bus_ena", gr->vs_out_misc_side_bus_ena);

      mp_key(mp, ".vgt_shader_stages_en");
      ac_msgpack_add_fixmap_op(mp, 8);
      mp_u(mp, ".es_stage_en", gr->es_stage_en);
      mp_b(mp, ".gs_stage_en", gr->gs_stage_en);
      mp_u(mp, ".vs_stage_en", gr->vs_stage_en);
      mp_u(mp, ".max_primgroup_in_wave", gr->max_primgroup_in_wave ? gr->max_primgroup_in_wave : 2);
      mp_b(mp, ".primgen_en", gr->primgen_en);
      mp_b(mp, ".primgen_passthru_en", gr->primgen_passthru_en);
      mp_b(mp, ".primgen_passthru_no_msg", gr->primgen_passthru_no_msg);
      mp_b(mp, ".ngg_wave_id_en", gr->ngg_wave_id_en);

      mp_key(mp, ".pa_cl_clip_cntl");
      ac_msgpack_add_fixmap_op(mp, 2);
      mp_b(mp, ".dx_linear_attr_clip_ena", true);
      mp_b(mp, ".rasterization_kill", gr->rasterizer_kill);

      mp_key(mp, ".pa_cl_vte_cntl");
      ac_msgpack_add_fixmap_op(mp, 7);
      mp_b(mp, ".x_scale_ena", true);
      mp_b(mp, ".x_offset_ena", true);
      mp_b(mp, ".y_scale_ena", true);
      mp_b(mp, ".y_offset_ena", true);
      mp_b(mp, ".z_scale_ena", true);
      mp_b(mp, ".z_offset_ena", true);
      mp_b(mp, ".vtx_w0_fmt", true);

      mp_key(mp, ".pa_su_vtx_cntl");
      ac_msgpack_add_fixmap_op(mp, 3);
      mp_b(mp, ".pix_center", true);
      mp_u(mp, ".round_mode", 2);
      mp_u(mp, ".quant_mode", 5);

      mp_key(mp, ".vgt_gs_mode");
      ac_msgpack_add_fixmap_op(mp, 4);
      mp_u(mp, ".mode", 3);
      mp_u(mp, ".onchip", 1);
      mp_b(mp, ".es_write_optimize", false);
      mp_b(mp, ".gs_write_optimize", true);

      mp_b(mp, ".vgt_primitive_id_en", gr->vgt_primitive_id_en);
      mp_b(mp, ".ngg_disable_provok_reuse", gr->ngg_disable_provok_reuse);
      mp_b(mp, ".vgt_draw_prim_payload_en", gr->vgt_draw_prim_payload_en);
   }

   if (ps_regs) {
      const aco_elf_graphics_registers* gr = ps_regs;

      mp_ps_input_bits(mp, ".spi_ps_input_ena", gr->spi_ps_input_ena);
      mp_ps_input_bits(mp, ".spi_ps_input_addr", gr->spi_ps_input_addr);

      mp_key(mp, ".spi_ps_in_control");
      ac_msgpack_add_fixmap_op(mp, 3);
      mp_u(mp, ".num_interps", gr->num_interps);
      mp_u(mp, ".num_prim_interp", gr->num_prim_interp);
      mp_b(mp, ".param_gen", gr->param_gen);

      emit_ps_input_cntl(mp, gr);

      mp_key(mp, ".spi_baryc_cntl");
      ac_msgpack_add_fixmap_op(mp, 2);
      mp_u(mp, ".pos_float_location", gr->baryc_pos_float_location);
      mp_b(mp, ".front_face_all_bits", gr->baryc_front_face_all_bits);

      mp_key(mp, ".db_shader_control");
      ac_msgpack_add_fixmap_op(mp, 12);
      mp_u(mp, ".z_order", gr->z_order);
      mp_u(mp, ".conservative_z_export", gr->conservative_z_export);
      mp_b(mp, ".z_export_enable", gr->z_export_enable);
      mp_b(mp, ".stencil_test_val_export_enable", gr->stencil_test_val_export_enable);
      mp_b(mp, ".kill_enable", gr->kill_enable);
      mp_b(mp, ".mask_export_enable", gr->mask_export_enable);
      mp_b(mp, ".exec_on_hier_fail", gr->exec_on_hier_fail);
      mp_b(mp, ".exec_on_noop", gr->exec_on_noop);
      mp_b(mp, ".alpha_to_mask_disable", gr->alpha_to_mask_disable);
      mp_b(mp, ".depth_before_shader", gr->depth_before_shader);
      mp_b(mp, ".primitive_ordered_pixel_shader", gr->primitive_ordered_pixel_shader);
      mp_b(mp, ".pre_shader_depth_coverage_enable", gr->pre_shader_depth_coverage_enable);

      emit_cb_shader_mask(mp, gr->cb_shader_mask);
      emit_col_format(mp, gr->spi_shader_col_format);
      mp_u(mp, ".spi_shader_z_format", gr->spi_shader_z_format);
      mp_b(mp, ".ps_iter_sample", gr->ps_iter_sample);
      mp_b(mp, ".ps_load_provoking_vtx", gr->ps_load_provoking_vtx);
   }
}

static void
build_metadata(struct ac_msgpack* mp, const aco_elf_code* codes, const aco_elf_metadata* metas,
               unsigned shader_stage_count)
{
   bool any_compute = false;
   const aco_elf_graphics_registers* vs_regs = NULL;
   const aco_elf_graphics_registers* ps_regs = NULL;
   uint32_t user_data_limit = 0;
   uint32_t spill_threshold = 0xffff;
   const char* pipeline_type = metas[0].pipeline_type ? metas[0].pipeline_type : "Cs";
   const uint64_t* pipeline_hash = metas[0].pipeline_hash;
   uint32_t num_interpolants = 0;

   for (unsigned i = 0; i < shader_stage_count; i++) {
      const aco_elf_graphics_registers* gfx = &metas[i].gfx;

      any_compute |= metas[i].compute;
      user_data_limit = MAX2(user_data_limit, metas[i].user_data_limit);
      spill_threshold = MIN2(spill_threshold, metas[i].spill_threshold);
      if (gfx->has_vs)
         vs_regs = gfx;
      if (gfx->has_ps)
         ps_regs = gfx;
      if (!metas[i].compute && metas[i].pipeline_type)
         pipeline_type = metas[i].pipeline_type;
   }
   if (ps_regs)
      num_interpolants = MAX2(ps_regs->num_ps_inputs, 1);

   unsigned pipe_keys = 8;
   if (any_compute)
      pipe_keys++;
   if (vs_regs || ps_regs)
      pipe_keys += 3;

   ac_msgpack_init(mp);
   ac_msgpack_add_fixmap_op(mp, 2);

   mp_key(mp, "amdpal.version");
   ac_msgpack_add_fixarray_op(mp, 2);
   ac_msgpack_add_uint(mp, 3);
   ac_msgpack_add_uint(mp, 0);

   mp_key(mp, "amdpal.pipelines");
   ac_msgpack_add_fixarray_op(mp, 1);
   ac_msgpack_add_fixmap_op(mp, pipe_keys);
   mp_s(mp, ".api", "Vulkan");
   mp_s(mp, ".type", pipeline_type);
   mp_hash(mp, ".internal_pipeline_hash", pipeline_hash);
   mp_u(mp, ".user_data_limit", user_data_limit);
   mp_u(mp, ".spill_threshold", spill_threshold);

   mp_key(mp, ".registers");
   ac_msgpack_add_fixmap_op(mp, 0);

   if (any_compute) {
      const aco_elf_metadata* cs = &metas[0];
      for (unsigned i = 0; i < shader_stage_count; i++) {
         if (metas[i].compute)
            cs = &metas[i];
      }
      mp_key(mp, ".compute_registers");
      ac_msgpack_add_fixmap_op(mp, 5);
      mp_b(mp, ".tgid_x_en", cs->tgid_x_en);
      mp_b(mp, ".tgid_y_en", cs->tgid_y_en);
      mp_b(mp, ".tgid_z_en", cs->tgid_z_en);
      mp_b(mp, ".tg_size_en", cs->tg_size_en);
      mp_u(mp, ".tidig_comp_cnt", cs->tidig_comp_cnt);
   }

   if (vs_regs || ps_regs) {
      mp_u(mp, ".num_interpolants", num_interpolants);
      mp_b(mp, ".uses_viewport_array_index", vs_regs && vs_regs->use_vtx_viewport_indx);
      emit_graphics_registers(mp, vs_regs, ps_regs);
   }

   mp_key(mp, ".shaders");
   ac_msgpack_add_fixmap_op(mp, shader_stage_count);
   for (unsigned i = 0; i < shader_stage_count; i++) {
      const char* api = metas[i].api_shader ? metas[i].api_shader : ".compute";
      const char* hw = metas[i].hw_stage ? metas[i].hw_stage : ".cs";
      mp_key(mp, api);
      ac_msgpack_add_fixmap_op(mp, 2);
      mp_hash(mp, ".api_shader_hash", metas[i].shader_hash);
      mp_key(mp, ".hardware_mapping");
      ac_msgpack_add_fixarray_op(mp, 1);
      ac_msgpack_add_fixstr(mp, hw);
   }

   mp_key(mp, ".hardware_stages");
   ac_msgpack_add_fixmap_op(mp, shader_stage_count);
   for (unsigned i = 0; i < shader_stage_count; i++) {
      const char* hw = metas[i].hw_stage ? metas[i].hw_stage : ".cs";
      mp_key(mp, hw);
      emit_hw_stage(mp, &codes[i], &metas[i]);
   }
}

static void
append_note(struct util_dynarray* note, uint32_t type, const char* owner, const void* desc,
            uint32_t desc_size)
{
   Elf64_Nhdr nh = {
      .n_namesz = (uint32_t)strlen(owner) + 1,
      .n_descsz = desc_size,
      .n_type = type,
   };
   util_dynarray_append(note, nh);
   util_dynarray_append_array(note, char, owner, nh.n_namesz);
   while (note->size % 4)
      util_dynarray_append(note, (uint8_t)0);
   if (desc_size)
      util_dynarray_append_array(note, uint8_t, (const uint8_t*)desc, desc_size);
   while (note->size % 4)
      util_dynarray_append(note, (uint8_t)0);
}

size_t
aco_elf_finalize(const struct aco_elf_input* elf_input, void** out)
{
   if (!elf_input || elf_input->num_shaders == 0 || elf_input->num_shaders > ACO_ELF_MAX_STAGES) {
      *out = NULL;
      return 0;
   }

   const aco_elf_code* codes = elf_input->codes;
   const aco_elf_metadata* metas = elf_input->metas;
   unsigned shader_stage_count = elf_input->num_shaders;
   struct ac_msgpack metadata = {0};
   struct util_dynarray note;
   struct aco_elf_writer writer;
   Elf64_Sym sym[1 + ACO_ELF_MAX_STAGES] = {};
   uint32_t text_off[ACO_ELF_MAX_STAGES] = {};
   uint32_t text_size = 0;
   uint8_t* text = NULL;

   for (unsigned i = 0; i < shader_stage_count; i++) {
      text_off[i] = align(text_size, 256);
      text_size = text_off[i] + codes[i].code_dw * sizeof(uint32_t);
   }
   text = (uint8_t*)calloc(text_size ? text_size : 1, 1);
   if (!text) {
      *out = NULL;
      return 0;
   }
   for (unsigned i = 0; i < shader_stage_count; i++) {
      if (codes[i].code_dw)
         memcpy(text + text_off[i], codes[i].code, codes[i].code_dw * sizeof(uint32_t));
   }

   build_metadata(&metadata, codes, metas, shader_stage_count);
   util_dynarray_init(&note, NULL);
   aco_elf_init(&writer);
   if (metas[0].isa_name)
      append_note(&note, NT_AMD_HSA_ISA_NAME, "AMD", metas[0].isa_name, strlen(metas[0].isa_name));
   append_note(&note, NT_AMDGPU_METADATA, "AMDGPU", metadata.mem, metadata.offset);

   Elf64_Shdr code_shdr = {0};
   code_shdr.sh_name = SHSTR_TEXT;
   code_shdr.sh_type = SHT_PROGBITS;
   code_shdr.sh_flags = SHF_ALLOC | SHF_EXECINSTR;
   code_shdr.sh_addralign = 256;
   code_shdr.sh_size = text_size;
   aco_elf_section* text_section = aco_elf_add_section(&writer, code_shdr, 256, text);

   for (unsigned i = 0; i < shader_stage_count; i++) {
      sym[1 + i].st_name = aco_elf_add_string(&writer, metas[i].entry_symbol);
      sym[1 + i].st_value = text_off[i];
      sym[1 + i].st_size = codes[i].exec_size;
      sym[1 + i].setBindingAndType(STB_GLOBAL, STT_FUNC);
      sym[1 + i].st_shndx = text_section->index;
   }

   Elf64_Shdr note_shdr = {0};
   note_shdr.sh_name = SHSTR_NOTE;
   note_shdr.sh_type = SHT_NOTE;
   note_shdr.sh_addralign = 4;
   note_shdr.sh_size = note.size;
   aco_elf_add_section(&writer, note_shdr, 4, note.data);

   Elf64_Shdr symtab_shdr = {0};
   symtab_shdr.sh_name = SHSTR_SYMTAB;
   symtab_shdr.sh_type = SHT_SYMTAB;
   symtab_shdr.sh_link = writer.strtab_index;
   symtab_shdr.sh_info = 1;
   symtab_shdr.sh_entsize = sizeof(Elf64_Sym);
   symtab_shdr.sh_addralign = 8;
   symtab_shdr.sh_size = sizeof(Elf64_Sym) * (1 + shader_stage_count);
   aco_elf_add_section(&writer, symtab_shdr, 8, sym);

   size_t elf_size = aco_elf_get_size(&writer);
   uint8_t* elf = (uint8_t*)calloc(elf_size, 1);
   if (!elf) {
      free(text);
      util_dynarray_fini(&note);
      aco_elf_finish(&writer);
      ac_msgpack_destroy(&metadata);
      *out = NULL;
      return 0;
   }

   aco_elf_write(&writer, metas[0].e_flags, elf);

   free(text);
   util_dynarray_fini(&note);
   aco_elf_finish(&writer);
   ac_msgpack_destroy(&metadata);
   *out = elf;
   return elf_size;
}
#else
size_t
aco_elf_finalize(const struct aco_elf_input* elf_input, void** out)
{
   *out = NULL;
   return 0;
}
#endif
