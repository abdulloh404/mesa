/*
 * Copyright 2025 LunarG, Inc.
 * Copyright 2025 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "nir_to_msl.h"
#include "vulkan/vulkan_core.h"
#include "msl_private.h"
#include "nir.h"
#include "nir_builder.h"

const char *
get_stage_string(mesa_shader_stage stage)
{
   switch (stage) {
   case MESA_SHADER_VERTEX:
      return "vertex";
   case MESA_SHADER_FRAGMENT:
      return "fragment";
   case MESA_SHADER_COMPUTE:
   case MESA_SHADER_TESS_CTRL:
   case MESA_SHADER_RAYGEN:
   case MESA_SHADER_ANY_HIT:
   case MESA_SHADER_INTERSECTION:
   case MESA_SHADER_CLOSEST_HIT:
   case MESA_SHADER_MISS:
   case MESA_SHADER_CALLABLE:
      return "kernel";
   default:
      assert(0);
      return "";
   }
}

const char *
get_entrypoint_name(nir_shader *shader)
{
   return nir_shader_get_entrypoint(shader)->function->name;
}

static const char *sysval_table[SYSTEM_VALUE_MAX] = {
   [SYSTEM_VALUE_SUBGROUP_SIZE] =
      "uint gl_SubGroupSize [[threads_per_simdgroup]]",
   [SYSTEM_VALUE_SUBGROUP_INVOCATION] =
      "uint gl_SubGroupInvocation [[thread_index_in_simdgroup]]",
   [SYSTEM_VALUE_NUM_SUBGROUPS] =
      "uint gl_NumSubGroups [[simdgroups_per_threadgroup]]",
   [SYSTEM_VALUE_SUBGROUP_ID] =
      "uint gl_SubGroupID [[simdgroup_index_in_threadgroup]]",
   [SYSTEM_VALUE_WORKGROUP_ID] =
      "uint3 gl_WorkGroupID [[threadgroup_position_in_grid]]",
   [SYSTEM_VALUE_LOCAL_INVOCATION_ID] =
      "uint3 gl_LocalInvocationID [[thread_position_in_threadgroup]]",
   [SYSTEM_VALUE_GLOBAL_INVOCATION_ID] =
      "uint3 gl_GlobalInvocationID [[thread_position_in_grid]]",
   [SYSTEM_VALUE_NUM_WORKGROUPS] =
      "uint3 gl_NumWorkGroups [[threadgroups_per_grid]]",
   [SYSTEM_VALUE_LOCAL_INVOCATION_INDEX] =
      "uint gl_LocalInvocationIndex [[thread_index_in_threadgroup]]",
   [SYSTEM_VALUE_VERTEX_ID] = "uint gl_VertexID [[vertex_id]]",
   [SYSTEM_VALUE_INSTANCE_ID] = "uint gl_InstanceID [[instance_id]]",
   [SYSTEM_VALUE_BASE_INSTANCE] = "uint gl_BaseInstance [[base_instance]]",
   [SYSTEM_VALUE_FRAG_COORD] = "float4 gl_FragCoord [[position]]",
   [SYSTEM_VALUE_POINT_COORD] = "float2 gl_PointCoord [[point_coord]]",
   [SYSTEM_VALUE_FRONT_FACE] = "bool gl_FrontFacing [[front_facing]]",
   [SYSTEM_VALUE_LAYER_ID] = "uint gl_Layer [[render_target_array_index]]",
   [SYSTEM_VALUE_SAMPLE_ID] = "uint gl_SampleID [[sample_id]]",
   [SYSTEM_VALUE_SAMPLE_MASK_IN] = "uint gl_SampleMask [[sample_mask]]",
   [SYSTEM_VALUE_PRIMITIVE_ID] = "uint gl_PrimitiveID [[primitive_id]]",
   [SYSTEM_VALUE_AMPLIFICATION_ID_KK] =
      "uint mtl_AmplificationID [[amplification_id]]",
   [SYSTEM_VALUE_FIRST_VERTEX] = "uint gl_FirstVertex [[base_vertex]]",
   [SYSTEM_VALUE_RAY_LAUNCH_ID] =
      "uint3 gl_RayLaunchIDEXT [[thread_position_in_grid]]",
   [SYSTEM_VALUE_RAY_LAUNCH_SIZE] =
      "uint3 gl_RayLaunchSizeEXT [[threads_per_grid]]",
   [SYSTEM_VALUE_RAY_WORLD_ORIGIN] =
      "float3 gl_RayWorldOriginEXT [[ray_origin]]",
   [SYSTEM_VALUE_RAY_WORLD_DIRECTION] =
      "float3 gl_RayWorldDirectionEXT [[ray_direction]]",
   [SYSTEM_VALUE_RAY_OBJECT_ORIGIN] =
      "float3 gl_RayObjectOriginEXT [[ray_object_origin]]",
   [SYSTEM_VALUE_RAY_OBJECT_DIRECTION] =
      "float3 gl_RayObjectDirectionEXT [[ray_object_direction]]",
   [SYSTEM_VALUE_RAY_T_MIN] = "float gl_RayTminEXT [[min_distance]]",
   [SYSTEM_VALUE_RAY_T_MAX] = "float gl_RayTmaxEXT [[max_distance]]",
   [SYSTEM_VALUE_RAY_OBJECT_TO_WORLD] =
      "float4x4 gl_RayObjectToWorldEXT [[ray_object_to_world]]",
   [SYSTEM_VALUE_RAY_WORLD_TO_OBJECT] =
      "float4x4 gl_RayWorldToObjectEXT [[ray_world_to_object]]",
   [SYSTEM_VALUE_RAY_HIT_KIND] = "uint gl_RayHitKindEXT [[ray_hit_kind]]",
   [SYSTEM_VALUE_RAY_FLAGS] = "uint gl_RayFlagsEXT [[ray_flags]]",
   [SYSTEM_VALUE_RAY_GEOMETRY_INDEX] =
      "uint gl_RayGeometryIndexEXT [[ray_geometry_index]]",
   [SYSTEM_VALUE_RAY_INSTANCE_CUSTOM_INDEX] =
      "uint gl_RayInstanceCustomIndexEXT [[ray_instance_custom_index]]",
   [SYSTEM_VALUE_CULL_MASK] = "uint gl_CullMaskEXT [[cull_mask]]",
   [SYSTEM_VALUE_RAY_TRIANGLE_VERTEX_POSITIONS] =
      "float3 gl_RayTriangleVertexPositionsEXT [[ray_triangle_vertex_positions]]",
   /* These are functions and not shader input variables */
   [SYSTEM_VALUE_HELPER_INVOCATION] = "",
};
static const char *sysval_sample_mask_in_post_depth_coverage =
   "uint gl_SampleMask [[sample_mask, post_depth_coverage]]";

static void
emit_sysvals(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   bool is_frag_with_post_depth_coverage =
      ctx->shader->info.stage == MESA_SHADER_FRAGMENT &&
      ctx->shader->info.fs.post_depth_coverage;

   unsigned i;
   BITSET_FOREACH_SET(i, shader->info.system_values_read, SYSTEM_VALUE_MAX) {
      const char *sysval;
      if (is_frag_with_post_depth_coverage && i == SYSTEM_VALUE_SAMPLE_MASK_IN)
         sysval = sysval_sample_mask_in_post_depth_coverage;
      else
         sysval = sysval_table[i];

      assert(sysval);
      P_IND(ctx, "%s,\n", sysval);
   }
}

static const char *sysval_table_no_attr[SYSTEM_VALUE_MAX] = {
   [SYSTEM_VALUE_SUBGROUP_SIZE] = "uint gl_SubGroupSize",
   [SYSTEM_VALUE_SUBGROUP_INVOCATION] = "uint gl_SubGroupInvocation",
   [SYSTEM_VALUE_NUM_SUBGROUPS] = "uint gl_NumSubGroups",
   [SYSTEM_VALUE_SUBGROUP_ID] = "uint gl_SubGroupID",
   [SYSTEM_VALUE_WORKGROUP_ID] = "uint3 gl_WorkGroupID",
   [SYSTEM_VALUE_LOCAL_INVOCATION_ID] = "uint3 gl_LocalInvocationID",
   [SYSTEM_VALUE_GLOBAL_INVOCATION_ID] = "uint3 gl_GlobalInvocationID",
   [SYSTEM_VALUE_NUM_WORKGROUPS] = "uint3 gl_NumWorkGroups",
   [SYSTEM_VALUE_LOCAL_INVOCATION_INDEX] = "uint gl_LocalInvocationIndex",
   [SYSTEM_VALUE_VERTEX_ID] = "uint gl_VertexID",
   [SYSTEM_VALUE_INSTANCE_ID] = "uint gl_InstanceID",
   [SYSTEM_VALUE_BASE_INSTANCE] = "uint gl_BaseInstance",
   [SYSTEM_VALUE_FRAG_COORD] = "float4 gl_FragCoord",
   [SYSTEM_VALUE_POINT_COORD] = "float2 gl_PointCoord",
   [SYSTEM_VALUE_FRONT_FACE] = "bool gl_FrontFacing",
   [SYSTEM_VALUE_LAYER_ID] = "uint gl_Layer",
   [SYSTEM_VALUE_SAMPLE_ID] = "uint gl_SampleID",
   [SYSTEM_VALUE_SAMPLE_MASK_IN] = "uint gl_SampleMask",
   [SYSTEM_VALUE_AMPLIFICATION_ID_KK] = "uint mtl_AmplificationID",
   [SYSTEM_VALUE_RAY_LAUNCH_ID] = "uint3 gl_RayLaunchIDEXT",
   [SYSTEM_VALUE_RAY_LAUNCH_SIZE] = "uint3 gl_RayLaunchSizeEXT",
   [SYSTEM_VALUE_RAY_WORLD_ORIGIN] = "float3 gl_RayWorldOriginEXT",
   [SYSTEM_VALUE_RAY_WORLD_DIRECTION] = "float3 gl_RayWorldDirectionEXT",
   [SYSTEM_VALUE_RAY_OBJECT_ORIGIN] = "float3 gl_RayObjectOriginEXT",
   [SYSTEM_VALUE_RAY_OBJECT_DIRECTION] = "float3 gl_RayObjectDirectionEXT",
   [SYSTEM_VALUE_RAY_T_MIN] = "float gl_RayTminEXT",
   [SYSTEM_VALUE_RAY_T_MAX] = "float gl_RayTmaxEXT",
   [SYSTEM_VALUE_RAY_OBJECT_TO_WORLD] = "float4x4 gl_RayObjectToWorldEXT",
   [SYSTEM_VALUE_RAY_WORLD_TO_OBJECT] = "float4x4 gl_RayWorldToObjectEXT",
   [SYSTEM_VALUE_RAY_HIT_KIND] = "uint gl_RayHitKindEXT",
   [SYSTEM_VALUE_RAY_FLAGS] = "uint gl_RayFlagsEXT",
   [SYSTEM_VALUE_RAY_GEOMETRY_INDEX] = "uint gl_RayGeometryIndexEXT",
   [SYSTEM_VALUE_RAY_INSTANCE_CUSTOM_INDEX] =
      "uint gl_RayInstanceCustomIndexEXT",
   [SYSTEM_VALUE_CULL_MASK] = "uint gl_CullMaskEXT",
   [SYSTEM_VALUE_RAY_TRIANGLE_VERTEX_POSITIONS] =
      "float3 gl_RayTriangleVertexPositionsEXT",
   /* These are functions and not shader input variables */
   [SYSTEM_VALUE_HELPER_INVOCATION] = "",
};

static void
emit_sysvals_no_attributes(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   unsigned i;
   BITSET_FOREACH_SET(i, shader->info.system_values_read, SYSTEM_VALUE_MAX) {
      assert(sysval_table_no_attr[i]);
      if (sysval_table_no_attr[i] && sysval_table_no_attr[i][0])
         P_IND(ctx, "%s,\n", sysval_table_no_attr[i]);
   }
}

void
emit_inputs(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   switch (shader->info.stage) {
   case MESA_SHADER_FRAGMENT:
      P_IND(ctx, "FragmentIn in [[stage_in]],\n");
      break;
   case MESA_SHADER_INTERSECTION: // ?
   case MESA_SHADER_ANY_HIT:      // ?
      P_IND(ctx, "thread kk_ray_context &rt_ctx [[payload]],\n");
      break;
   default:
      break;
   }
   P_IND(ctx, "constant Buffer &buf0 [[buffer(0)]],\n");
   /* Add IFT for ray tracing shaders */
   if (shader->info.stage == MESA_SHADER_RAYGEN ||
       shader->info.stage == MESA_SHADER_CLOSEST_HIT ||
       shader->info.stage == MESA_SHADER_MISS ||
       shader->info.stage == MESA_SHADER_INTERSECTION ||
       shader->info.stage == MESA_SHADER_CALLABLE ||
       shader->info.stage == MESA_SHADER_ANY_HIT) {
      P_IND(ctx, "constant SamplerTable &sampler_table [[buffer(1)]],\n");
      P_IND(
         ctx,
         "intersection_function_table<triangle_data, instancing, world_space_data> _kk_ift [[buffer(2)]]\n");
   } else if (ctx->uses_per_draw_data) {
      P_IND(ctx, "constant SamplerTable &sampler_table [[buffer(1)]],\n");
      P_IND(ctx, "constant Buffer &per_draw [[buffer(2)]]\n");
   } else {
      P_IND(ctx, "constant SamplerTable &sampler_table [[buffer(1)]]\n");
   }
}

const char *
output_type(nir_shader *shader)
{
   switch (shader->info.stage) {
   case MESA_SHADER_VERTEX:
      return "VertexOut";
   case MESA_SHADER_FRAGMENT:
      return "FragmentOut";
   case MESA_SHADER_INTERSECTION:
      return "BoundingBoxIntersection";
   default:
      return "void";
   }
}

void
emit_local_vars(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   if (mesa_shader_stage_is_rt(shader->info.stage)) {
      // we'll use context scratch
      return;
   }
   if (shader->info.shared_size) {
      P_IND(ctx, "threadgroup char shared_data[%d];\n",
            shader->info.shared_size);
   }
   if (shader->scratch_size) {
      /* KK_WORKAROUND_1 */
      if (ctx->disabled_workarounds & BITFIELD64_BIT(1)) {
         P_IND(ctx, "uchar scratch[%d];\n", shader->scratch_size);
      } else {
         P_IND(ctx, "uchar scratch[%d] = {0};\n", shader->scratch_size);
      }
   }
}

static bool
is_register(nir_def *def)
{
   return ((nir_def_is_intrinsic(def)) &&
           (nir_def_as_intrinsic(def)->intrinsic == nir_intrinsic_load_reg));
}

static void
writemask_to_msl(struct nir_to_msl_ctx *ctx, unsigned write_mask,
                 unsigned num_components)
{
   if (num_components != util_bitcount(write_mask)) {
      P(ctx, ".");
      for (unsigned i = 0; i < num_components; i++)
         if ((write_mask >> i) & 1)
            P(ctx, "%c", "xyzw"[i]);
   }
}

static void
src_to_msl(struct nir_to_msl_ctx *ctx, nir_src *src)
{
   /* Pointer types cannot use as_type casting */
   const char *bitcast = msl_bitcast_for_src(ctx->types, src);
   if (nir_src_is_const(*src)) {
      msl_src_as_const(ctx, src);
      return;
   }
   if (nir_src_is_undef(*src)) {
      if (src->ssa->num_components == 1) {
         P(ctx, "00");
      } else {
         P(ctx, "%s(", msl_type_for_src(ctx->types, src));
         for (int i = 0; i < src->ssa->num_components; i++) {
            if (i)
               P(ctx, ", ");
            P(ctx, "00");
         }
         P(ctx, ")");
      }
      return;
   }

   if (bitcast)
      P(ctx, "as_type<%s>(", bitcast);
   if (is_register(src->ssa)) {
      nir_intrinsic_instr *instr = nir_def_as_intrinsic(src->ssa);
      if (src->ssa->bit_size != 1u) {
         P(ctx, "as_type<%s>(r%d)", msl_type_for_def(ctx->types, src->ssa),
           instr->src[0].ssa->index);
      } else {
         P(ctx, "%s(r%d)", msl_type_for_def(ctx->types, src->ssa),
           instr->src[0].ssa->index);
      }
   } else if (nir_src_is_const(*src)) {
      msl_src_as_const(ctx, src);
   } else {
      P(ctx, "t%d", src->ssa->index);
   }
   if (bitcast)
      P(ctx, ")");
}

static void
alu_src_to_msl(struct nir_to_msl_ctx *ctx, nir_alu_instr *instr, int srcn)
{
   nir_alu_src *src = &instr->src[srcn];
   src_to_msl(ctx, &src->src);
   if (!nir_alu_has_trivial_src(instr, srcn) &&
       src->src.ssa->num_components > 1) {
      int num_components = nir_src_num_components(src->src);
      assert(num_components <= 4);

      P(ctx, ".");
      for (int i = 0; i < NIR_MAX_VEC_COMPONENTS; i++) {
         if (!nir_alu_instr_channel_used(instr, srcn, i))
            continue;
         P(ctx, "%c", "xyzw"[src->swizzle[i]]);
      }
   }
}

static void
alu_funclike(struct nir_to_msl_ctx *ctx, nir_alu_instr *instr, const char *name)
{
   const nir_op_info *info = &nir_op_infos[instr->op];
   P(ctx, "%s(", name);
   for (int i = 0; i < info->num_inputs; i++) {
      alu_src_to_msl(ctx, instr, i);
      if (i < info->num_inputs - 1)
         P(ctx, ", ");
   }
   P(ctx, ")");
}

static void
alu_funclike_precise(struct nir_to_msl_ctx *ctx, nir_alu_instr *instr,
                     const char *name)
{
   /* Metal's precise:: functions are fp32 only */
   if (instr->def.bit_size == 32 && (nir_alu_instr_is_inf_preserve(instr) ||
                                     nir_alu_instr_is_nan_preserve(instr)))
      P(ctx, "precise::");

   alu_funclike(ctx, instr, name);
}

