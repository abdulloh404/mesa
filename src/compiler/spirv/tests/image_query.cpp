/*
 * Copyright © 2026 Ali Milhim
 * SPDX-License-Identifier: MIT
 */
#include "helpers.h"

class ImageQuery : public spirv_test {
protected:
   ImageQuery() { spirv_caps.ImageQuery = true; }
};

TEST_F(ImageQuery, sampled_image_query_size_lod)
{
   /*
    ; Extra arguments for spirv-as --target-env spv1.0

   ; An OpTypeSampledImage value (OpLoad of a
   ; sampler2D) passed directly to OpImageQuerySizeLod.  Invalid per the
   ; SPIR-V spec but accepted by other drivers.
                  OpCapability Shader
                  OpCapability ImageQuery
             %1 = OpExtInstImport "GLSL.std.450"
                  OpMemoryModel Logical GLSL450
                  OpEntryPoint GLCompute %main "main"
                  OpExecutionMode %main LocalSize 1 1 1
                  OpSource GLSL 450
                  OpName %main "main"
                  OpName %tex "tex"
                  OpName %rbuf "Out"
                  OpMemberName %OutBlock 0 "r"
                  OpDecorate %tex Binding 0
                  OpDecorate %tex DescriptorSet 0
                  OpDecorate %_runtimearr_v2int ArrayStride 8
                  OpDecorate %OutBlock Block
                  OpMemberDecorate %OutBlock 0 Offset 0
                  OpDecorate %rbuf Binding 1
                  OpDecorate %rbuf DescriptorSet 0
          %void = OpTypeVoid
             %3 = OpTypeFunction %void
           %int = OpTypeInt 32 1
         %v2int = OpTypeVector %int 2
         %float = OpTypeFloat 32
       %image_t = OpTypeImage %float 2D 0 0 0 1 Unknown
    %sampimg_t = OpTypeSampledImage %image_t
   %_ptr_UniformConstant_sampimg = OpTypePointer UniformConstant %sampimg_t
           %tex = OpVariable %_ptr_UniformConstant_sampimg UniformConstant
         %int_0 = OpConstant %int 0
   %_runtimearr_v2int = OpTypeRuntimeArray %v2int
      %OutBlock = OpTypeStruct %_runtimearr_v2int
   %_ptr_StorageBuffer_OutBlock = OpTypePointer StorageBuffer %OutBlock
           %rbuf = OpVariable %_ptr_StorageBuffer_OutBlock StorageBuffer
   %_ptr_StorageBuffer_v2int = OpTypePointer StorageBuffer %v2int
          %main = OpFunction %void None %3
             %5 = OpLabel
            %15 = OpLoad %sampimg_t %tex
            %16 = OpImageQuerySizeLod %v2int %15 %int_0
            %17 = OpAccessChain %_ptr_StorageBuffer_v2int %rbuf %int_0 %int_0
                  OpStore %17 %16
                  OpReturn
                  OpFunctionEnd
    */
   static const uint32_t words[] = {
      0x07230203, 0x00010000, 0x00070000, 0x00000016, 0x00000000, 0x00020011,
      0x00000001, 0x00020011, 0x00000032, 0x0006000b, 0x00000001, 0x4c534c47,
      0x6474732e, 0x3035342e, 0x00000000, 0x0003000e, 0x00000000, 0x00000001,
      0x0005000f, 0x00000005, 0x00000002, 0x6e69616d, 0x00000000, 0x00060010,
      0x00000002, 0x00000011, 0x00000001, 0x00000001, 0x00000001, 0x00030003,
      0x00000002, 0x000001c2, 0x00040005, 0x00000002, 0x6e69616d, 0x00000000,
      0x00030005, 0x00000003, 0x00786574, 0x00030005, 0x00000004, 0x0074754f,
      0x00040006, 0x00000005, 0x00000000, 0x00000072, 0x00040047, 0x00000003,
      0x00000021, 0x00000000, 0x00040047, 0x00000003, 0x00000022, 0x00000000,
      0x00040047, 0x00000006, 0x00000006, 0x00000008, 0x00030047, 0x00000005,
      0x00000002, 0x00050048, 0x00000005, 0x00000000, 0x00000023, 0x00000000,
      0x00040047, 0x00000004, 0x00000021, 0x00000001, 0x00040047, 0x00000004,
      0x00000022, 0x00000000, 0x00020013, 0x00000007, 0x00030021, 0x00000008,
      0x00000007, 0x00040015, 0x00000009, 0x00000020, 0x00000001, 0x00040017,
      0x0000000a, 0x00000009, 0x00000002, 0x00030016, 0x0000000b, 0x00000020,
      0x00090019, 0x0000000c, 0x0000000b, 0x00000001, 0x00000000, 0x00000000,
      0x00000000, 0x00000001, 0x00000000, 0x0003001b, 0x0000000d, 0x0000000c,
      0x00040020, 0x0000000e, 0x00000000, 0x0000000d, 0x0004003b, 0x0000000e,
      0x00000003, 0x00000000, 0x0004002b, 0x00000009, 0x0000000f, 0x00000000,
      0x0003001d, 0x00000006, 0x0000000a, 0x0003001e, 0x00000005, 0x00000006,
      0x00040020, 0x00000010, 0x0000000c, 0x00000005, 0x0004003b, 0x00000010,
      0x00000004, 0x0000000c, 0x00040020, 0x00000011, 0x0000000c, 0x0000000a,
      0x00050036, 0x00000007, 0x00000002, 0x00000000, 0x00000008, 0x000200f8,
      0x00000012, 0x0004003d, 0x0000000d, 0x00000013, 0x00000003, 0x00050067,
      0x0000000a, 0x00000014, 0x00000013, 0x0000000f, 0x00060041, 0x00000011,
      0x00000015, 0x00000004, 0x0000000f, 0x0000000f, 0x0003003e, 0x00000015,
      0x00000014, 0x000100fd, 0x00010038,
   };

   get_nir(sizeof(words) / sizeof(words[0]), words, MESA_SHADER_COMPUTE);

   nir_tex_instr *tex = find_tex_instr(nir_texop_txs, 0);
   ASSERT_NE(tex, nullptr);

   /* vtn does not keep a sampler deref for this opcode, only the
    * texture deref is present. */
   bool has_texture_deref = false;
   for (unsigned i = 0; i < tex->num_srcs; i++) {
      if (tex->src[i].src_type == nir_tex_src_texture_deref)
         has_texture_deref = true;
   }
   ASSERT_TRUE(has_texture_deref);
}
