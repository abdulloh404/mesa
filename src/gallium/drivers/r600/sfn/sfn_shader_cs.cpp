/* -*- mesa-c++  -*-
 * Copyright 2022 Collabora LTD
 * Author: Gert Wollny <gert.wollny@collabora.com>
 * SPDX-License-Identifier: MIT
 */

#include "sfn_shader_cs.h"

#include "sfn_instr_fetch.h"

namespace r600 {

ComputeShader::ComputeShader(UNUSED const r600_shader_key& key, int num_samplers):
    Shader("CS", 0),
    m_image_size_const_offset(num_samplers)
{
}

bool
ComputeShader::do_scan_instruction(UNUSED nir_instr *instr)
{
   return false;
}

int
ComputeShader::do_allocate_reserved_registers()
{
   auto& vf = value_factory();

   const int thread_id_sel = 0;
   const int wg_id_sel = 1;

   for (int i = 0; i < 3; ++i) {
      m_local_invocation_id[i] = vf.allocate_pinned_register(thread_id_sel, i);
      m_local_invocation_id[i]->set_flag(Register::pin_end);
      m_workgroup_id[i] = vf.allocate_pinned_register(wg_id_sel, i);
      m_workgroup_id[i]->set_flag(Register::pin_end);
   }
   return 2;
}

bool
ComputeShader::process_stage_intrinsic(nir_intrinsic_instr *instr)
{
   switch (instr->intrinsic) {
   case nir_intrinsic_load_local_invocation_id:
      return emit_load_3vec(instr, m_local_invocation_id);
   case nir_intrinsic_load_workgroup_id:
      return emit_load_3vec(instr, m_workgroup_id);
   case nir_intrinsic_load_workgroup_size:
      return emit_load_from_info_buffer(instr, 0);
   case nir_intrinsic_load_num_workgroups:
      return emit_load_from_info_buffer(instr, 16);
   case nir_intrinsic_load_r600_kernel_ubo_vec4:
      return emit_load_from_info_buffer_cb0(instr);
   default:
      return false;
   }
}

void
ComputeShader::do_get_shader_info(r600_shader *sh_info)
{
   sh_info->processor_type = MESA_SHADER_COMPUTE;
}

bool
ComputeShader::read_prop(UNUSED std::istream& is)
{
   return true;
}

void
ComputeShader::do_print_properties(UNUSED std::ostream& os) const
{
}

bool
ComputeShader::emit_load_from_info_buffer(nir_intrinsic_instr *instr, int offset)
{
   if (!m_zero_register) {
      m_zero_register = value_factory().temp_register();
      emit_instruction(new AluInstr(op1_mov,
                                    m_zero_register,
                                    value_factory().inline_const(ALU_SRC_0, 0),
                                    AluInstr::write));
   }

   auto dest = value_factory().dest_vec4(instr->def, pin_group);

   auto ir = new LoadFromBuffer(dest,
                                {0, 1, 2, 7},
                                m_zero_register,
                                offset,
                                R600_BUFFER_INFO_CONST_BUFFER,
                                nullptr,
                                fmt_32_32_32_32);

   ir->set_fetch_flag(LoadFromBuffer::srf_mode);
   ir->reset_fetch_flag(LoadFromBuffer::format_comp_signed);
   ir->set_num_format(vtx_nf_int);
   emit_instruction(ir);
   return true;
}

bool
ComputeShader::emit_load_3vec(nir_intrinsic_instr *instr,
                              const std::array<PRegister, 3>& src)
{
   auto& vf = value_factory();

   for (int i = 0; i < 3; ++i) {
      auto dest = vf.dest(instr->def, i, pin_none);
      emit_instruction(
         new AluInstr(op1_mov, dest, src[i], i == 2 ? AluInstr::write : AluInstr::write));
   }
   return true;
}

bool
ComputeShader::emit_load_from_info_buffer_cb0(nir_intrinsic_instr *instr)
{
   const unsigned res_id = 0;
   static const RegisterVec4::Swizzle dest_swz[4] = {
      {0, 7, 7, 7},
      {0, 1, 7, 7},
      {0, 1, 2, 7},
      {0, 1, 2, 3}
   };
   static const EVTXDataFormat formats[3][4] = {
      {fmt_8,  fmt_8_8,   fmt_8_8_8_8,     fmt_8_8_8_8    },
      {fmt_16, fmt_16_16, fmt_16_16_16_16, fmt_16_16_16_16},
      {fmt_32, fmt_32_32, fmt_32_32_32,    fmt_32_32_32_32}
   };
   const unsigned num_components = instr->def.bit_size == 64
                                      ? 2 * instr->def.num_components
                                      : instr->def.num_components;
   const unsigned num_vec4_parts = 4 * ((num_components + 3) / 4);
   const unsigned word_size0 = instr->def.bit_size / 8;
   const unsigned word_size1 = MIN2(word_size0, 4);
   const EVTXDataFormat *const fmt = formats[MIN2(word_size0 - 1, 2)];
   const auto src_const1 = nir_src_as_const_value(instr->src[1]);
   const unsigned offset_in_bytes =
      ((nir_intrinsic_base(instr) + (src_const1 ? src_const1->u32 : 0)) * 4 +
       nir_intrinsic_component(instr)) *
      word_size0;

   assert(nir_src_as_const_value(instr->src[0]) &&
          !nir_src_as_const_value(instr->src[0])->u32 && src_const1 &&
          offset_in_bytes + word_size1 * (num_components - 1) < 65536);

   if (!m_zero_register) {
      m_zero_register = value_factory().temp_register();
      emit_instruction(new AluInstr(op1_mov,
                                    m_zero_register,
                                    value_factory().inline_const(ALU_SRC_0, 0),
                                    AluInstr::write));
   }

   for (unsigned k = 0; k < num_vec4_parts; k += 4) {
      const unsigned comp_idx0 = MIN2(3, num_components - 1 - k);
      auto dest0 = value_factory().dest_vec4_array(instr->def, pin_group, k);

      auto ir0 = new LoadFromBuffer(dest0,
                                    dest_swz[comp_idx0],
                                    m_zero_register,
                                    offset_in_bytes + k * word_size1,
                                    res_id,
                                    nullptr,
                                    fmt[comp_idx0]);

      ir0->set_fetch_flag(LoadFromBuffer::srf_mode);
      ir0->reset_fetch_flag(LoadFromBuffer::format_comp_signed);
      ir0->set_num_format(vtx_nf_int);
      emit_instruction(ir0);
   }

   return true;
}

} // namespace r600