#define ALU_BINOP(op)                                                          \
   do {                                                                        \
      alu_src_to_msl(ctx, instr, 0);                                           \
      P(ctx, " %s ", op);                                                      \
      alu_src_to_msl(ctx, instr, 1);                                           \
   } while (0)

static void
alu_fcmp_to_msl(struct nir_to_msl_ctx *ctx, nir_alu_instr *instr,
                const char *op)
{
   /* KK_WORKAROUND_14 Since comparison operations must always preserve NANs,
    * this is always applied */
   if (!(ctx->disabled_workarounds & BITFIELD64_BIT(14))) {
      /* fneu is unordered (true on NaN), the others are ordered. */
      bool ordered = instr->op != nir_op_fneu;
      for (unsigned i = 0; i < 2; i++) {
         P(ctx, ordered ? "!isnan(" : "isnan(");
         alu_src_to_msl(ctx, instr, i);
         P(ctx, ordered ? ") && " : ") || ");
      }
   }
   ALU_BINOP(op);
}

static void
alu_to_msl(struct nir_to_msl_ctx *ctx, nir_alu_instr *instr)
{
   switch (instr->op) {
   case nir_op_isign:
      alu_src_to_msl(ctx, instr, 0);
      P(ctx, " == 0 ? 0.0 : ((");
      alu_src_to_msl(ctx, instr, 0);
      P(ctx, " < 0) ? -1 : 1)");
      break;
   case nir_op_iadd:
   case nir_op_fadd:
      ALU_BINOP("+");
      break;
   case nir_op_uadd_sat:
   case nir_op_iadd_sat:
      alu_funclike(ctx, instr, "addsat");
      break;
   case nir_op_isub:
   case nir_op_fsub:
      ALU_BINOP("-");
      break;
   case nir_op_imul:
   case nir_op_fmul:
      if (!(ctx->disabled_workarounds & BITFIELD64_BIT(14)) &&
          (nir_alu_instr_is_inf_preserve(instr) ||
           nir_alu_instr_is_nan_preserve(instr)))
         P(ctx, "!&buf0.contents[0] ? 1 : ")
      ALU_BINOP("*");
      break;
   case nir_op_idiv:
   case nir_op_udiv:
   case nir_op_fdiv:
      ALU_BINOP("/");
      break;
   case nir_op_irem:
      ALU_BINOP("%");
      break;
   case nir_op_ishl:
      ALU_BINOP("<<");
      break;
   case nir_op_ishr:
   case nir_op_ushr:
      ALU_BINOP(">>");
      break;
   case nir_op_ige:
   case nir_op_uge:
      ALU_BINOP(">=");
      break;
   case nir_op_fge:
      alu_fcmp_to_msl(ctx, instr, ">=");
      break;
   case nir_op_ilt:
   case nir_op_ult:
      ALU_BINOP("<");
      break;
   case nir_op_flt:
      alu_fcmp_to_msl(ctx, instr, "<");
      break;
   case nir_op_iand:
      ALU_BINOP("&");
      break;
   case nir_op_ior:
      ALU_BINOP("|");
      break;
   case nir_op_ixor:
      ALU_BINOP("^");
      break;
   case nir_op_bitfield_insert:
      alu_funclike(ctx, instr, "insert_bits");
      break;
   case nir_op_ibitfield_extract:
   case nir_op_ubitfield_extract:
      alu_funclike(ctx, instr, "extract_bits");
      break;
   case nir_op_bitfield_reverse:
      alu_funclike(ctx, instr, "reverse_bits");
      break;
   case nir_op_bit_count:
      alu_funclike(ctx, instr, "popcount");
      break;
   case nir_op_uclz:
      alu_funclike(ctx, instr, "clz");
      break;
   case nir_op_ieq:
      ALU_BINOP("==");
      break;
   case nir_op_feq:
      /* "x == x" is a special case checking for non-NANs */
      if (nir_alu_srcs_equal(instr, instr, 0, 1)) {
         P(ctx, "!isnan(");
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, ")");
      } else
         alu_fcmp_to_msl(ctx, instr, "==");
      break;
   case nir_op_ine:
      ALU_BINOP("!=");
      break;
   case nir_op_fneu:
      /* "x != x" is a special case checking for NANs */
      if (nir_alu_srcs_equal(instr, instr, 0, 1)) {
         P(ctx, "isnan(");
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, ")");
      } else
         alu_fcmp_to_msl(ctx, instr, "!=");
      break;
   case nir_op_umax:
   case nir_op_imax:
      alu_funclike(ctx, instr, "max");
      break;
   case nir_op_umin:
   case nir_op_imin:
      alu_funclike(ctx, instr, "min");
      break;
   case nir_op_umod:
   case nir_op_imod:
      ALU_BINOP("%");
      break;
   case nir_op_imul_high:
   case nir_op_umul_high:
      alu_funclike(ctx, instr, "mulhi");
      break;
   case nir_op_usub_sat:
      alu_funclike(ctx, instr, "subsat");
      break;
   case nir_op_fsat:
      alu_funclike(ctx, instr, "saturate");
      break;
   /* Functions from <metal_relational> */
   case nir_op_fisfinite:
      alu_funclike(ctx, instr, "isfinite");
      break;
   case nir_op_fisnormal:
      alu_funclike(ctx, instr, "isnormal");
      break;
   /* Functions from <metal_math> */
   case nir_op_iabs:
   case nir_op_fabs:
      alu_funclike_precise(ctx, instr, "abs");
      break;
   case nir_op_fceil:
      alu_funclike_precise(ctx, instr, "ceil");
      break;
   case nir_op_fcos:
      alu_funclike_precise(ctx, instr, "cos");
      break;
   case nir_op_fdot2:
   case nir_op_fdot3:
   case nir_op_fdot4:
      alu_funclike(ctx, instr, "dot");
      break;
   case nir_op_fexp2:
      alu_funclike_precise(ctx, instr, "exp2");
      break;
   case nir_op_ffloor:
      alu_funclike_precise(ctx, instr, "floor");
      break;
   case nir_op_ffma:
      alu_funclike_precise(ctx, instr, "fma");
      break;
   case nir_op_ffract:
      /* Metal's fract returns values [0, 1] disregarding INFs and NANs */
      if (nir_alu_instr_is_inf_preserve(instr) ||
          nir_alu_instr_is_nan_preserve(instr)) {
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, " - ");
         alu_funclike(ctx, instr, "floor");
      } else
         alu_funclike(ctx, instr, "fract");
      break;
   case nir_op_flog2:
      alu_funclike_precise(ctx, instr, "log2");
      break;
   case nir_op_flrp:
      /* Metal defines mix as "a + (b – a) * c" OR "a * (1 - c) + b * c". The
       * former preserves signed zeroes while the latter does for cases like
       * a = b = c = -0.0f
       *
       * former: b - a       = (-0) + (+0) = +0
       *         c * (b - a) = (-0) * (+0) = -0
       *         a + (-0)    = (-0) + (-0) = -0
       *
       * latter: a * (1 - c) = (-0) *  1   = -0
       *         b * c       = (-0) * (-0) = +0
       *         (-0) + (+0)               = +0
       *
       * This means that we need to manually do the lerp when we have to
       * preserve signed zeroes...
       *
       * Test that caught the issue:
       * dEQP-VK.spirv_assembly.instruction.compute.float_controls2.fp*.input_args.reflect_testedWithout_NSZ_arg1_minusZero_arg2_one_res_minusZero_*
       */
      if (nir_alu_instr_is_signed_zero_preserve(instr) ||
          nir_alu_instr_is_inf_preserve(instr) ||
          nir_alu_instr_is_nan_preserve(instr)) {
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, " + (");
         alu_src_to_msl(ctx, instr, 1);
         P(ctx, " - ");
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, ") * (");
         if (!(ctx->disabled_workarounds & BITFIELD64_BIT(14)) &&
             (nir_alu_instr_is_inf_preserve(instr) ||
              nir_alu_instr_is_nan_preserve(instr)))
            P(ctx, "!&buf0.contents[0] ? 1 : ")
         alu_src_to_msl(ctx, instr, 2);
         P(ctx, ")");
      } else {
         alu_funclike(ctx, instr, "mix");
      }
      break;
   case nir_op_fmax:
   case nir_op_fmin: {
      /* Metal does not preserve signed zeroes for min/max, do that ourselves
       * by convertin min(x, y) to:
       * "x == y ? as_type<floatT>(uintT(as_type<uintT>(x) | as_type<uintT>(y)))
       *         : fmin(x, y)"
       * and max(x, y) to:
       * "x == y ? as_type<floatT>(uintT(as_type<uintT>(x) & as_type<uintT>(y)))
       *         : fmax(x, y)"
       *
       * The "uintT(bitwise OR/AND)" is needed otherwise Metal will promote the
       * value to int which then won't be able to demote for 16-bit values...
       */
      const bool is_min = instr->op == nir_op_fmin;
      if (nir_alu_instr_is_signed_zero_preserve(instr)) {
         const char *ftype = msl_type_for_def(ctx->types, &instr->def);
         const char *utype = msl_uint_type(instr->def.bit_size, 1);
         alu_fcmp_to_msl(ctx, instr, "==");
         P(ctx, " ? as_type<%s>(%s(as_type<%s>(", ftype, utype, utype);
         alu_src_to_msl(ctx, instr, 0);
         P(ctx, ") %s as_type<%s>(", is_min ? "|" : "&", utype);
         alu_src_to_msl(ctx, instr, 1);
         P(ctx, "))) : ");
      }
      alu_funclike_precise(ctx, instr, is_min ? "fmin" : "fmax");
      break;
   }
   case nir_op_frem:
      alu_funclike_precise(ctx, instr, "fmod");
      break;
   case nir_op_fpow:
      alu_funclike_precise(ctx, instr, "pow");
      break;
   case nir_op_fround_even:
      alu_funclike(ctx, instr, "rint");
      break;
   case nir_op_frsq:
      alu_funclike_precise(ctx, instr, "rsqrt");
      break;
   case nir_op_fsign:
      alu_funclike(ctx, instr, "sign");
      break;
   case nir_op_fsqrt:
      alu_funclike_precise(ctx, instr, "sqrt");
      break;
   case nir_op_fsin:
      alu_funclike_precise(ctx, instr, "sin");
      break;
   case nir_op_ldexp:
      alu_funclike_precise(ctx, instr, "ldexp");
      break;
   case nir_op_ftrunc:
      alu_funclike(ctx, instr, "trunc");
      break;
   case nir_op_pack_snorm_4x8:
      alu_funclike(ctx, instr, "pack_float_to_snorm4x8");
      break;
   case nir_op_pack_unorm_4x8:
      alu_funclike(ctx, instr, "pack_float_to_unorm4x8");
      break;
   case nir_op_pack_snorm_2x16:
      alu_funclike(ctx, instr, "pack_float_to_snorm2x16");
      break;
   case nir_op_pack_unorm_2x16:
      alu_funclike(ctx, instr, "pack_float_to_unorm2x16");
      break;
   case nir_op_unpack_snorm_4x8:
      alu_funclike(ctx, instr, "unpack_snorm4x8_to_float");
      break;
   case nir_op_unpack_unorm_4x8:
      alu_funclike(ctx, instr, "unpack_unorm4x8_to_float");
      break;
   case nir_op_unpack_snorm_2x16:
      alu_funclike(ctx, instr, "unpack_snorm2x16_to_float");
      break;
   case nir_op_unpack_unorm_2x16:
      alu_funclike(ctx, instr, "unpack_unorm2x16_to_float");
      break;
   case nir_op_vec2:
   case nir_op_vec3:
   case nir_op_vec4:
   case nir_op_b2b1:
   case nir_op_b2b32:
   case nir_op_b2i8:
   case nir_op_b2i16:
   case nir_op_b2i32:
   case nir_op_b2i64:
   case nir_op_b2f16:
   case nir_op_i2f16:
   case nir_op_u2f16:
   case nir_op_i2f32:
   case nir_op_u2f32:
   case nir_op_i2i8:
   case nir_op_i2i16:
   case nir_op_i2i32:
   case nir_op_i2i64:
   case nir_op_f2i8:
   case nir_op_f2i16:
   case nir_op_f2i32:
   case nir_op_f2i64:
   case nir_op_f2u8:
   case nir_op_f2u16:
   case nir_op_f2u32:
   case nir_op_f2u64:
   case nir_op_u2u8:
   case nir_op_u2u16:
   case nir_op_u2u32:
   case nir_op_u2u64:
   case nir_op_f2f16:
   case nir_op_f2f16_rtne:
   case nir_op_f2f32:
      alu_funclike(ctx, instr, msl_type_for_def(ctx->types, &instr->def));
      break;
   case nir_op_frcp:
      P(ctx, "1/");
      alu_src_to_msl(ctx, instr, 0);
      break;
   case nir_op_inot:
      if (instr->src[0].src.ssa->bit_size == 1) {
         P(ctx, "!");
      } else {
         P(ctx, "~");
      }
      alu_src_to_msl(ctx, instr, 0);
      break;
   case nir_op_ineg:
   case nir_op_fneg:
      P(ctx, "-");
      alu_src_to_msl(ctx, instr, 0);
      break;
   case nir_op_mov:
      alu_src_to_msl(ctx, instr, 0);
      break;
   case nir_op_b2f32:
      alu_src_to_msl(ctx, instr, 0);
      P(ctx, " ? 1.0 : 0.0");
      break;
   case nir_op_bcsel:
      /* KK_WORKAROUND_10 All shaders will have buf0 bound */
      if (!(ctx->disabled_workarounds & BITFIELD_BIT(10)) &&
          ctx->shader->info.stage == MESA_SHADER_COMPUTE)
         P(ctx, "(ulong)&buf0.contents[0] && ");
      alu_src_to_msl(ctx, instr, 0);
      P(ctx, " ? ");
      alu_src_to_msl(ctx, instr, 1);
      P(ctx, " : ");
      alu_src_to_msl(ctx, instr, 2);
      break;
   default:
      P(ctx, "ALU %s", nir_op_infos[instr->op].name);
   }
}

#undef ALU_BINOP

static const char *
texture_dim(enum glsl_sampler_dim dim)
{
   switch (dim) {
   case GLSL_SAMPLER_DIM_1D:
      return "1d";
   case GLSL_SAMPLER_DIM_2D:
      return "2d";
   case GLSL_SAMPLER_DIM_3D:
      return "3d";
   case GLSL_SAMPLER_DIM_CUBE:
      return "cube";
   case GLSL_SAMPLER_DIM_BUF:
      return "_buffer";
   case GLSL_SAMPLER_DIM_MS:
      return "2d_ms";
   default:
      fprintf(stderr, "Bad texture dim %d\n", dim);
      assert(!"Bad texture dimension");
      return "BAD";
   }
}

static const char *
tex_type_name(nir_alu_type ty)
{
   switch (ty) {
   case nir_type_int16:
      return "short";
   case nir_type_int32:
      return "int";
   case nir_type_uint16:
      return "ushort";
   case nir_type_uint32:
      return "uint";
   case nir_type_float16:
      return "half";
   case nir_type_float32:
      return "float";
   default:
      return "BAD";
   }
}

static bool
instrinsic_needs_dest_type(nir_intrinsic_instr *instr)
{
   const nir_intrinsic_info *info = &nir_intrinsic_infos[instr->intrinsic];
   nir_intrinsic_op op = instr->intrinsic;
   if (op == nir_intrinsic_decl_reg || op == nir_intrinsic_load_reg ||
       /* Atomic swaps have a custom codegen */
       op == nir_intrinsic_global_atomic_swap ||
       op == nir_intrinsic_shared_atomic_swap ||
       op == nir_intrinsic_bindless_image_atomic_swap)
      return false;
   return info->has_dest;
}

static const char *
msl_pipe_format_to_msl_type(enum pipe_format format)
{
   switch (format) {
   case PIPE_FORMAT_R16_FLOAT:
      return "half";
   case PIPE_FORMAT_R32_FLOAT:
      return "float";
   case PIPE_FORMAT_R8_UINT:
      return "uchar";
   case PIPE_FORMAT_R16_UINT:
      return "ushort";
   case PIPE_FORMAT_R32_UINT:
      return "uint";
   case PIPE_FORMAT_R64_UINT:
      return "unsigned long";
   case PIPE_FORMAT_R8_SINT:
      return "char";
   case PIPE_FORMAT_R16_SINT:
      return "short";
   case PIPE_FORMAT_R32_SINT:
      return "int";
   case PIPE_FORMAT_R64_SINT:
      return "long";
   default:
      assert(0);
      return "";
   }
}

static const char *
component_str(uint8_t num_components)
{
   switch (num_components) {
   default:
   case 1:
      return "";
   case 2:
      return "2";
   case 3:
      return "3";
   case 4:
      return "4";
   }
}

static void
round_src_component_to_uint(struct nir_to_msl_ctx *ctx, nir_src *src,
                            char component)
{
   bool is_float = msl_src_is_float(ctx, src);
   if (is_float) {
      P(ctx, "uint(max(int(rint(");
   }
   src_to_msl(ctx, src);
   P(ctx, ".%c", component);
   if (is_float) {
      P(ctx, ")), int(0)))");
   }
}

static void
texture_src_coord_swizzle(struct nir_to_msl_ctx *ctx, nir_src *coord,
                          uint32_t num_components, bool is_cube, bool is_array)
{
   src_to_msl(ctx, coord);

   uint32_t coord_components =
      num_components - (uint32_t)is_array - (uint32_t)is_cube;
   if (coord_components < coord->ssa->num_components) {
      const char *swizzle = "xyzw";
      uint32_t i = 0;
      P(ctx, ".");
      for (i = 0; i < coord_components; i++)
         P(ctx, "%c", swizzle[i]);

      if (is_cube) {
         P(ctx, ", ");
         round_src_component_to_uint(ctx, coord, swizzle[i++]);
      }
      if (is_array) {
         P(ctx, ", ");
         round_src_component_to_uint(ctx, coord, swizzle[i++]);
      }
   }
}

static void
image_coord_swizzle(struct nir_to_msl_ctx *ctx, nir_intrinsic_instr *instr)
{
   unsigned comps = 0;
   bool is_array = nir_intrinsic_image_array(instr);
   bool is_cube = false;
   switch (nir_intrinsic_image_dim(instr)) {
   case GLSL_SAMPLER_DIM_BUF:
   case GLSL_SAMPLER_DIM_1D:
      comps = 1;
      break;
   case GLSL_SAMPLER_DIM_2D:
   case GLSL_SAMPLER_DIM_MS:
      comps = 2;
      break;
   case GLSL_SAMPLER_DIM_3D:
      comps = 3;
      break;
   case GLSL_SAMPLER_DIM_CUBE:
      comps = 3;
      is_cube = true;
      break;
   default:
      assert(!"Bad dimension for image");
      break;
   }
   if (is_array)
      comps += 1;

   texture_src_coord_swizzle(ctx, &instr->src[1], comps, is_cube, is_array);
}

/* Non-packed types have stricter alignment requirements that packed types.
 * This helps us build a packed format for storage.
 */
static void
src_to_packed(struct nir_to_msl_ctx *ctx, nir_src *src, const char *type,
              uint32_t component_count)
{
   if (component_count == 1) {
      P(ctx, "%s(", type);
   } else {
      P(ctx, "packed_%s(", type);
   }
   src_to_msl(ctx, src);
   P(ctx, ")");
}

/* Non-packed types have stricter alignment requirements that packed types.
 * This helps us cast the pointer to a packed type and then it builds the
 * non-packed type for Metal usage.
 */
static void
src_to_packed_load(struct nir_to_msl_ctx *ctx, nir_src *src,
                   const char *addressing, const char *type,
                   uint32_t component_count)
{
   if (component_count == 1) {
      P(ctx, "*(%s %s*)(", addressing, type);
   } else {
      P(ctx, "%s(*(%s packed_%s*)", type, addressing, type);
   }
   src_to_msl(ctx, src);
   P(ctx, ")");
}

/* Non-packed types have stricter alignment requirements that packed types.
 * This helps us cast the pointer to a packed type and then it builds the
 * non-packed type for Metal usage.
 */
static void
src_to_packed_load_offset(struct nir_to_msl_ctx *ctx, nir_src *src,
                          nir_src *offset, const char *addressing,
                          const char *type, uint32_t component_count)
{
   if (component_count == 1) {
      P(ctx, "*(%s %s*)((", addressing, type);
   } else {
      P(ctx, "%s(*(%s packed_%s*)(", type, addressing, type);
   }
   src_to_msl(ctx, src);
   P(ctx, " + ");
   src_to_msl(ctx, offset);
   P(ctx, "))");
}

/* Non-packed types have stricter alignment requirements that packed types.
 * This helps us cast the pointer to a packed type for storage.
 */
static void
src_to_packed_store(struct nir_to_msl_ctx *ctx, nir_src *src,
                    const char *addressing, const char *type,
                    uint32_t num_components)
{
   if (num_components == 1) {
      P_IND(ctx, "(*(%s %s*)", addressing, type);
   } else {
      P_IND(ctx, "(*(%s packed_%s*)", addressing, type);
   }
   src_to_msl(ctx, src);
   P(ctx, ")");
}

static const char *
atomic_op_to_msl(nir_atomic_op op)
{
   switch (op) {
   case nir_atomic_op_iadd:
   case nir_atomic_op_fadd:
      return "atomic_fetch_add";
   case nir_atomic_op_umin:
   case nir_atomic_op_imin:
   case nir_atomic_op_fmin:
      return "atomic_fetch_min";
   case nir_atomic_op_umax:
   case nir_atomic_op_imax:
   case nir_atomic_op_fmax:
      return "atomic_fetch_max";
   case nir_atomic_op_iand:
      return "atomic_fetch_and";
   case nir_atomic_op_ior:
      return "atomic_fetch_or";
   case nir_atomic_op_ixor:
      return "atomic_fetch_xor";
   case nir_atomic_op_xchg:
      return "atomic_exchange";
   case nir_atomic_op_cmpxchg:
   case nir_atomic_op_fcmpxchg:
      return "atomic_compare_exchange_weak";
   default:
      UNREACHABLE("Unhandled atomic op");
   }
}

static void
atomic_to_msl(struct nir_to_msl_ctx *ctx, nir_intrinsic_instr *instr,
              const char *scope, bool shared)
{
   const char *atomic_op = atomic_op_to_msl(nir_intrinsic_atomic_op(instr));
   const char *mem_order = "memory_order_relaxed";

   P(ctx, "%s_explicit((%s atomic_%s*)", atomic_op, scope,
     msl_type_for_def(ctx->types, &instr->def));
   if (shared)
      P(ctx, "&shared_data[");
   src_to_msl(ctx, &instr->src[0]);
   if (shared)
      P(ctx, "]");
   P(ctx, ", ");
   src_to_msl(ctx, &instr->src[1]);
   P(ctx, ", %s", mem_order);
   P(ctx, ");\n");
}

static void
atomic_swap_to_msl(struct nir_to_msl_ctx *ctx, nir_intrinsic_instr *instr,
                   const char *scope, bool shared)
{
   const char *atomic_op = atomic_op_to_msl(nir_intrinsic_atomic_op(instr));
   const char *mem_order = "memory_order_relaxed";
   const char *type = msl_type_for_def(ctx->types, &instr->def);

   P_IND(ctx, "%s ta%d = ", type, instr->def.index);
   src_to_msl(ctx, &instr->src[1]);
   P(ctx, "; %s_explicit((%s atomic_%s*)", atomic_op, scope, type);
   if (shared)
      P(ctx, "&shared_data[");
   src_to_msl(ctx, &instr->src[0]);
   if (shared)
      P(ctx, "]");
   P(ctx, ", ");
   P(ctx, "&ta%d, ", instr->def.index);
   src_to_msl(ctx, &instr->src[2]);
   P(ctx, ", %s, %s);", mem_order, mem_order);
   P(ctx, "%s t%d = ta%d;\n", type, instr->def.index, instr->def.index);
}

static void
memory_modes_to_msl(struct nir_to_msl_ctx *ctx, nir_variable_mode modes)
{
   bool requires_or = false;
   u_foreach_bit(i, modes) {
      nir_variable_mode single_mode = (1 << i);
      if (requires_or)
         P(ctx, " | ");
      switch (single_mode) {
      case nir_var_image:
         P(ctx, "mem_flags::mem_texture");
         break;
      case nir_var_mem_ssbo:
      case nir_var_mem_global:
         P(ctx, "mem_flags::mem_device");
         break;
      case nir_var_function_temp:
         P(ctx, "mem_flags::mem_none");
         break;
      case nir_var_mem_shared:
         P(ctx, "mem_flags::mem_threadgroup");
         break;
      default:
         UNREACHABLE("bad_memory_mode");
      }
      requires_or = true;
   }
   if (!requires_or)
      P(ctx, "mem_flags::mem_none");
}

enum {
   RQ_INITIALIZE_RAY_QUERY = 0,
   RQ_INITIALIZE_ACCEL_STRUCT = 1,
   RQ_INITIALIZE_RAY_FLAGS = 2,
   RQ_INITIALIZE_CULL_MASK = 3,
   RQ_INITIALIZE_RAY_ORIGIN = 4,
   RQ_INITIALIZE_RAY_TMIN = 5,
   RQ_INITIALIZE_RAY_DIRECTION = 6,
   RQ_INITIALIZE_RAY_TMAX = 7,
} ray_initialize_src_index;

enum {
   RT_TRACE_RAY_ACCEL_STRUCT = 0,
   RT_TRACE_RAY_RAY_FLAGS = 1,
   RT_TRACE_RAY_CULL_MASK = 2,
   RT_TRACE_RAY_SBT_RECORD_OFFSET = 3,
   RT_TRACE_RAY_SBT_RECORD_STRIDE = 4,
   RT_TRACE_RAY_MISS_INDEX = 5,
   RT_TRACE_RAY_RAY_ORIGIN = 6,
   RT_TRACE_RAY_RAY_TMIN = 7,
   RT_TRACE_RAY_RAY_DIRECTION = 8,
   RT_TRACE_RAY_RAY_TMAX = 9,
   RT_TRACE_RAY_PAYLOAD = 10,
} trace_ray_src_index;

enum {
   RT_REPORT_INTERSECTION_RAY_T = 0,
   RT_REPORT_INTERSECTION_HIT_KIND = 1,
} report_intersection_src_index;

static const char *
get_ray_query_name(struct nir_to_msl_ctx *ctx, nir_variable *var)
{
   struct hash_entry *entry = _mesa_hash_table_search(ctx->ray_query_vars, var);
   if (entry) {
      return (const char *)entry->data;
   }

   /* NIR does not guarantee unique variable names (nir_inline_functions clones
    * callee locals verbatim), and SPIR-V OpName strings are not necessarily
    * valid MSL identifiers, so always derive the name from our own counter. */
   char *name = ralloc_asprintf(ctx->ray_query_vars, "rayQuery%u",
                                ctx->ray_query_counter++);

   _mesa_hash_table_insert(ctx->ray_query_vars, var, name);
   return name;
}

/* Extract the deref instruction for a ray query source.
 * The source can be either a direct deref or a load_deref intrinsic
 * (see nir_opt_ray_queries.c:42-55 for the same pattern). */
static nir_deref_instr *
rq_deref_from_src(nir_src *src)
{
   nir_instr *parent = nir_def_instr(src->ssa);

   /* Trace through MOV/copies inserted by nir_convert_from_ssa /
    * nir_trivialize_registers */
   while (parent->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(parent);
      assert(alu->op == nir_op_mov);
      parent = nir_def_instr(alu->src[0].src.ssa);
   }

   if (parent->type == nir_instr_type_deref) {
      return nir_instr_as_deref(parent);
   }

   /* load_deref case: extract deref from load_deref's source */
   if (parent->type != nir_instr_type_intrinsic) {
      mesa_loge("rq_deref_from_src: unexpected instr type %d", parent->type);
      nir_print_instr(parent, stderr);
      fprintf(stderr, "\n");
   }
   assert(parent->type == nir_instr_type_intrinsic);
   nir_intrinsic_instr *load = nir_instr_as_intrinsic(parent);
   assert(load->intrinsic == nir_intrinsic_load_deref);
   return rq_deref_from_src(&load->src[0]);
}

/* Helper macros to emit ray query array access
 * P_RQ(ctx, rq_deref) => rayQuery0[index]
 */
#define P_RQ(ctx, deref)                                                       \
   do {                                                                        \
      nir_variable *__var = nir_deref_instr_get_variable(deref);               \
      const char *__base = get_ray_query_name(ctx, __var);                     \
      P(ctx, "%s", __base);                                                    \
      if ((deref)->deref_type == nir_deref_type_array) {                       \
         P(ctx, "[");                                                          \
         src_to_msl(ctx, &(deref)->arr.index);                                 \
         P(ctx, "]");                                                          \
      }                                                                        \
   } while (0)

/* Emit a ray query helper variable access
 * P_RQ_HELPER(ctx, rq_deref, "_kk_ray_") => _kk_ray_rayQuery0[index]
 */
#define P_RQ_HELPER(ctx, deref, prefix)                                        \
   do {                                                                        \
      nir_variable *__var = nir_deref_instr_get_variable(deref);               \
      const char *__base = get_ray_query_name(ctx, __var);                     \
      P(ctx, "%s%s", prefix, __base);                                          \
      if ((deref)->deref_type == nir_deref_type_array) {                       \
         P(ctx, "[");                                                          \
         src_to_msl(ctx, &(deref)->arr.index);                                 \
         P(ctx, "]");                                                          \
      }                                                                        \
   } while (0)

/* Convenience macro for most common pattern */
#define P_RQ_BEGIN P_RQ

/*
 * Checks if the intrinsic src is a payload
 * This is done to distinguish between payload
 * and global memory.
 */
static bool
is_payload_access(nir_intrinsic_instr *instr)
{
   /* Get the address source */
   nir_src *addr_src;
   if (instr->intrinsic == nir_intrinsic_load_global) {
      addr_src = &instr->src[0];
   } else if (instr->intrinsic == nir_intrinsic_store_global) {
      addr_src = &instr->src[1];
   } else {
      return false;
   }

   /* Walk back through the alu instructions to find base pointer */
   /* to find load_scratch_base_ptr */
   /* TODO: Make into helper func? */
   nir_def *addr = addr_src->ssa;
   while (addr && nir_def_instr(addr)->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(nir_def_instr(addr));
      if (alu->op == nir_op_iadd) {
         /* Follow the non-constant source */
         addr = alu->src[0].src.ssa;
         if (nir_def_instr(addr)->type == nir_instr_type_load_const)
            addr = alu->src[1].src.ssa;
      } else {
         break;
      }
   }

   if (!addr || nir_def_instr(addr)->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *addr_intrin =
      nir_instr_as_intrinsic(nir_def_instr(addr));
   return addr_intrin->intrinsic == nir_intrinsic_load_scratch_base_ptr;
}

static bool
is_hit_attrib_access(nir_intrinsic_instr *instr)
{
   /* Get the address source */
   nir_src *addr_src;
   if (instr->intrinsic == nir_intrinsic_load_global) {
      addr_src = &instr->src[0];
   } else if (instr->intrinsic == nir_intrinsic_store_global) {
      addr_src = &instr->src[1];
   } else {
      return false;
   }

   /* Walk back through the alu instructions to find load_scratch_base_ptr with
    * base=2 */
   nir_def *addr = addr_src->ssa;
   while (addr && nir_def_instr(addr)->type == nir_instr_type_alu) {
      nir_alu_instr *alu = nir_instr_as_alu(nir_def_instr(addr));
      if (alu->op == nir_op_iadd) {
         /* Follow the non-constant source */
         addr = alu->src[0].src.ssa;
         if (nir_def_instr(addr)->type == nir_instr_type_load_const)
            addr = alu->src[1].src.ssa;
      } else {
         break;
      }
   }

   if (!addr || nir_def_instr(addr)->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *addr_intrin =
      nir_instr_as_intrinsic(nir_def_instr(addr));
   if (addr_intrin->intrinsic == nir_intrinsic_load_scratch_base_ptr) {
      uint32_t base = nir_intrinsic_base(addr_intrin);
      return base == 2; // base=2 is hit_attrib_data
   }
   return false;
}

static const char *
get_load_store_addressing(nir_intrinsic_instr *instr,
                          enum mesa_shader_stage shader_stage)
{
   if (mesa_shader_stage_is_rt(shader_stage)) {
      if (is_hit_attrib_access(instr)) {
         // Hit attribute access: ray_data for intersection, thread for others
         if (shader_stage == MESA_SHADER_INTERSECTION) {
            return "ray_data";
         } else {
            return "thread";
         }
      } else if (is_payload_access(instr)) {
         return "thread";
      }
   }
   return "device";
}

static void
msl_interpolant_method(struct nir_to_msl_ctx *ctx, nir_src *src)
{
   nir_intrinsic_instr *interpolation_intrin = nir_src_as_intrinsic(*src);
   switch (interpolation_intrin->intrinsic) {
   case nir_intrinsic_load_barycentric_at_offset:
      P(ctx, ".interpolate_at_offset(")
      src_to_msl(ctx, &interpolation_intrin->src[0u]);
      /* Need to add 0.5f since GLSL.std.450 marks the pixel center as the
       * coordinate while Metal is at top-left. */
      P(ctx, " + 0.5f)");
      break;
   case nir_intrinsic_load_barycentric_centroid:
      P(ctx, ".interpolate_at_centroid()");
      break;
   case nir_intrinsic_load_barycentric_at_sample:
      P(ctx, ".interpolate_at_sample(");
      src_to_msl(ctx, &interpolation_intrin->src[0u]);
      P(ctx, ")");
      break;
   case nir_intrinsic_load_barycentric_pixel:
      P(ctx, ".interpolate_at_center()");
      break;
   default:
      break;
   }
}

static void
msl_emit_texture_type(struct nir_to_msl_ctx *ctx, nir_intrinsic_instr *instr)
{
   assert(instr->intrinsic == nir_intrinsic_load_texture_handle_kk ||
          instr->intrinsic == nir_intrinsic_load_depth_texture_kk);

   const char *dim = texture_dim(nir_intrinsic_image_dim(instr));
   const char *arrayed = nir_intrinsic_image_array(instr) ? "_array" : "";

   if (instr->intrinsic == nir_intrinsic_load_texture_handle_kk) {
      const char *access = "";
      const char *coherent = nir_intrinsic_access(instr) & ACCESS_COHERENT
                                ? ", memory_coherence_device"
                                : "";
      switch (nir_intrinsic_flags(instr)) {
      case MSL_ACCESS_READ:
         access = ", access::read";
         break;
      case MSL_ACCESS_WRITE:
         access = ", access::write";
         break;
      case MSL_ACCESS_READ_WRITE:
         access = ", access::read_write";
         /* TODO_KOSMICKRISP We shouldn't need this line below but it doesn't
          * seem we get the correct access values for what should be device
          * coherent textures from NIR. Example test:
          * dEQP-VK.memory_model.message_passing.ext.u32.coherent.fence_fence.atomicwrite.device.payload_local.image.guard_local.buffer.comp
          * This test declares the texture as devicecoherent, but in NIR it
          * appears as resctrict only with no coherent.
          */
         coherent = ", memory_coherence_device";
         break;
      }
      P(ctx, "texture%s%s<%s%s%s>", dim, arrayed,
        tex_type_name(nir_intrinsic_dest_type(instr)), access, coherent);
   } else if (instr->intrinsic == nir_intrinsic_load_depth_texture_kk) {
      P(ctx, "depth%s%s<float>", dim, arrayed);
   }
}

static const char *
global_access_qualifier(struct nir_to_msl_ctx *ctx,
                        enum gl_access_qualifier access)
{
   if (!(ctx->disabled_workarounds & BITFIELD64_BIT(6)))
      return "coherent device";
   if (access & ACCESS_VOLATILE) {
      /* KK_WORKAROUND_15 */
      const bool drop_coherent =
         !(ctx->disabled_workarounds & BITFIELD64_BIT(15));
      if ((access & ACCESS_COHERENT) && !drop_coherent)
         return "volatile coherent device";
      return "volatile device";
   }
   return access & ACCESS_COHERENT ? "coherent device" : "device";
}

static void
intrinsic_to_msl(struct nir_to_msl_ctx *ctx, nir_intrinsic_instr *instr)
{
   /* These instructions are only used to understand interpolation modes, they
    * don't generate any code. */
   if (instr->intrinsic == nir_intrinsic_load_barycentric_pixel ||
       instr->intrinsic == nir_intrinsic_load_barycentric_centroid ||
       instr->intrinsic == nir_intrinsic_load_barycentric_sample ||
       instr->intrinsic == nir_intrinsic_load_barycentric_at_sample ||
       instr->intrinsic == nir_intrinsic_load_barycentric_at_offset)
      return;

   const nir_intrinsic_info *info = &nir_intrinsic_infos[instr->intrinsic];
   if (instrinsic_needs_dest_type(instr)) {
      P_IND(ctx, "t%d = ", instr->def.index);
   }
   switch (instr->intrinsic) {
   case nir_intrinsic_decl_reg: {
      const char *reg_type = msl_uint_type(nir_intrinsic_bit_size(instr),
                                           nir_intrinsic_num_components(instr));
      P_IND(ctx, "%s r%d = %s(0);\n", reg_type, instr->def.index, reg_type);
   } break;
   case nir_intrinsic_load_reg:
      // register loads get inlined into the uses
      break;
   case nir_intrinsic_store_reg:
      P_IND(ctx, "r%d", instr->src[1].ssa->index);
      writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                       instr->num_components);
      /* Registers don't store the component count, so get it from the value we
       * are assigning */
      if (instr->src[0].ssa->bit_size == 1u) {
         P(ctx, " = bool%s((", component_str(instr->num_components));
      } else if (nir_src_is_const(instr->src[0])) {
         /* Const vector types already build the type */
         if (instr->src[0].ssa->num_components > 1) {
            P(ctx, " = as_type<%s>((",
              msl_uint_type(instr->src[0].ssa->bit_size,
                            instr->src[0].ssa->num_components));
         } else {
            P(ctx, " = as_type<%s>(%s(",
              msl_uint_type(instr->src[0].ssa->bit_size,
                            instr->src[0].ssa->num_components),
              msl_type_for_src(ctx->types, &instr->src[0]));
         }
      } else {
         P(ctx, " = as_type<%s>((",
           msl_uint_type(instr->src[0].ssa->bit_size,
                         instr->src[0].ssa->num_components));
      }
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, "));\n");
      break;
   case nir_intrinsic_load_subgroup_size:
      P(ctx, "gl_SubGroupSize;\n");
      break;
   case nir_intrinsic_load_subgroup_invocation:
      P(ctx, "gl_SubGroupInvocation;\n");
      break;
   case nir_intrinsic_load_num_subgroups:
      P(ctx, "gl_NumSubGroups;\n");
      break;
   case nir_intrinsic_load_subgroup_id:
      P(ctx, "gl_SubGroupID;\n");
      break;
   case nir_intrinsic_load_workgroup_id:
      P(ctx, "gl_WorkGroupID;\n");
      break;
   case nir_intrinsic_load_local_invocation_id:
      P(ctx, "gl_LocalInvocationID;\n");
      break;
   case nir_intrinsic_load_global_invocation_id:
      P(ctx, "gl_GlobalInvocationID;\n");
      break;
   case nir_intrinsic_load_num_workgroups:
      P(ctx, "gl_NumWorkGroups;\n");
      break;
   case nir_intrinsic_load_local_invocation_index:
      P(ctx, "gl_LocalInvocationIndex;\n");
      break;
   case nir_intrinsic_load_frag_coord:
      P(ctx, "gl_FragCoord;\n");
      break;
   case nir_intrinsic_load_point_coord:
      P(ctx, "gl_PointCoord;\n");
      break;
   case nir_intrinsic_load_first_vertex:
      P(ctx, "gl_FirstVertex;\n");
      break;
   case nir_intrinsic_load_vertex_id:
      P(ctx, "gl_VertexID;\n");
      break;
   case nir_intrinsic_load_instance_id:
      if (mesa_shader_stage_is_rt(ctx->shader->info.stage)) {
         P(ctx, "rt_ctx.instance_id;\n");
      } else {
         P(ctx, "gl_InstanceID;\n");
      }
      break;
   case nir_intrinsic_load_base_instance:
      P(ctx, "gl_BaseInstance;\n");
      break;
   /* load_helper_invocation is undefined after a demote, so we can just assume
    * it'll be called before that and map it to simd_is_helper_thread. */
   case nir_intrinsic_load_helper_invocation:
   case nir_intrinsic_is_helper_invocation:
      P(ctx, "simd_is_helper_thread();\n");
      break;
   case nir_intrinsic_ddx:
   case nir_intrinsic_ddx_coarse:
   case nir_intrinsic_ddx_fine:
      P(ctx, "dfdx(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_ddy:
   case nir_intrinsic_ddy_coarse:
   case nir_intrinsic_ddy_fine:
      P(ctx, "dfdy(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_load_front_face:
      P(ctx, "gl_FrontFacing;\n");
      break;
   case nir_intrinsic_load_layer_id:
      P(ctx, "gl_Layer;\n");
      break;
   case nir_intrinsic_load_sample_id:
      P(ctx, "gl_SampleID;\n");
      break;
   case nir_intrinsic_load_sample_mask_in:
      P(ctx, "gl_SampleMask;\n");
      break;
   case nir_intrinsic_load_primitive_id:
      if (mesa_shader_stage_is_rt(ctx->shader->info.stage)) {
         P(ctx, "rt_ctx.primitive_id;\n");
      } else {
         P(ctx, "gl_PrimitiveID;\n");
      }
      break;
   case nir_intrinsic_load_sample_pos:
      P(ctx, "get_sample_position(gl_SampleID);\n");
      break;
   case nir_intrinsic_load_amplification_id_kk:
      P(ctx, "mtl_AmplificationID;\n");
      break;
   case nir_intrinsic_load_shader_call_data_offset_kk:
      /* Runtime offset for shader_call_data (payloads/callable data).
       * Set by trace_ray_recursive() / execute_callable() before calling each
       * shader.
       * Formula: shader_call_data_offset = payload_location - stack_size
       * (See lavapipe lvp_ray_tracing_pipeline.c:746, 459) */
      P(ctx, "rt_ctx.shader_call_data_offset;\n");
      break;
   case nir_intrinsic_load_shader_base_offset_kk:
      /* Base of the current shader's own scratch frame within the recursion
       * level. Non-zero only for any-hit shaders, which share a level with
       * the intersection shader that dispatched them. */
      P(ctx, "(int)rt_ctx.shader_base_offset;\n");
      break;
   case nir_intrinsic_load_interpolated_input: {
      unsigned idx = nir_src_as_uint(instr->src[1u]);
      nir_io_semantics io = nir_intrinsic_io_semantics(instr);
      uint32_t component = nir_intrinsic_component(instr);
      uint32_t location = io.location + idx;

      msl_input_name(ctx, location, component);
      if (ctx->inputs_info[location].uses_interpolant)
         msl_interpolant_method(ctx, &instr->src[0u]);
      if (instr->num_components < msl_input_num_components(ctx, location)) {
         P(ctx, ".");
         for (unsigned i = 0; i < instr->num_components; i++)
            P(ctx, "%c", "xyzw"[component + i]);
      }
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_load_input: {
      unsigned idx = nir_src_as_uint(instr->src[0u]);
      nir_io_semantics io = nir_intrinsic_io_semantics(instr);
      uint32_t component = nir_intrinsic_component(instr);
      uint32_t location = io.location + idx;

      msl_input_name(ctx, location, component);
      if (instr->num_components < msl_input_num_components(ctx, location)) {
         P(ctx, ".");
         for (unsigned i = 0; i < instr->num_components; i++)
            P(ctx, "%c", "xyzw"[component + i]);
      }
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_load_sample_pos_from_id: {
      P(ctx, "get_sample_position(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   }
   case nir_intrinsic_load_output: {
      unsigned idx = nir_src_as_uint(instr->src[0]);
      nir_io_semantics io = nir_intrinsic_io_semantics(instr);
      nir_alu_type type = nir_intrinsic_dest_type(instr);
      bool needs_padding =
         FRAG_RESULT_DATA0 <= io.location && io.location <= FRAG_RESULT_DATA7;
      if (needs_padding) {
         P(ctx, "%s4(", tex_type_name(type));
      }
      msl_output_name(ctx, io.location + idx, 0);

      if (needs_padding) {
         for (uint32_t i = ctx->outputs_info[io.location].num_components;
              i < 4u; ++i)
            P(ctx, ", %c", "0001"[i]);
         P(ctx, ")");
      }
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_store_output: {
      uint32_t idx = nir_src_as_uint(instr->src[1]);
      nir_io_semantics io = nir_intrinsic_io_semantics(instr);
      uint32_t location = io.location + idx;
      uint32_t write_mask = nir_intrinsic_write_mask(instr);
      uint32_t component = nir_intrinsic_component(instr);
      uint32_t dst_num_components = msl_output_num_components(ctx, location);
      uint32_t num_components = instr->num_components;

      P_IND(ctx, "%s", "");
      msl_output_name(ctx, location, component);
      if (dst_num_components > 1u) {
         P(ctx, ".");
         for (unsigned i = 0; i < num_components; i++)
            if ((write_mask >> i) & 1)
               P(ctx, "%c", "xyzw"[component + i]);
      }
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[0]);
      if (num_components > 1u) {
         P(ctx, ".");
         for (unsigned i = 0; i < num_components; i++)
            if ((write_mask >> i) & 1)
               P(ctx, "%c", "xyzw"[i]);
      }
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_load_push_constant: {
      const char *ty = msl_type_for_def(ctx->types, &instr->def);
      assert(nir_intrinsic_base(instr) == 0);
      P(ctx, "*((constant %s*)&buf.push_consts[", ty);
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, "]);\n");
      break;
   }
   case nir_intrinsic_load_buffer_ptr_kk:
      P(ctx, "(ulong)&buf%d.contents[0];\n", nir_intrinsic_binding(instr));
      break;
   case nir_intrinsic_load_per_draw_ptr_kk:
      P(ctx, "(ulong)&per_draw.contents[0];\n");
      break;
   case nir_intrinsic_load_global: {
      enum gl_access_qualifier access = nir_intrinsic_access(instr);
      const char *type = msl_type_for_def(ctx->types, &instr->def);
      const char *addr_space =
         get_load_store_addressing(instr, ctx->shader->info.stage);
      const char *qualifier = strcmp(addr_space, "device") == 0
                                 ? global_access_qualifier(ctx, access)
                                 : addr_space;
      if (access & ACCESS_ATOMIC) {
         assert(instr->num_components == 1u &&
                "We can only do single component with atomics");
         P(ctx, "atomic_load_explicit((%s atomic_%s*)", qualifier, type);
         src_to_msl(ctx, &instr->src[0]);
         P(ctx, ", memory_order_relaxed);\n");
      } else {
         src_to_packed_load(ctx, &instr->src[0], qualifier, type,
                            instr->def.num_components);
         P(ctx, ";\n");
      }
      break;
   }
   case nir_intrinsic_load_global_constant: {
      src_to_packed_load(ctx, &instr->src[0], "constant",
                         msl_type_for_def(ctx->types, &instr->def),
                         instr->def.num_components);
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_load_global_constant_bounded: {
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, " < ");
      src_to_msl(ctx, &instr->src[2]);
      P(ctx, " ? ");
      src_to_packed_load_offset(ctx, &instr->src[0], &instr->src[1], "constant",
                                msl_type_for_def(ctx->types, &instr->def),
                                instr->def.num_components);
      P(ctx, " : 0;\n");
      break;
   }
   case nir_intrinsic_load_global_constant_offset: {
      enum gl_access_qualifier access = nir_intrinsic_access(instr);
      const char *type = msl_type_for_def(ctx->types, &instr->def);
      const char *qualifier = global_access_qualifier(ctx, access);
      if (access & ACCESS_ATOMIC) {
         assert(instr->num_components == 1u &&
                "We can only do single component with atomics");
         P(ctx, "atomic_load_explicit((%s atomic_%s*)(", qualifier, type);
         src_to_msl(ctx, &instr->src[0]);
         P(ctx, "+");
         src_to_msl(ctx, &instr->src[1]);
         P(ctx, ", memory_order_relaxed);\n");
      } else {
         src_to_packed_load_offset(ctx, &instr->src[0], &instr->src[1],
                                   qualifier,
                                   msl_type_for_def(ctx->types, &instr->def),
                                   instr->def.num_components);
      }
      P(ctx, ";\n");
      break;
   }
   case nir_intrinsic_global_atomic:
      atomic_to_msl(ctx, instr, "device", false);
      break;
   case nir_intrinsic_global_atomic_swap:
      atomic_swap_to_msl(ctx, instr, "device", false);
      break;
   case nir_intrinsic_shared_atomic:
      atomic_to_msl(ctx, instr, "threadgroup", true);
      break;
   case nir_intrinsic_shared_atomic_swap:
      atomic_swap_to_msl(ctx, instr, "threadgroup", true);
      break;
   case nir_intrinsic_store_global: {
      enum gl_access_qualifier access = nir_intrinsic_access(instr);
      const char *type = msl_type_for_src(ctx->types, &instr->src[0]);
      const char *addr_space =
         get_load_store_addressing(instr, ctx->shader->info.stage);
      const char *qualifier = strcmp(addr_space, "device") == 0
                                 ? global_access_qualifier(ctx, access)
                                 : addr_space;
      if (access & ACCESS_ATOMIC) {
         assert(instr->num_components == 1u &&
                "We can only do single component with atomics");
         P_IND(ctx, "atomic_store_explicit((%s atomic_%s*)", qualifier, type);
         src_to_msl(ctx, &instr->src[1]);
         P(ctx, ", ")
         src_to_packed(ctx, &instr->src[0], type,
                       instr->src[0].ssa->num_components);
         P(ctx, ", memory_order_relaxed);\n");
      } else {
         src_to_packed_store(ctx, &instr->src[1], qualifier, type,
                             instr->src[0].ssa->num_components);
         writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                          instr->num_components);
         P(ctx, " = ")
         src_to_packed(ctx, &instr->src[0], type,
                       instr->src[0].ssa->num_components);
         writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                          instr->num_components);
         P(ctx, ";\n");
      }
      break;
   }
   case nir_intrinsic_barrier: {
      mesa_scope execution_scope = nir_intrinsic_execution_scope(instr);
      nir_variable_mode memory_modes = nir_intrinsic_memory_modes(instr);
      if (execution_scope == SCOPE_SUBGROUP) {
         P_IND(ctx, "simdgroup_barrier(");
         memory_modes_to_msl(ctx, memory_modes);
      } else if (execution_scope == SCOPE_WORKGROUP) {
         P_IND(ctx, "threadgroup_barrier(");
         memory_modes_to_msl(ctx, memory_modes);
      } else if (execution_scope == SCOPE_NONE) {
         /* Empty barrier */
         if (memory_modes == 0u)
            break;

         P_IND(ctx, "atomic_thread_fence(");
         memory_modes_to_msl(ctx, memory_modes);
         P(ctx, ", memory_order_seq_cst, ");
         switch (nir_intrinsic_memory_scope(instr)) {
         case SCOPE_SUBGROUP:
            P(ctx, "thread_scope::thread_scope_simdgroup");
            break;
         case SCOPE_WORKGROUP:
            /* TODO_KOSMICKRISP This if case should not be needed but we fail
             * the following CTS tests otherwise:
             * dEQP-VK.memory_model.*.ext.u32.*coherent.*.atomicwrite.workgroup.payload_*local.*.guard_local.*.comp
             * The last two wild cards being either 'workgroup' or 'physbuffer'
             */
            if (memory_modes &
                (nir_var_mem_global | nir_var_mem_ssbo | nir_var_image)) {
               P(ctx, "thread_scope::thread_scope_device");
            } else {
               P(ctx, "thread_scope::thread_scope_threadgroup");
            }

            break;
         case SCOPE_SHADER_CALL:
         case SCOPE_QUEUE_FAMILY:
         case SCOPE_DEVICE:
            P(ctx, "thread_scope::thread_scope_device");
            break;
         default:
            P(ctx, "bad_scope");
            assert(!"bad scope");
            break;
         }
      } else {
         UNREACHABLE("bad_execution scope");
      }
      P(ctx, ");\n");
      break;
   }
   case nir_intrinsic_demote:
      P_IND(ctx, "discard_fragment();\n");
      break;
   case nir_intrinsic_demote_if:
      P_IND(ctx, "if (")
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ")\n");
      ctx->indentlevel++;
      P_IND(ctx, "discard_fragment();\n");
      ctx->indentlevel--;
      break;
   case nir_intrinsic_terminate:
      P_IND(ctx, "discard_fragment();\n");
      P_IND(ctx, "return {};\n");
      break;
   case nir_intrinsic_terminate_if:
      P_IND(ctx, "if (")
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ") {\n");
      ctx->indentlevel++;
      P_IND(ctx, "discard_fragment();\n");
      P_IND(ctx, "return {};\n");
      ctx->indentlevel--;
      P_IND(ctx, "}\n");
      break;
   /* This is only used by OpenCL shaders (because poly uses printf_abort even
    * if we don't expose printf, need to actually fix this or implement printf
    * in KK). Kinda hacked, but need to get things going. TODO_KOSMICKRISP */
   case nir_intrinsic_printf_abort:
      P_IND(ctx, "return;\n");
      break;
   case nir_intrinsic_load_shared:
      assert(nir_intrinsic_base(instr) == 0);
      P(ctx, "*(threadgroup %s*)&shared_data[",
        msl_type_for_def(ctx->types, &instr->def));
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, "];\n");
      break;
   case nir_intrinsic_store_shared:
      assert(nir_intrinsic_base(instr) == 0);
      P_IND(ctx, "(*(threadgroup %s*)&shared_data[",
            msl_type_for_src(ctx->types, &instr->src[0]));
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, "])");
      writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                       instr->num_components);
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[0]);
      if (instr->src[0].ssa->num_components > 1)
         writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                          instr->num_components);
      P(ctx, ";\n");
      break;
   case nir_intrinsic_load_scratch:
      if (mesa_shader_stage_is_rt(ctx->shader->info.stage)) {
         /* load_scratch uses 32-bit offset addressing relative to the
          * recursion level's stack pointer.  Which region of the level the
          * offset addresses - hit attributes, incoming call data or the
          * shader's own frame - is already encoded in the offset by
          * kk_nir_lower_rt(), so nothing is added here beyond stack_ptr. */
         P(ctx,
           "*(device %s*)&((device char*)rt_ctx.scratch_addr)[(int)rt_ctx.stack_ptr + ",
           msl_type_for_def(ctx->types, &instr->def));
         src_to_msl(ctx, &instr->src[0]);
         P(ctx, "];\n");
      } else {
         P(ctx, "*(thread %s*)&scratch[",
           msl_type_for_def(ctx->types, &instr->def));
         src_to_msl(ctx, &instr->src[0]);
         P(ctx, "];\n");
      }
      break;
   case nir_intrinsic_store_scratch:
      if (mesa_shader_stage_is_rt(ctx->shader->info.stage)) {
         /* store_scratch uses 32-bit offset addressing relative to the
          * recursion level's stack pointer.  As for load_scratch, the region
          * within the level is already encoded in the offset by
          * kk_nir_lower_rt().
          */
         /* KK_WORKAROUND_17 */
         P_IND(ctx, "{\n");
         ctx->indentlevel++;
         P_IND(
            ctx,
            "device %s &_kk_scratch_ptr = *(device %s*)&((device char*)rt_ctx.scratch_addr)[(int)rt_ctx.stack_ptr + ",
            msl_type_for_src(ctx->types, &instr->src[0]),
            msl_type_for_src(ctx->types, &instr->src[0]));
         src_to_msl(ctx, &instr->src[1]);
         P(ctx, "];\n");
         P_IND(ctx, "_kk_scratch_ptr");
         writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                          instr->num_components);
         P(ctx, " = ");
         src_to_msl(ctx, &instr->src[0]);
         if (instr->src[0].ssa->num_components > 1)
            writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                             instr->num_components);
         P(ctx, ";\n");
         ctx->indentlevel--;
         P_IND(ctx, "}\n");
      } else {
         P_IND(ctx, "(*(thread %s*)&scratch[",
               msl_type_for_src(ctx->types, &instr->src[0]));
         src_to_msl(ctx, &instr->src[1]);
         P(ctx, "])");
         writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                          instr->num_components);
         P(ctx, " = ");
         src_to_msl(ctx, &instr->src[0]);
         if (instr->src[0].ssa->num_components > 1)
            writemask_to_msl(ctx, nir_intrinsic_write_mask(instr),
                             instr->num_components);
         P(ctx, ";\n");
      }
      break;
   case nir_intrinsic_load_texture_handle_kk:
   case nir_intrinsic_load_depth_texture_kk:
      P(ctx, "*(constant ");
      msl_emit_texture_type(ctx, instr);
      P(ctx, "*)");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ";\n");
      break;
   case nir_intrinsic_load_sampler_handle_kk:
      P(ctx, "sampler_table.handles[");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, "];\n");
      break;
   case nir_intrinsic_load_constant_agx: {
      const char *type = msl_type_for_def(ctx->types, &instr->def);
      const char *no_component_type =
         msl_pipe_format_to_msl_type(nir_intrinsic_format(instr));
      if (instr->def.num_components == 1) {
         P(ctx, "(*(((constant %s*)", type);
      } else {
         P(ctx, "%s(*(constant packed_%s*)(((constant %s*)", type, type,
           no_component_type);
      }
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ") + ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, "));\n");
      break;
   }
   case nir_intrinsic_bindless_image_load:
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ".read(");
      image_coord_swizzle(ctx, instr);
      if (nir_intrinsic_image_dim(instr) != GLSL_SAMPLER_DIM_BUF) {
         P(ctx, ", ");
         src_to_msl(ctx, &instr->src[3]);
      }
      /* read will always return vec4 and we may try to assign that to an uint
       * which is illegal. */
      P(ctx, ").");
      for (uint32_t i = 0u; i < instr->def.num_components; ++i) {
         P(ctx, "%c", "xyzw"[i]);
      }
      P(ctx, ";\n");
      break;
   case nir_intrinsic_bindless_image_store:
      P_INDENT(ctx);
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ".write(");
      src_to_msl(ctx, &instr->src[3]);
      P(ctx, ", ");
      image_coord_swizzle(ctx, instr);
      if (nir_intrinsic_image_dim(instr) != GLSL_SAMPLER_DIM_BUF) {
         P(ctx, ", ");
         src_to_msl(ctx, &instr->src[4]);
      }
      P(ctx, ");\n");
      /* Metal's texture cache doesn't guarantee that a texture write is
       * visible to a subsequent texture read within the same thread without
       * an explicit fence. Vulkan guarantees this within a single invocation,
       * so we insert the fence here to bridge the gap. */
      P_IND(ctx, "atomic_thread_fence(mem_flags::mem_texture, "
                 "memory_order_seq_cst, thread_scope::thread_scope_device);\n");
      break;
   case nir_intrinsic_bindless_image_atomic:
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ".%s(", atomic_op_to_msl(nir_intrinsic_atomic_op(instr)));
      image_coord_swizzle(ctx, instr);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[3]);
      P(ctx, ").x;\n");
      break;
   case nir_intrinsic_bindless_image_atomic_swap: {
      const char *type = msl_type_for_def(ctx->types, &instr->def);
      P_IND(ctx, "%s4 ta%d = ", type, instr->def.index);
      src_to_msl(ctx, &instr->src[3]);
      P(ctx, "; ");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ".%s(", atomic_op_to_msl(nir_intrinsic_atomic_op(instr)));
      image_coord_swizzle(ctx, instr);
      P(ctx, ", &ta%d, ", instr->def.index);
      src_to_msl(ctx, &instr->src[4]);
      P(ctx, "); %s t%d = ta%d.x;\n", type, instr->def.index, instr->def.index);
      break;
   }
   case nir_intrinsic_bindless_image_fence_kk: {
      P_INDENT(ctx);
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ".fence();\n");
      break;
   }
   case nir_intrinsic_ballot:
      P(ctx, "(ulong)simd_ballot(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_elect:
      P(ctx, "simd_is_first();\n");
      break;
   case nir_intrinsic_read_first_invocation:
      P(ctx, "simd_broadcast_first(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_read_invocation:
      P(ctx, "simd_broadcast(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_rotate:
      P(ctx, "simd_shuffle_rotate_down(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_shuffle:
      P(ctx, "simd_shuffle(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_shuffle_xor:
      P(ctx, "simd_shuffle_xor(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_shuffle_up:
      P(ctx, "simd_shuffle_up(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_shuffle_down:
      P(ctx, "simd_shuffle_down(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;

   case nir_intrinsic_vote_all:
      P(ctx, "simd_all(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_vote_any:
      P(ctx, "simd_any(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_quad_vote_all:
      P(ctx, "quad_all(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_quad_vote_any:
      P(ctx, "quad_any(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_quad_broadcast:
      P(ctx, "quad_broadcast(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_quad_swap_horizontal:
      P(ctx, "quad_shuffle_xor(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", 1);\n");
      break;
   case nir_intrinsic_quad_swap_vertical:
      P(ctx, "quad_shuffle_xor(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", 2);\n");
      break;
   case nir_intrinsic_quad_swap_diagonal:
      P(ctx, "quad_shuffle_xor(");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ", 3);\n");
      break;
   case nir_intrinsic_reduce:
      switch (nir_intrinsic_reduction_op(instr)) {
      case nir_op_iadd:
      case nir_op_fadd:
         P(ctx, "simd_sum(");
         break;
      case nir_op_imul:
      case nir_op_fmul:
         P(ctx, "simd_product(");
         break;
      case nir_op_imin:
      case nir_op_umin:
      case nir_op_fmin:
         P(ctx, "simd_min(");
         break;
      case nir_op_imax:
      case nir_op_umax:
      case nir_op_fmax:
         P(ctx, "simd_max(");
         break;
      case nir_op_iand:
         P(ctx, "simd_and(");
         break;
      case nir_op_ior:
         P(ctx, "simd_or(");
         break;
      case nir_op_ixor:
         P(ctx, "simd_xor(");
         break;
      default:
         UNREACHABLE("Bad reduction op");
      }

      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ");\n");
      break;
   case nir_intrinsic_store_clip_distance_kk:
      P_IND(ctx, "out.gl_ClipDistance[%d] = ", nir_intrinsic_base(instr));
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ";\n");
      break;
   case nir_intrinsic_load_ro_sink_address_poly:
      /* Point to NULL, not really used currently */
      P(ctx, "0x0;\n");
      break;
   case nir_intrinsic_rq_initialize: {
      nir_deref_instr *rq_deref =
         rq_deref_from_src(&instr->src[RQ_INITIALIZE_RAY_QUERY]);
      /*
         src 0 num components: 1, bit_size: 32 // Ray query--fine?
         src 1 num components: 4, bit_size: 32 // Accel struct -- why <32, 4>
         src 2 num components: 1, bit_size: 32 // flags, 32 bit flag? idk
         src 3 num components: 1, bit_size: 32 // cull mask, 32 bit mask?
         src 4 num components: 3, bit_size: 32 // origin, vec3
         src 5 num components: 1, bit_size: 32 // tmin, float
         src 6 num components: 3, bit_size: 32 // direction, vec3
         src 7 num components: 1, bit_size: 32 // tmax, float
      */
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ".origin = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_RAY_ORIGIN]);
      P(ctx, ";\n");

      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ".direction = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_RAY_DIRECTION]);
      P(ctx, ";\n");

      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ".min_distance = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_RAY_TMIN]);
      P(ctx, ";\n");

      /* Spec allows hits when ray len is 0, metal doesn't.
       * so nudge the max by a small amount. */
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ".max_distance = max(");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_RAY_TMAX]);
      P(ctx, ", ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ".min_distance + 1e-7f);\n");

      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_as_");
      P(ctx, " = *(constant instance_acceleration_structure*)(");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_ACCEL_STRUCT]);
      P(ctx, ");\n");

      // Store AS header address for SBT offset lookups
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_as_header_");
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_ACCEL_STRUCT]);
      P(ctx, ";\n");

      // Store ray flags in a temp variable for checking
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_RAY_FLAGS]);
      P(ctx, ";\n");

      // Store cull mask for later intersection filtering
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_mask_");
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[RQ_INITIALIZE_CULL_MASK]);
      P(ctx, ";\n");

      // Initialize intersection_params with defaults
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx, " = raytracing::intersection_params();\n");

      /* BLAS triangles are built with is_opaque=true (needed for RT pipeline
       * IFT). For ray queries this causes Metal to auto-commit triangle
       * intersections without presenting them as candidates. Default to
       * non_opaque so the shader always sees candidates; ray-flag overrides
       * below still take effect. */
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx, ".force_opacity(raytracing::forced_opacity::non_opaque);\n");

      // Initialize tracking variables
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, " = 0.0f;\n");

      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
      P(ctx, " = 0;\n");

      // Handle ray flags
      // VK_RAY_FLAGS_OPAQUE_KHR = 0x01
      // VK_RAY_FLAGS_OPAQUE_KHR = 0x01
      // VK_RAY_FLAGS_NO_OPAQUE_KHR = 0x02
      // VK_RAY_FLAGS_TERMINATE_ON_FIRST_HIT_KHR = 0x04
      // VK_RAY_FLAGS_SKIP_CLOSEST_HIT_SHADER_KHR = 0x08
      // VK_RAY_FLAGS_CULL_BACK_FACING_TRIANGLES_KHR = 0x10
      // VK_RAY_FLAGS_CULL_FRONT_FACING_TRIANGLES_KHR = 0x20
      // VK_RAY_FLAGS_CULL_OPAQUE_KHR = 0x40
      // VK_RAY_FLAGS_CULL_NO_OPAQUE_KHR = 0x80
      // VK_RAY_FLAGS_SKIP_TRIANGLES_KHR = 0x100
      // VK_RAY_FLAGS_SKIP_AABBS_KHR = 0x200

      // 0x01/0x02 (force opacity) - handled in software in rq_proceed
      // 0x04 (terminate on first hit) - handled in software in rq_proceed

      // 0x8 (skip closest hit shader) - no direct MSL equivalent, handled by
      // shader execution

      // 0x10 => Cull back facing triangles
      P_IND(ctx, "if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x10u) {\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx,
        ".set_triangle_cull_mode(raytracing::triangle_cull_mode::front);\n");
      P_IND(ctx, "}\n");

      // 0x20 => Cull front facing triangles
      P_IND(ctx, "if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x20u) {\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx,
        ".set_triangle_cull_mode(raytracing::triangle_cull_mode::back);\n");
      P_IND(ctx, "}\n");

      // 0x40/0x80 (opacity cull mode) - handled in software in rq_proceed

      // 0x100 => Skip triangles
      P_IND(ctx, "if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x100u) {\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx,
        ".set_geometry_cull_mode(raytracing::geometry_cull_mode::triangle);\n");
      P_IND(ctx, "}\n");

      // 0x200 => Skip AABBs
      P_IND(ctx, "if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x200u) {\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx,
        ".set_geometry_cull_mode(raytracing::geometry_cull_mode::bounding_box);\n");
      P_IND(ctx, "}\n");

      // 0x400 (force opacity micromap ext) - Metal doesn't support opacity
      // micromaps

      P_IND(ctx, "");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".reset(");
      P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
      P(ctx, ", ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_as_");
      P(ctx, ", ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_mask_");
      P(ctx, ", ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_params_");
      P(ctx, ");\n");
      /* Reset watertightness tracking for new ray query */
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " = false;\n");
   } break;
   case nir_intrinsic_rq_proceed: {
      nir_deref_instr *rq_deref =
         rq_deref_from_src(&instr->src[RQ_INITIALIZE_RAY_QUERY]);
      /* rayQueryProceedEXT advances to the next intersection.
       * Metal's force_opacity() setting determines whether triangle hits
       * are auto-committed (opaque) or remain as candidates (non-opaque).
       */

      /* Full software opacity resolution in the proceed loop.
       * We read per-geometry opacity from the BLAS side buffer (TLAS header
       * +88) and per-instance flags (TLAS header +96), then apply Vulkan
       * precedence: ray flags > instance flags > geometry flags.
       *
       * This is needed because we force all BLAS triangles to non_opaque in
       * Metal so that all candidates are presented to us for software
       * filtering.
       */
      P(ctx, "([&]() -> bool {\n");
      P_IND(ctx, "  while (");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".next()) {\n");

      /* 1. Early-out: terminate_on_first_hit after any commit */
      P_IND(ctx, "    if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " && (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x04u)) {\n");
      P_IND(ctx, "      ");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".abort();\n");
      P_IND(ctx, "      return false;\n");
      P_IND(ctx, "    }\n");

      /* Read candidate type, instance ID, geometry ID */
      P_IND(ctx, "    uint _kk_cand_type = (uint)");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".get_candidate_intersection_type();\n");
      P_IND(ctx, "    uint _kk_inst_id = ");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".get_candidate_instance_id();\n");
      P_IND(ctx, "    uint _kk_geom_id = ");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".get_candidate_geometry_id();\n");

      /* 2. Read geometry opacity from BLAS via TLAS header offset 88 */
      P_IND(ctx, "    uint64_t _kk_igf_addr = *((device uint64_t*)");
      P_RQ_HELPER(ctx, rq_deref, "_kk_as_header_");
      P(ctx, " + 11);\n");
      P_IND(ctx, "    bool _kk_geom_opaque = false;\n");
      P_IND(ctx, "    if (_kk_igf_addr != 0) {\n");
      P_IND(
         ctx,
         "      uint64_t _kk_gfb = *((device uint64_t*)(_kk_igf_addr + _kk_inst_id * 8));\n");
      P_IND(ctx, "      if (_kk_gfb != 0) {\n");
      P_IND(
         ctx,
         "        _kk_geom_opaque = (*((device uint8_t*)(_kk_gfb + _kk_geom_id)) & 0x1) != 0;\n");
      P_IND(ctx, "      }\n");
      P_IND(ctx, "    }\n");

      /* 3. Read instance flags from TLAS header offset 96 */
      P_IND(ctx, "    uint64_t _kk_if_addr = *((device uint64_t*)");
      P_RQ_HELPER(ctx, rq_deref, "_kk_as_header_");
      P(ctx, " + 12);\n");
      P_IND(ctx, "    uint8_t _kk_iflags = 0;\n");
      P_IND(ctx, "    if (_kk_if_addr != 0) {\n");
      P_IND(
         ctx,
         "      _kk_iflags = *((device uint8_t*)(_kk_if_addr + _kk_inst_id));\n");
      P_IND(ctx, "    }\n");

      /* 4. Determine final opacity (precedence: ray > instance > geometry) */
      P_IND(ctx, "    bool _kk_is_opaque;\n");
      P_IND(ctx, "    if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x01u) _kk_is_opaque = true;\n");
      P_IND(ctx, "    else if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x02u) _kk_is_opaque = false;\n");
      P_IND(ctx, "    else if (_kk_iflags & 0x04) _kk_is_opaque = true;\n");
      P_IND(ctx, "    else if (_kk_iflags & 0x08) _kk_is_opaque = false;\n");
      P_IND(ctx, "    else _kk_is_opaque = _kk_geom_opaque;\n");

      /* 5. Opacity culling */
      P_IND(ctx, "    if ((");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x40u) && _kk_is_opaque) continue;\n");
      P_IND(ctx, "    if ((");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
      P(ctx, " & 0x80u) && !_kk_is_opaque) continue;\n");

      /* Store resolved opacity for getIntersectionCandidateAABBOpaque */
      P_IND(ctx, "    ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_opaque_");
      P(ctx, " = _kk_is_opaque;\n");

      /* 6. Opaque triangle: auto-commit per Vulkan spec.  The committed
       * intersection is the closest hit, so an already committed candidate is
       * only replaced by a strictly closer one. */
      P_IND(ctx, "    if (_kk_cand_type == 1u && _kk_is_opaque) {\n");
      P_IND(ctx, "      float _kk_tri_t = ");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".get_candidate_triangle_distance();\n");
      P_IND(ctx, "      if (!");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " || _kk_tri_t < ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_committed_t_");
      P(ctx, ") {\n");
      P_IND(ctx, "        ");
      P_RQ_BEGIN(ctx, rq_deref);
      P(ctx, ".commit_triangle_intersection();\n");
      P_IND(ctx, "        ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " = true;\n");
      P_IND(ctx, "        ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_committed_t_");
      P(ctx, " = _kk_tri_t;\n");
      P_IND(ctx, "      }\n");
      P_IND(ctx, "      continue;\n");
      P_IND(ctx, "    }\n");

      /* 7. Present candidate (non-opaque triangle or AABB).  Every candidate
       * has to be presented: rayQueryProceedEXT is specified to hand each one
       * to the application, which may run any-hit logic or count them. */
      P_IND(ctx, "    ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
      P(ctx, " = _kk_cand_type;\n");
      P_IND(ctx, "    return true;\n");
      P_IND(ctx, "  }\n");
      P_IND(ctx, "  return false;\n");
      P(ctx, "})();\n");
   } break;
   case nir_intrinsic_rq_load: {
      nir_deref_instr *rq_deref = rq_deref_from_src(&instr->src[0]);
      bool committed = nir_intrinsic_committed(instr);
      const char *committed_prefix = committed ? "committed" : "candidate";
      nir_ray_query_value value = nir_intrinsic_ray_query_value(instr);

      switch (value) {
      case nir_ray_query_value_intersection_type:
         /* Metal's intersection_type enum: none=0, triangle=1, bounding_box=2 */
         /* Vulkan candidate types: triangle=0, AABB=1 */
         /* Vulkan committed types: none=0, triangle=1, generated=2 */
         /* For candidates, we need to subtract 1 to convert Metal->Vulkan */
         if (committed) {
            P(ctx, "(uint)");
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_committed_intersection_type();\n");
         } else {
            /* Store the Metal intersection type for later use in confirm, then
             * convert to Vulkan */
            P(ctx, "(");
            P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
            P(ctx, " = (uint)");
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_candidate_intersection_type(), ");
            P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
            P(ctx, " - 1u);\n");
         }
         break;
      case nir_ray_query_value_intersection_t:
         if (committed) {
            /* For committed intersections, check if it's generated (AABB) */
            /* If the intersection type is bounding_box, use stored generated_t */
            P(ctx, "(");
            P_RQ(ctx, rq_deref);
            P(ctx,
              ".get_committed_intersection_type() == raytracing::intersection_type::bounding_box ? ");
            P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
            P(ctx, " : ");
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_committed_distance());\n");
         } else {
            /* For candidate intersections, use Metal's triangle distance */
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_candidate_triangle_distance();\n");
         }
         break;
      case nir_ray_query_value_intersection_instance_custom_index:
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_user_instance_id();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_instance_id:
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_instance_id();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_geometry_index:
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_geometry_id();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_primitive_index:
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_primitive_id();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_barycentrics:
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_triangle_barycentric_coord();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_front_face:
         /* Opposite winding order btwn Metal and Vulkan */
         P_RQ(ctx, rq_deref);
         P(ctx, ".is_%s_triangle_front_facing() == false;\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_object_ray_direction:
         /* Metal provides object-space ray direction directly */
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_ray_direction();\n", committed_prefix);
         break;
      case nir_ray_query_value_intersection_object_ray_origin:
         /* Metal provides object-space ray origin directly */
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_ray_origin();\n", committed_prefix);
         break;
      case nir_ray_query_value_tmin:
         /* Metal doesn't provide tmin via ray query, use stored value from
          * initialize */
         P_RQ_HELPER(ctx, rq_deref, "_kk_ray_");
         P(ctx, ".min_distance;\n");
         break;
      case nir_ray_query_value_world_ray_direction:
         /* Metal only provides object-space, transform to world-space */
         /* For direction vectors (w=0), only rotation/scale applies */
         {
            P(ctx, "(");
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_object_to_world_transform() * float4(",
              committed_prefix);
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_ray_direction(), 0.0)).xyz;\n", committed_prefix);
         }
         break;
      case nir_ray_query_value_world_ray_origin:
         /* Metal only provides object-space, transform to world-space */
         /* For origin points (w=1), translation applies */
         {
            P(ctx, "(");
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_object_to_world_transform() * float4(",
              committed_prefix);
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_ray_origin(), 1.0)).xyz;\n", committed_prefix);
         }
         break;
      case nir_ray_query_value_intersection_object_to_world:
         if (nir_intrinsic_has_column(instr)) {
            /* Accessing a specific column of the matrix */
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_object_to_world_transform()[%u];\n",
              committed_prefix, nir_intrinsic_column(instr));
         } else {
            /* Returning the entire matrix */
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_object_to_world_transform();\n", committed_prefix);
         }
         break;
      case nir_ray_query_value_intersection_world_to_object:
         if (nir_intrinsic_has_column(instr)) {
            /* Accessing a specific column of the matrix */
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_world_to_object_transform()[%u];\n",
              committed_prefix, nir_intrinsic_column(instr));
         } else {
            /* Returning the entire matrix */
            P_RQ(ctx, rq_deref);
            P(ctx, ".get_%s_world_to_object_transform();\n", committed_prefix);
         }
         break;
      case nir_ray_query_value_intersection_candidate_aabb_opaque:
         /* Use software-resolved opacity from rq_proceed instead of Metal's
          * is_candidate_non_opaque_bounding_box() which is incorrect due to
          * force_opacity(non_opaque) default */
         P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_opaque_");
         P(ctx, ";\n");
         break;
      case nir_ray_query_value_intersection_instance_sbt_index: {
         /* SBT offset is stored in a buffer whose address is in the AS header.
          * AS header layout (extended):
          * - offset 64 bytes (= 8 uint64_t): uint64_t
          *   sbt_offsets_buffer_address
          * - offset 72 bytes: uint32_t instance_count
          *
          * The AS header address is stored in _kk_as_header_<rayquery>
          * variable (uint64_t). We need to: read sbt buffer addr from AS
          * header, index by instance_id */

         // Stored in bottom 24 bits of the side-buffer integer
         P(ctx, "(((device uint32_t*)*((device uint64_t*)");
         P_RQ_HELPER(ctx, rq_deref,
                     "_kk_as_header_"); /* _kk_as_header_rayQuery0 */
         P(ctx, " + 8))[");
         P_RQ(ctx, rq_deref);
         P(ctx, ".get_%s_instance_id()]) & 0x00FFFFFF;\n", committed_prefix);
         break;
      }
      case nir_ray_query_value_flags:
         P_RQ_HELPER(ctx, rq_deref, "_kk_rq_flags_");
         P(ctx, ";\n");
         break;
      default:
         UNREACHABLE("Unimplemented ray query value");
         P(ctx, "/* Unimplemented ray query value %d */ 0;\n", value);
         break;
      }
   } break;
   case nir_intrinsic_rq_confirm_intersection: {
      nir_deref_instr *rq_deref = rq_deref_from_src(&instr->src[0]);
      /* Use stored candidate type to determine how to commit */
      /* Metal intersection_type: triangle=1, bounding_box=2 */
      P_IND(ctx, "if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
      P(ctx, " == 1u) {\n");
      /* rayQueryConfirmIntersectionEXT commits the current candidate
       * unconditionally.  Record what was committed so the proceed loop can
       * honour terminate-on-first-hit and keep the closest opaque hit. */
      P_IND(ctx, "  float _kk_candidate_t = ");
      P_RQ(ctx, rq_deref);
      P(ctx, ".get_candidate_triangle_distance();\n");
      P_IND(ctx, "  ");
      P_RQ(ctx, rq_deref);
      P(ctx, ".commit_triangle_intersection();\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " = true;\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_committed_t_");
      P(ctx, " = _kk_candidate_t;\n");
      P_IND(ctx, "} else if (");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_candidate_type_");
      P(ctx, " == 2u) {\n");
      P_IND(ctx, "  ");
      P_RQ(ctx, rq_deref);
      P(ctx, ".commit_bounding_box_intersection(");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, ");\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " = true;\n");
      P_IND(ctx, "  ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_committed_t_");
      P(ctx, " = ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, ";\n");
      P_IND(ctx, "}\n");
   } break;
   case nir_intrinsic_rq_terminate: {
      nir_deref_instr *rq_deref = rq_deref_from_src(&instr->src[0]);
      P_IND(ctx, "");
      P_RQ(ctx, rq_deref);
      P(ctx, ".abort();\n");
   } break;
   case nir_intrinsic_rq_generate_intersection: {
      nir_deref_instr *rq_deref = rq_deref_from_src(&instr->src[0]);
      /* Store the generated t value */
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, " = ");
      src_to_msl(ctx, &instr->src[1]); /* t value */
      P(ctx, ";\n");
      /* In Vulkan, generate makes this the candidate intersection.
       * In Metal, we need to commit it immediately for ray queries.
       * This matches Vulkan semantics where the generated intersection
       * becomes available for querying. */
      P_IND(ctx, "");
      P_RQ(ctx, rq_deref);
      P(ctx, ".commit_bounding_box_intersection(");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, ");\n");
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_has_committed_");
      P(ctx, " = true;\n");
      P_IND(ctx, "");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_committed_t_");
      P(ctx, " = ");
      P_RQ_HELPER(ctx, rq_deref, "_kk_rq_generated_t_");
      P(ctx, ";\n");
   } break;
   case nir_intrinsic_load_ray_launch_id:
      // In raygen, this is a kernel parameter; in other shaders, from rt_ctx
      if (ctx->shader->info.stage == MESA_SHADER_RAYGEN) {
         P(ctx, "gl_RayLaunchIDEXT;\n");
      } else {
         P(ctx, "rt_ctx.ray_launch_id;\n");
      }
      break;
   case nir_intrinsic_load_ray_launch_size:
      // In raygen, this is a kernel parameter; in other shaders, from rt_ctx
      if (ctx->shader->info.stage == MESA_SHADER_RAYGEN) {
         P(ctx, "gl_RayLaunchSizeEXT;\n");
      } else {
         P(ctx, "rt_ctx.ray_launch_size;\n");
      }
      break;
   case nir_intrinsic_trace_ray: {
      //   0. Acceleration Structure
      //   1. Ray Flags
      //   2. Cull Mask
      //   3. SBT Offset
      //   4. SBT Stride
      //   5. Miss shader index
      //   6. Ray Origin
      //   7. Ray Tmin
      //   8. Ray Direction
      //   9. Ray Tmax
      //   10. Payload

      P_IND(
         ctx,
         "// Set stack_ptr for recursion level (following lavapipe design)\n");
      P_IND(ctx, "{\n");
      ctx->indentlevel++;
      P_IND(ctx, "uint32_t _saved_stack_ptr_trace = rt_ctx.stack_ptr;\n");
      P_IND(ctx, "rt_ctx.stack_ptr += %u;  // current shader scratch size\n",
            ctx->shader->scratch_size);

      // Calculate shader_call_data_offset (lavapipe line 746)
      // Formula: shader_call_data_offset = payload_offset - caller_scratch_size
      P_IND(ctx, "rt_ctx.shader_call_data_offset = ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_PAYLOAD]);
      P(ctx, " - %u;  // payload_offset - caller_scratch_size\n",
        ctx->shader->scratch_size);

      P_IND(ctx, "trace_ray_recursive(\n");
      P_IND(ctx, "    buf0, sampler_table,\n");
      P_IND(ctx, "   _kk_ift,\n");
      P_IND(ctx, "   *(constant instance_acceleration_structure*)(");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_ACCEL_STRUCT]);
      P(ctx, "),\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_SBT_RECORD_OFFSET]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_SBT_RECORD_STRIDE]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_MISS_INDEX]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_ORIGIN]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_TMIN]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_DIRECTION]);
      P(ctx, ",\n");

      // Spec allows hits when ray len is 0, metal doesn't. Nudge tmax and save
      // original for clamping.
      P_IND(ctx, "   max(");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_TMIN]);
      P(ctx, " + 1e-7f, ")
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_TMAX]);
      P(ctx, "),\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_RAY_FLAGS]);
      P(ctx, ",\n");

      P_IND(ctx, "   ");
      src_to_msl(ctx, &instr->src[RT_TRACE_RAY_CULL_MASK]);
      P(ctx, ",\n");

      // Pass rt_ctx by reference (contains payload, launch ID/size, scratch
      // buffer)
      P_IND(ctx, "   rt_ctx\n");

      P_IND(ctx, ");\n");
      P_IND(
         ctx,
         "rt_ctx.stack_ptr = _saved_stack_ptr_trace;  // Restore after trace\n");
      ctx->indentlevel--;
      P_IND(ctx, "}\n");
      break;
   }
   case nir_intrinsic_report_ray_intersection:
      // 0: hit t
      // 1: hit kind
      P_IND(ctx, "bb.accept = report_ray_intersection(");
      src_to_msl(ctx, &instr->src[RT_REPORT_INTERSECTION_RAY_T]);
      P(ctx, ", ");
      src_to_msl(ctx, &instr->src[RT_REPORT_INTERSECTION_HIT_KIND]);
      P(ctx, ", rt_ctx);\n");
      P_IND(ctx, "bb.hit_t = rt_ctx.hit_distance;\n");
      // propagate ray termination
      P_IND(ctx, "if (rt_ctx.ray_terminated) {\n");
      P_IND(ctx, "  return bb;\n");
      P_IND(ctx, "}\n");

      P_IND(ctx, "if ((rt_ctx.ray_flags & 0x04u) != 0) {\n");
      P_IND(ctx, "  return bb;\n");
      P_IND(ctx, "}\n");
      break;
   case nir_intrinsic_load_ray_t_min:
      P_IND(ctx, "rt_ctx.ray_obj.min_distance;\n");
      break;
   case nir_intrinsic_load_ray_t_max:
      // In closest hit, any-hit, and intersection shaders, RayTmax is the hit
      // distance (parametric t value of the current/closest intersection).
      // In miss and raygen shaders, it's the original maximum ray distance.
      if (ctx->shader->info.stage == MESA_SHADER_CLOSEST_HIT ||
          ctx->shader->info.stage == MESA_SHADER_ANY_HIT ||
          ctx->shader->info.stage == MESA_SHADER_INTERSECTION) {
         P_IND(ctx, "rt_ctx.hit_distance;\n");
      } else {
         P_IND(ctx, "rt_ctx.ray_obj.max_distance;\n");
      }
      break;
   case nir_intrinsic_load_ray_instance_custom_index:
      P_IND(ctx, "rt_ctx.instance_custom_index;\n");
      break;
   case nir_intrinsic_ignore_ray_intersection:
      // Set flag to ignore this intersection in any-hit shader
      // The flag is checked after any-hit returns to skip closest-hit
      P_IND(ctx, "rt_ctx.intersection_ignored = true;\n");
      break;
   case nir_intrinsic_terminate_ray:
      // Set flag to terminate ray traversal
      P_IND(ctx, "rt_ctx.ray_terminated = true;\n");
      break;
   case nir_intrinsic_load_ray_world_direction:
      P_IND(ctx, "rt_ctx.world_ray_direction;\n");
      break;
   case nir_intrinsic_load_ray_world_origin:
      P_IND(ctx, "rt_ctx.world_ray_origin;\n");
      break;
   case nir_intrinsic_load_ray_object_direction:
      P_IND(ctx, "rt_ctx.object_ray_direction;\n");
      break;
   case nir_intrinsic_load_ray_object_origin:
      P_IND(ctx, "rt_ctx.object_ray_origin;\n");
      break;
   case nir_intrinsic_load_ray_world_to_object:
      if (nir_intrinsic_has_column(instr)) {
         unsigned col = nir_intrinsic_column(instr);
         P_IND(ctx, "rt_ctx.world_to_object[%u];\n", col);
      } else {
         P_IND(ctx, "rt_ctx.world_to_object;\n");
      }
      break;
   case nir_intrinsic_load_ray_object_to_world:
      if (nir_intrinsic_has_column(instr)) {
         unsigned col = nir_intrinsic_column(instr);
         P_IND(ctx, "rt_ctx.object_to_world[%u];\n", col);
      } else {
         P_IND(ctx, "rt_ctx.object_to_world;\n");
      }
      break;
   case nir_intrinsic_load_ray_flags:
      P_IND(ctx, "rt_ctx.ray_flags;\n");
      break;
   case nir_intrinsic_load_ray_hit_kind:
      P_IND(ctx, "rt_ctx.hit_kind;\n");
      break;
   case nir_intrinsic_execute_callable: {
      // Handle callable shader invocation
      // src[0] = callable shader index
      // src[1] = payload pointer
      P_IND(ctx, "{\n");
      ctx->indentlevel++;

      // Load callable SBT address and stride
      P_IND(
         ctx,
         "uint64_t sbt_callable_base_addr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
         ctx->sbt.callable_addr_offset);
      P_IND(
         ctx,
         "uint32_t sbt_callable_stride = *(constant uint32_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
         ctx->sbt.callable_stride_offset);

      // Get callable index and calculate SBT record address
      P_IND(ctx, "uint callable_index = ");
      src_to_msl(ctx, &instr->src[0]);
      P(ctx, ";\n");
      P_IND(
         ctx,
         "uint64_t callable_record_addr = sbt_callable_base_addr + (callable_index * sbt_callable_stride);\n");
      P_IND(
         ctx,
         "uint32_t callable_group_handle = *(constant uint32_t*)callable_record_addr;\n");
      P_IND(ctx, "ulong shader_record_ptr = callable_record_addr + 32;\n");

      // Save and update stack_ptr for callable's scratch space
      // Following lavapipe's approach: increment by CURRENT shader's scratch size
      P_IND(ctx, "uint32_t _saved_stack_ptr_callable = rt_ctx.stack_ptr;\n");
      P_IND(ctx, "rt_ctx.stack_ptr += %u;  // current shader scratch size\n",
            ctx->shader->scratch_size);

      // Formula from lavapipe line 459: shader_call_data_offset = payload -
      // stack_size
      P_IND(ctx, "rt_ctx.shader_call_data_offset = ");
      src_to_msl(ctx, &instr->src[1]);
      P(ctx, " - %u;  // callable_data_offset - caller_scratch_size\n",
        ctx->shader->scratch_size);

      // Dispatch based on group handle
      P_IND(ctx, "switch (callable_group_handle) {\n");
      ctx->indentlevel++;
      for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
         struct kk_rt_group *group = &ctx->groups[group_idx];
         if (group->type != VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
            continue;
         bool has_callable = false;
         for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
              stage_idx++) {
            if (group->stages[stage_idx].stage == MESA_SHADER_CALLABLE) {
               has_callable = true;
               break;
            }
         }
         if (has_callable) {
            P_IND(
               ctx,
               "case %u: callable_%u(buf0, sampler_table, shader_record_ptr, rt_ctx); break;\n",
               group_idx, group_idx);
         }
      }
      ctx->indentlevel--;
      P_IND(ctx, "}\n");

      P_IND(ctx, "rt_ctx.stack_ptr = _saved_stack_ptr_callable;  // Restore\n");

      ctx->indentlevel--;
      P_IND(ctx, "}\n");
      break;
   }
   case nir_intrinsic_load_shader_record_ptr:
      // In callable shaders, this is passed as a parameter (shader_record_ptr)
      if (ctx->shader->info.stage == MESA_SHADER_CALLABLE) {
         P(ctx, "shader_record_ptr;\n");
      } else {
         // For raygen, hit, and miss shaders, read from rt_ctx
         P(ctx, "rt_ctx.shader_record_ptr;\n");
      }
      break;
   case nir_intrinsic_load_ray_geometry_index:
      P_IND(ctx, "rt_ctx.geometry_id;\n");
      break;
   case nir_intrinsic_load_cull_mask:
      P_IND(ctx, "rt_ctx.cull_mask;\n");
      break;
   default:
      P_IND(ctx, "Unknown intrinsic %s\n", info->name);
   }
}

static nir_src *
nir_tex_get_src(struct nir_tex_instr *tex, nir_tex_src_type type)
{
   int idx = nir_tex_instr_src_index(tex, type);
   if (idx == -1)
      return NULL;
   return &tex->src[idx].src;
}

static void
tex_coord_swizzle(struct nir_to_msl_ctx *ctx, nir_tex_instr *tex)
{
   texture_src_coord_swizzle(ctx, nir_tex_get_src(tex, nir_tex_src_coord),
                             tex->coord_components, false, tex->is_array);
}

static void
tex_to_msl(struct nir_to_msl_ctx *ctx, nir_tex_instr *tex)
{
   nir_src *texhandle = nir_tex_get_src(tex, nir_tex_src_texture_handle);
   nir_src *sampler = nir_tex_get_src(tex, nir_tex_src_sampler_handle);
   // Projectors have to be lowered away to regular arithmetic
   assert(!nir_tex_get_src(tex, nir_tex_src_projector));

   P_IND(ctx, "t%d = ", tex->def.index);

   switch (tex->op) {
   case nir_texop_tex:
   case nir_texop_txb:
   case nir_texop_txl:
   case nir_texop_txd: {
      nir_src *bias = nir_tex_get_src(tex, nir_tex_src_bias);
      nir_src *lod = nir_tex_get_src(tex, nir_tex_src_lod);
      nir_src *ddx = nir_tex_get_src(tex, nir_tex_src_ddx);
      nir_src *ddy = nir_tex_get_src(tex, nir_tex_src_ddy);
      nir_src *min_lod_clamp = nir_tex_get_src(tex, nir_tex_src_min_lod);
      nir_src *offset = nir_tex_get_src(tex, nir_tex_src_offset);
      nir_src *comparator = nir_tex_get_src(tex, nir_tex_src_comparator);
      src_to_msl(ctx, texhandle);
      if (comparator) {
         P(ctx, ".sample_compare(");
      } else {
         P(ctx, ".sample(");
      }
      src_to_msl(ctx, sampler);
      P(ctx, ", ");
      tex_coord_swizzle(ctx, tex);
      if (comparator) {
         P(ctx, ", ");
         src_to_msl(ctx, comparator);
      }
      if (bias) {
         P(ctx, ", bias(");
         src_to_msl(ctx, bias);
         P(ctx, ")");
      }
      if (lod) {
         P(ctx, ", level(");
         src_to_msl(ctx, lod);
         P(ctx, ")");
      }
      if (ddx) {
         P(ctx, ", gradient%s(", texture_dim(tex->sampler_dim));
         src_to_msl(ctx, ddx);
         P(ctx, ", ");
         src_to_msl(ctx, ddy);
         P(ctx, ")");
      }
      if (min_lod_clamp) {
         P(ctx, ", min_lod_clamp(");
         src_to_msl(ctx, min_lod_clamp);
         P(ctx, ")");
      }
      if (offset) {
         P(ctx, ", ");
         src_to_msl(ctx, offset);
      }
      P(ctx, ");\n");
      break;
   }
   case nir_texop_txf: {
      src_to_msl(ctx, texhandle);
      P(ctx, ".read(");
      tex_coord_swizzle(ctx, tex);
      nir_src *lod = nir_tex_get_src(tex, nir_tex_src_lod);
      if (lod) {
         P(ctx, ", ");
         src_to_msl(ctx, lod);
      }
      P(ctx, ");\n");
      break;
   }
   case nir_texop_txf_ms:
      src_to_msl(ctx, texhandle);
      P(ctx, ".read(");
      tex_coord_swizzle(ctx, tex);
      P(ctx, ", ");
      src_to_msl(ctx, nir_tex_get_src(tex, nir_tex_src_ms_index));
      P(ctx, ");\n");
      break;
   case nir_texop_txs: {
      nir_src *lod = nir_tex_get_src(tex, nir_tex_src_lod);
      if (tex->def.num_components > 1u) {
         P(ctx, "%s%d(", tex_type_name(tex->dest_type),
           tex->def.num_components);
      } else {
         P(ctx, "%s(", tex_type_name(tex->dest_type));
      }
      src_to_msl(ctx, texhandle);
      P(ctx, ".get_width(")
      if (lod && tex->sampler_dim != GLSL_SAMPLER_DIM_MS &&
          tex->sampler_dim != GLSL_SAMPLER_DIM_BUF)
         src_to_msl(ctx, lod);
      P(ctx, ")");
      if (tex->sampler_dim != GLSL_SAMPLER_DIM_1D &&
          tex->sampler_dim != GLSL_SAMPLER_DIM_BUF) {
         P(ctx, ", ");
         src_to_msl(ctx, texhandle);
         P(ctx, ".get_height(");
         if (lod && tex->sampler_dim != GLSL_SAMPLER_DIM_MS &&
             tex->sampler_dim != GLSL_SAMPLER_DIM_BUF)
            src_to_msl(ctx, lod);
         P(ctx, ")");
      }
      if (tex->sampler_dim == GLSL_SAMPLER_DIM_3D) {
         P(ctx, ", ");
         src_to_msl(ctx, texhandle);
         P(ctx, ".get_depth(");
         if (lod)
            src_to_msl(ctx, lod);
         P(ctx, ")");
      }
      if (tex->is_array) {
         P(ctx, ", ");
         src_to_msl(ctx, texhandle);
         P(ctx, ".get_array_size()");
      }
      P(ctx, ");\n")
      break;
   }
   case nir_texop_query_levels:
      src_to_msl(ctx, texhandle);
      P(ctx, ".get_num_mip_levels();\n");
      break;
   case nir_texop_tg4: {
      nir_src *offset = nir_tex_get_src(tex, nir_tex_src_offset);
      nir_src *comparator = nir_tex_get_src(tex, nir_tex_src_comparator);
      src_to_msl(ctx, texhandle);
      if (comparator) {
         P(ctx, ".gather_compare(");
      } else {
         P(ctx, ".gather(");
      }
      src_to_msl(ctx, sampler);
      P(ctx, ", ");
      tex_coord_swizzle(ctx, tex);
      if (comparator) {
         P(ctx, ", ");
         src_to_msl(ctx, comparator);
      }

      /* SPIR-V does not allow offsets for cube samplers (neither does MSL).
       * nir_opt_constant_folding will remove offsets that are 0, so we need to
       * add them here. */
      if (offset) {
         P(ctx, ", ");
         src_to_msl(ctx, offset);
      } else if (tex->sampler_dim != GLSL_SAMPLER_DIM_CUBE) {
         P(ctx, ", int2(0)");
      }

      /* Non-depth textures require component */
      if (!comparator) {
         P(ctx, ", component::%c", "xyzw"[tex->component]);
      }

      P(ctx, ");\n");
      break;
   }

   case nir_texop_texture_samples:
      src_to_msl(ctx, texhandle);
      P(ctx, ".get_num_samples();\n");
      break;
   case nir_texop_lod: {
      nir_src *coord = nir_tex_get_src(tex, nir_tex_src_coord);
      nir_src *bias = nir_tex_get_src(tex, nir_tex_src_bias);
      nir_src *min = nir_tex_get_src(tex, nir_tex_src_min_lod);
      nir_src *max = nir_tex_get_src(tex, nir_tex_src_max_lod_kk);
      /* Delegate the mip layer clamping to Metal, then apply bias and clamp
       * again to ensure we are within expected LOD. */
      P(ctx, "float2(clamp(")
      src_to_msl(ctx, texhandle);
      P(ctx, ".calculate_clamped_lod(");
      src_to_msl(ctx, sampler);
      P(ctx, ", ");
      src_to_msl(ctx, coord);
      P(ctx, ") + ");
      src_to_msl(ctx, bias);
      P(ctx, ", ");
      src_to_msl(ctx, min);
      P(ctx, ", ");
      src_to_msl(ctx, max);
      P(ctx, "), ");
      src_to_msl(ctx, texhandle);
      P(ctx, ".calculate_unclamped_lod(");
      src_to_msl(ctx, sampler);
      P(ctx, ", ");
      src_to_msl(ctx, coord);
      P(ctx, ")");
      P(ctx, ");\n");
      break;
   }
   default:
      assert(!"Unsupported texture op");
   }
}

static void
emit_rt_halt(struct nir_to_msl_ctx *ctx)
{
   P_IND(ctx, "//TODO: halt\n");
   P_IND(ctx, "return;\n");
}

static void
jump_instr_to_msl(struct nir_to_msl_ctx *ctx, nir_jump_instr *jump)
{
   switch (jump->type) {
   case nir_jump_halt:
      if (mesa_shader_stage_is_rt(ctx->shader->info.stage)) {
         emit_rt_halt(ctx);
         break;
      }
      P_IND(ctx, "TODO: halt\n");
      assert(!"Unimplemented");
      break;
   case nir_jump_abort:
      P_IND(ctx, "TODO: abort\n");
      assert(!"Unimplemented");
      break;
   case nir_jump_break:
      /* KK_WORKAROUND_9 */
      if (!ctx->shader->info.maximally_reconverges ||
          (ctx->disabled_workarounds & BITFIELD64_BIT(9))) {
         P_IND(ctx, "break;\n");
      } else {
         P_IND(ctx, "if ((ulong)simd_active_threads_mask()) break;\n");
      }
      break;
   case nir_jump_continue:
      P_IND(ctx, "continue;\n");
      break;
   case nir_jump_return:
      assert(!"functions should have been inlined by now");
      break;
   case nir_jump_goto:
   case nir_jump_goto_if:
      assert(!"Unstructured control flow not supported");
      break;
   }
}

static const char *
alu_fp_math_mode_pragma(const nir_alu_instr *alu)
{
   unsigned fp_math_ctrl = alu->fp_math_ctrl;

   /* TODO_KOSMICKRISP Investigate why bcsel do not have inf nan preserve */
   if (alu->op == nir_op_bcsel) {
      for (unsigned i = 0; i < 3; i++) {
         const nir_instr *parent = nir_def_instr(alu->src[i].src.ssa);
         if (parent->type == nir_instr_type_alu) {
            const nir_alu_instr *src_alu = nir_instr_as_alu(parent);
            fp_math_ctrl |= src_alu->fp_math_ctrl;
         }
      }
   }

   if (fp_math_ctrl & (nir_fp_no_contract | nir_fp_no_reassoc))
      return "safe";

   /* TODO_KOSMICKRISP nir_fp_preserve_signed_zero should be preserved even if
    * fast math, but we are just being overly cautious here, probably not
    * needed. */
   if (fp_math_ctrl & (nir_fp_preserve_inf | nir_fp_preserve_nan |
                       nir_fp_preserve_signed_zero))
      return "relaxed";
   return NULL;
}

static void
ray_query_deref_var_to_msl(struct nir_to_msl_ctx *ctx, nir_deref_instr *deref)
{
   assert(deref->deref_type == nir_deref_type_var);
   nir_variable *var = nir_deref_instr_get_variable(deref);
   const char *query_name = get_ray_query_name(ctx, var);
   P_IND(ctx, "raytracing::intersection_query<%s, %s> %s;\n",
         "raytracing::instancing", "raytracing::triangle_data", query_name);
   P_IND(ctx, "uint _kk_rq_mask_%s = 0xFF;\n", query_name);
   P_IND(ctx, "raytracing::intersection_params _kk_rq_params_%s;\n",
         query_name);
   P_IND(ctx, "raytracing::ray _kk_ray_%s;\n", query_name);
   P_IND(ctx, "instance_acceleration_structure _kk_as_%s;\n", query_name);
   P_IND(ctx, "uint64_t _kk_as_header_%s = 0;\n",
         query_name); /* AS header address for SBT lookups */
   P_IND(ctx, "uint _kk_rq_flags_%s = 0;\n", query_name);
   P_IND(ctx, "float _kk_rq_generated_t_%s = 0.0f;\n", query_name);
   P_IND(ctx, "uint _kk_rq_candidate_type_%s = 0;\n", query_name);
   P_IND(ctx, "bool _kk_rq_candidate_opaque_%s = false;\n", query_name);
   /* Committed intersection tracking: lets rq_proceed honour
    * terminate-on-first-hit and keep the closest opaque hit. */
   P_IND(ctx, "bool _kk_rq_has_committed_%s = false;\n", query_name);
   P_IND(ctx, "float _kk_rq_committed_t_%s = 0.0f;\n", query_name);
}

static bool
deref_var_is_ray_query(nir_deref_instr *deref)
{
   /* Walk the deref chain to find the base variable.
    * For arrays like rayQueries[i], we have: deref_var -> deref_array
    */
   nir_variable *var = nir_deref_instr_get_variable(deref);
   if (!var)
      return false;
   return var->data.ray_query != 0;
}

static void
instr_to_msl(struct nir_to_msl_ctx *ctx, nir_instr *instr)
{
   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      const char *math_mode = alu_fp_math_mode_pragma(alu);
      if (math_mode) {
         P_IND(ctx, "{\n");
         P_IND(ctx, "#pragma METAL fp math_mode(%s)\n", math_mode);
      }
      P_IND(ctx, "t%d = ", alu->def.index);
      alu_to_msl(ctx, alu);
      P(ctx, ";\n");
      if (math_mode)
         P_IND(ctx, "}\n");
      break;
   }
   case nir_instr_type_deref: {
      nir_deref_instr *deref = nir_instr_as_deref(instr);
      if (deref_var_is_ray_query(deref)) {
         break;
      }
   }
      assert(!"We should have lowered derefs by now");
      break;
   case nir_instr_type_call:
   case nir_instr_type_cmat_call:
      assert(!"We should have inlined all functions by now");
      break;
   case nir_instr_type_tex:
      tex_to_msl(ctx, nir_instr_as_tex(instr));
      break;
   case nir_instr_type_intrinsic:
      intrinsic_to_msl(ctx, nir_instr_as_intrinsic(instr));
      break;
   case nir_instr_type_load_const:
      // consts get inlined into their uses
      break;
   case nir_instr_type_jump:
      jump_instr_to_msl(ctx, nir_instr_as_jump(instr));
      break;
   case nir_instr_type_undef:
      // undefs get inlined into their uses (and we shouldn't see them hopefully)
      break;
   case nir_instr_type_phi:
      assert(!"NIR should be taken out of SSA");
      break;
   }
}

void
cf_node_to_metal(struct nir_to_msl_ctx *ctx, nir_cf_node *node)
{
   switch (node->type) {
   case nir_cf_node_block: {
      nir_block *block = nir_cf_node_as_block(node);
      nir_foreach_instr(instr, block) {
         instr_to_msl(ctx, instr);
      }
      break;
   }
   case nir_cf_node_if: {
      nir_if *ifnode = nir_cf_node_as_if(node);
      P_IND(ctx, "if (");
      src_to_msl(ctx, &ifnode->condition);
      P(ctx, ") {\n");
      ctx->indentlevel++;
      foreach_list_typed(nir_cf_node, node, node, &ifnode->then_list) {
         cf_node_to_metal(ctx, node);
      }
      ctx->indentlevel--;
      if (!nir_cf_list_is_empty_block(&ifnode->else_list)) {
         P_IND(ctx, "} else {\n");
         ctx->indentlevel++;
         foreach_list_typed(nir_cf_node, node, node, &ifnode->else_list) {
            cf_node_to_metal(ctx, node);
         }
         ctx->indentlevel--;
      }
      P_IND(ctx, "}\n");
      break;
   }
   case nir_cf_node_loop: {
      nir_loop *loop = nir_cf_node_as_loop(node);
      assert(!nir_loop_has_continue_construct(loop));
      /* KK_WORKAROUND_2 */
      if (ctx->disabled_workarounds & BITFIELD64_BIT(2)) {
         P_IND(ctx, "while (true) {\n");
      } else {
         P_IND(ctx,
               "for (uint64_t no_crash = 0u; no_crash < %" PRIu64
               "; ++no_crash) {\n",
               UINT64_MAX);
      }
      ctx->indentlevel++;
      foreach_list_typed(nir_cf_node, node, node, &loop->body) {
         cf_node_to_metal(ctx, node);
      }
      ctx->indentlevel--;
      P_IND(ctx, "}\n");
      break;
   }
   case nir_cf_node_function:
      assert(!"All functions are supposed to be inlined");
   }
}

void
emit_output_return(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   if (shader->info.stage == MESA_SHADER_VERTEX ||
       shader->info.stage == MESA_SHADER_FRAGMENT)
      P_IND(ctx, "return out;\n");
   if (shader->info.stage == MESA_SHADER_INTERSECTION)
      P_IND(ctx, "return bb;\n");
}

void
rename_main_entrypoint(struct nir_shader *nir)
{
   /* Rename entrypoint to avoid MSL limitations after we've removed all others.
    * We don't really care what it's named as long as it's not "main"
    */
   const char *entrypoint_name = "main_entrypoint";
   nir_function_impl *entrypoint = nir_shader_get_entrypoint(nir);
   struct nir_function *function = entrypoint->function;
   ralloc_free((void *)function->name);
   function->name = ralloc_strdup(function, entrypoint_name);
}

static bool
kk_scalarize_filter(const nir_instr *instr, const void *data)
{
   if (instr->type != nir_instr_type_alu)
      return false;
   return true;
}

void
msl_preprocess_nir(struct nir_shader *nir)
{
   /* First, inline away all the functions */
   NIR_PASS(_, nir, nir_lower_variable_initializers, nir_var_function_temp);
   NIR_PASS(_, nir, nir_lower_returns);
   NIR_PASS(_, nir, nir_inline_functions);
   NIR_PASS(_, nir, nir_opt_deref);
   nir_remove_non_entrypoints(nir);

   /* nir_lower_io_to_temporaries is required before nir_lower_blend since the
    * blending pass sinks writes to the end of the block where we may have a
    * jump, which is illegal.
    */
   NIR_PASS(_, nir, nir_lower_io_vars_to_temporaries,
            nir_shader_get_entrypoint(nir), nir_var_shader_out);
   NIR_PASS(_, nir, nir_lower_global_vars_to_local);
   NIR_PASS(_, nir, nir_split_var_copies);
   NIR_PASS(_, nir, nir_split_struct_vars, nir_var_function_temp);
   NIR_PASS(_, nir, nir_split_array_vars, nir_var_function_temp);
   NIR_PASS(_, nir, nir_split_per_member_structs);
   NIR_PASS(_, nir, nir_lower_continue_constructs);

   NIR_PASS(_, nir, nir_lower_frexp);

   NIR_PASS(_, nir, nir_lower_vars_to_ssa);
   NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_function_temp, NULL);

   /* SPIR-V passes a combined image/sampler to a function by value: it packs
    * the image and sampler derefs into a vec2 stored through a function_temp.
    * The common runtime folds this away after inlining, but the temp survives
    * into the driver (it never runs vars_to_ssa). The vars_to_ssa above then
    * promotes it and re-exposes deref_cast(mov(vec2(deref,deref).<comp>)),
    * where the cast no longer sits on a deref, so the descriptor-aware passes
    * (ycbcr, descriptors) can't recover the variable via nir_src_as_deref().
    * Refold the packing so the casts rest on the source derefs again. */
   NIR_PASS(_, nir, nir_opt_copy_prop);
   NIR_PASS(_, nir, nir_opt_constant_folding);
   NIR_PASS(_, nir, nir_opt_deref);

   nir_move_options move_all = nir_move_const_undef | nir_move_load_ubo |
                               nir_move_load_input | nir_move_load_frag_coord |
                               nir_move_comparisons | nir_move_copies |
                               nir_move_load_ssbo | nir_move_alu;
   NIR_PASS(_, nir, nir_opt_sink, move_all);
   NIR_PASS(_, nir, nir_opt_move, move_all);

   /* lower_system_values needs to go before is_helper_invocation since it will
    * generate discards. */
   NIR_PASS(_, nir, nir_lower_system_values);

   /* nir_lower_vars_to_ssa may remove instructions due to undef values such as
    * store from an undef image sample. Fixes VVL test
    * PositiveShaderImageAccess.UndefImage */
   NIR_PASS(_, nir, nir_opt_dce);

   if (nir->info.stage == MESA_SHADER_FRAGMENT) {
      nir_input_attachment_options input_attachment_options = {};
      NIR_PASS(_, nir, nir_lower_input_attachments, &input_attachment_options);
   }
   NIR_PASS(_, nir, nir_opt_combine_barriers, NULL, NULL);
   NIR_PASS(_, nir, nir_lower_var_copies);
   NIR_PASS(_, nir, nir_split_var_copies);
   NIR_PASS(_, nir, nir_lower_memcpy);

   NIR_PASS(_, nir, nir_split_array_vars,
            nir_var_function_temp | nir_var_shader_in | nir_var_shader_out);
   NIR_PASS(_, nir, nir_lower_alu_to_scalar, kk_scalarize_filter, NULL);

   /* If we do 256 here MSL compiler crashes with
    * dEQP-VK.graphicsfuzz.stable-binarysearch-tree-nested-if-and-conditional */
   NIR_PASS(_, nir, nir_lower_vars_to_scratch, 32,
            glsl_get_natural_size_align_bytes, glsl_get_word_size_align_bytes);
   NIR_PASS(_, nir, nir_lower_indirect_derefs_to_if_else_trees,
            nir_var_function_temp | nir_var_shader_in | nir_var_shader_out,
            UINT32_MAX);

   msl_nir_lower_subgroups(nir);
}

bool
msl_optimize_nir(struct nir_shader *nir)
{
   bool progress;

   /* Ray tracing keeps deref chains that these passes rewrite: the ray-query
    * objects and the payload/hit-attribute derefs both have to survive until
    * the ray tracing lowering has consumed them. Every other stage keeps the
    * full optimization coverage. */
   const bool preserve_rt_derefs =
      mesa_shader_stage_is_rt(nir->info.stage) || nir->info.ray_queries > 0;

   NIR_PASS(_, nir, nir_lower_int64);
   do {
      progress = false;

      NIR_PASS(progress, nir, nir_split_var_copies);
      NIR_PASS(progress, nir, nir_split_struct_vars, nir_var_function_temp);
      NIR_PASS(progress, nir, nir_lower_var_copies);
      NIR_PASS(progress, nir, nir_lower_vars_to_ssa);
      NIR_PASS(progress, nir, nir_opt_undef);
      NIR_PASS(progress, nir, nir_opt_dce);
      NIR_PASS(progress, nir, nir_opt_cse);
      NIR_PASS(progress, nir, nir_opt_dead_cf);
      NIR_PASS(progress, nir, nir_opt_copy_prop);
      if (!preserve_rt_derefs) {
         NIR_PASS(progress, nir, nir_opt_deref);
         NIR_PASS(progress, nir, nir_opt_copy_prop_vars);
         NIR_PASS(progress, nir, nir_opt_dead_write_vars);
         NIR_PASS(progress, nir, nir_opt_combine_stores, nir_var_all);
      }
      NIR_PASS(progress, nir, nir_opt_constant_folding);
      NIR_PASS(progress, nir, nir_remove_dead_variables, nir_var_function_temp,
               NULL);
      NIR_PASS(progress, nir, nir_opt_algebraic);
      NIR_PASS(progress, nir, nir_opt_if, 0);
      NIR_PASS(progress, nir, nir_opt_remove_phis);
      NIR_PASS(progress, nir, nir_opt_loop);
      NIR_PASS(progress, nir, nir_opt_licm, NULL);
      NIR_PASS(progress, nir, nir_lower_pack);
      NIR_PASS(progress, nir, nir_lower_alu_to_scalar, kk_scalarize_filter,
               NULL);
   } while (progress);
   /* nir_opt_shrink_stores needs to go after nir_opt_remove_phis since
    * writes may be dependent on phis. We could have a situation such that the
    * stored vector can be (valid,undef,undef,undef) or
    * (undef,undef,undef,undef). After nir_opt_remove_phis this gets optimized
    * to a single store for x, and nir_opt_shrink_stores will correctly reduce
    * the store. */
   NIR_PASS(_, nir, nir_opt_shrink_stores, false);
   NIR_PASS(_, nir, nir_lower_load_const_to_scalar);
   NIR_PASS(_, nir, nir_opt_constant_folding);
   NIR_PASS(_, nir, nir_opt_dce);
   NIR_PASS(_, nir, msl_nir_lower_algebraic_late);
   NIR_PASS(_, nir, nir_convert_from_ssa, true, false);
   NIR_PASS(_, nir, nir_trivialize_registers);
   NIR_PASS(_, nir, nir_opt_copy_prop);

   return progress;
}

static bool
lower_ballot(nir_builder *b, nir_intrinsic_instr *intrin, void *_unused)
{
   if (intrin->intrinsic != nir_intrinsic_ballot)
      return false;

   b->cursor = nir_before_instr(&intrin->instr);
   nir_def *invocation = nir_load_subgroup_invocation(b);
   nir_def *mask = nir_ishl(b, nir_b2i32(b, intrin->src[0].ssa), invocation);
   nir_def *reduce = nir_reduce(b, mask, .reduction_op = nir_op_ior);
   nir_def_rewrite_uses(&intrin->def, reduce);

   return true;
}

void
msl_preprocess_nir_workarounds(struct nir_shader *nir,
                               uint64_t disabled_workarounds)
{
   /* KK_WORKAROUND_3 */
   if (!(disabled_workarounds & BITFIELD64_BIT(3))) {
      const nir_lower_subgroups_options subgroups_options = {
         .subgroup_size = 32,
         .ballot_bit_size = 32,
         .ballot_components = 1,
         .lower_vote = true,
         .lower_quad_vote = true,
      };
      NIR_PASS(_, nir, nir_lower_subgroups, &subgroups_options);
      NIR_PASS(_, nir, nir_shader_intrinsics_pass, lower_ballot,
               nir_metadata_control_flow, NULL);
   }
}

void
msl_gather_info(struct nir_to_msl_ctx *ctx, struct nir_to_msl_options *options)
{
   nir_function_impl *impl = nir_shader_get_entrypoint(ctx->shader);
   ctx->types = msl_infer_types(ctx->shader);
   ctx->uses_per_draw_data = msl_gather_uses_per_draw_data(ctx->shader);

   /* TODO_KOSMICKRISP
    * Reindex blocks and ssa. This allows us to optimize things we don't at the
    * moment. */
   nir_index_blocks(impl);
   nir_index_ssa_defs(impl);

   if (ctx->shader->info.stage == MESA_SHADER_VERTEX ||
       ctx->shader->info.stage == MESA_SHADER_FRAGMENT) {
      msl_gather_io_info(ctx, ctx->inputs_info, ctx->outputs_info);

      if (ctx->shader->info.stage == MESA_SHADER_FRAGMENT) {
         /* Metal does not have a system value for sample position but an
          * entrypoint "get_sample_position" that take the sample index aka
          * sample id. Ensure we have the required system values present. */
         if (BITSET_TEST(ctx->shader->info.system_values_read,
                         SYSTEM_VALUE_SAMPLE_POS)) {
            BITSET_CLEAR(ctx->shader->info.system_values_read,
                         SYSTEM_VALUE_SAMPLE_POS);
            BITSET_SET(ctx->shader->info.system_values_read,
                       SYSTEM_VALUE_SAMPLE_ID);
         }

         /* In Metal this is a function call. */
         BITSET_CLEAR(ctx->shader->info.system_values_read,
                      SYSTEM_VALUE_HELPER_INVOCATION);

         /* Metal's sample mask has all the bits when we only care about the bit
          * the fragment was generated for. This is why we need to compute it
          * using sample id. */
         if (BITSET_TEST(ctx->shader->info.system_values_read,
                         SYSTEM_VALUE_SAMPLE_MASK_IN))
            BITSET_SET(ctx->shader->info.system_values_read,
                       SYSTEM_VALUE_SAMPLE_ID);

         for (uint32_t i = 0u; i < MAX_DRAW_BUFFERS; ++i) {
            uint32_t location = i + FRAG_RESULT_DATA0;
            ctx->outputs_info[location].num_components =
               options->rts_component_count[i];
         }
      }
   }
}

void
predeclare_ray_queries(struct nir_to_msl_ctx *ctx, nir_function_impl *impl)
{
   /* Track which ray query variables we've already declared */
   struct hash_table *declared_vars = _mesa_pointer_hash_table_create(NULL);

   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_deref)
            continue;
         nir_deref_instr *deref = nir_instr_as_deref(instr);

         /* Only process base variable derefs, not array element derefs */
         if (deref->deref_type != nir_deref_type_var)
            continue;

         if (!deref_var_is_ray_query(deref))
            continue;

         /* Skip if we've already declared this variable */
         nir_variable *var = deref->var;
         if (_mesa_hash_table_search(declared_vars, var))
            continue;
         _mesa_hash_table_insert(declared_vars, var, (void *)1);

         const char *query_name = get_ray_query_name(ctx, var);

         /* Check if this is an array */
         if (glsl_type_is_array(var->type)) {
            unsigned array_size = glsl_get_length(var->type);

            /* Declare as an array */
            P_IND(ctx, "raytracing::intersection_query<%s, %s> %s[%u];\n",
                  "raytracing::instancing", "raytracing::triangle_data",
                  query_name, array_size);
            P_IND(ctx, "uint _kk_rq_mask_%s[%u];\n", query_name, array_size);
            P_IND(ctx,
                  "raytracing::intersection_params _kk_rq_params_%s[%u];\n",
                  query_name, array_size);
            P_IND(ctx, "raytracing::ray _kk_ray_%s[%u];\n", query_name,
                  array_size);
            P_IND(ctx, "instance_acceleration_structure _kk_as_%s[%u];\n",
                  query_name, array_size);
            P_IND(ctx, "uint64_t _kk_as_header_%s[%u] = {0};\n", query_name,
                  array_size); /* AS header addresses for SBT lookups */
            P_IND(ctx, "uint _kk_rq_flags_%s[%u] = {0};\n", query_name,
                  array_size);
            P_IND(ctx, "float _kk_rq_generated_t_%s[%u] = {0.0f};\n",
                  query_name, array_size);
            P_IND(ctx, "uint _kk_rq_candidate_type_%s[%u] = {0};\n", query_name,
                  array_size);
            P_IND(ctx, "bool _kk_rq_candidate_opaque_%s[%u] = {false};\n",
                  query_name, array_size);
            /* Committed intersection tracking for array elements */
            P_IND(ctx, "bool _kk_rq_has_committed_%s[%u] = {false};\n",
                  query_name, array_size);
            P_IND(ctx, "float _kk_rq_committed_t_%s[%u] = {0.0f};\n",
                  query_name, array_size);
         } else {
            /* Declare as a single query */
            ray_query_deref_var_to_msl(ctx, deref);
         }
      }
   }

   _mesa_hash_table_destroy(declared_vars, NULL);
}

void
predeclare_ssa_values(struct nir_to_msl_ctx *ctx, nir_function_impl *impl)
{
   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         nir_def *def;
         switch (instr->type) {
         case nir_instr_type_alu: {
            nir_alu_instr *alu = nir_instr_as_alu(instr);
            def = &alu->def;
            break;
         }
         case nir_instr_type_intrinsic: {
            nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
            if (!instrinsic_needs_dest_type(intr))
               continue;
            def = &intr->def;
            break;
         }
         case nir_instr_type_tex: {
            nir_tex_instr *tex = nir_instr_as_tex(instr);
            def = &tex->def;
            break;
         }
         default:
            continue;
         }
         if (msl_def_is_texture(ctx, def)) {
            P_INDENT(ctx);
            msl_emit_texture_type(ctx, nir_instr_as_intrinsic(instr));
            P(ctx, " t%u;\n", def->index);
         } else {
            const char *type = msl_type_for_def(ctx->types, def);
            if (!type)
               continue;
            if (msl_def_is_sampler(ctx, def)) {
               P_IND(ctx, "%s t%u;\n", type, def->index);
            } else
               P_IND(ctx, "%s t%u = %s(0);\n", type, def->index, type);
         }
      }
   }
}

char *
nir_to_msl(nir_shader *shader, struct nir_to_msl_options *options)
{
   /* Need to rename the entrypoint here since hardcoded shaders used by vk_meta
    * don't go through the preprocess step since we are the ones creating them.
    */
   rename_main_entrypoint(shader);

   struct nir_to_msl_ctx ctx = {
      .shader = shader,
      .text = _mesa_string_buffer_create(options->mem_ctx, 1024),
      .disabled_workarounds = options->disabled_workarounds,
      .ray_query_vars = _mesa_hash_table_create(
         options->mem_ctx, _mesa_hash_pointer, _mesa_key_pointer_equal),
   };
   nir_function_impl *impl = nir_shader_get_entrypoint(shader);
   msl_gather_info(&ctx, options);

   P(&ctx, "// Generated by Mesa compiler\n");
   if (shader->info.stage == MESA_SHADER_COMPUTE ||
       shader->info.stage == MESA_SHADER_TESS_CTRL)
      P(&ctx, "#include <metal_compute>\n");
   P(&ctx, "#include <metal_stdlib>\n");
   P(&ctx, "#include <metal_raytracing>\n");
   P(&ctx, "#include <simd/simd.h>\n");
   P(&ctx, "using namespace metal;\n");
   P(&ctx, "using namespace raytracing;\n");

   msl_emit_io_blocks(&ctx, shader);
   if (shader->info.stage == MESA_SHADER_FRAGMENT &&
       shader->info.fs.early_fragment_tests)
      P(&ctx, "[[early_fragment_tests]]\n");
   P(&ctx, "%s %s %s(\n", get_stage_string(shader->info.stage),
     output_type(shader), get_entrypoint_name(shader));
   ctx.indentlevel++;
   emit_sysvals(&ctx, shader);
   emit_inputs(&ctx, shader);
   ctx.indentlevel--;
   P(&ctx, ")\n");
   P(&ctx, "{\n");
   ctx.indentlevel++;
   msl_emit_output_var(&ctx, shader);
   emit_local_vars(&ctx, shader);
   predeclare_ray_queries(&ctx, impl);
   predeclare_ssa_values(&ctx, impl);
   foreach_list_typed(nir_cf_node, node, node, &impl->body) {
      cf_node_to_metal(&ctx, node);
   }
   emit_output_return(&ctx, shader);
   ctx.indentlevel--;
   P(&ctx, "}\n");
   char *ret = ctx.text->buf;
   _mesa_hash_table_destroy(ctx.types, NULL);
   _mesa_hash_table_destroy(ctx.ray_query_vars, NULL);
   ralloc_steal(options->mem_ctx, ctx.text->buf);
   ralloc_free(ctx.text);
   return ret;
}
