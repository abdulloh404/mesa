/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#include "vulkan/vulkan_core.h"
#include "msl_private.h"
#include "nir.h"
#include "nir_to_msl.h"

static void
emit_prepended_inputs_no_attributes(struct nir_to_msl_ctx *ctx,
                                    nir_shader *shader)
{
   P_IND(ctx, "constant Buffer &buf0,\n");
   P_IND(ctx, "constant SamplerTable &sampler_table,\n");
   if (shader->info.stage == MESA_SHADER_RAYGEN) {
      P_IND(
         ctx,
         "intersection_function_table<triangle_data, instancing, world_space_data> _kk_ift,\n");
   }
}

static void
msl_forward_declare_recursive_trace_function(struct nir_to_msl_ctx *ctx,
                                             nir_shader *shader)
{
   /* KK_WORKAROUND_16 */
   P(ctx, "__attribute__((noinline))\n");
   P(ctx, "void trace_ray_recursive(\n");
   ctx->indentlevel++;
   emit_prepended_inputs_no_attributes(ctx, shader);
   P_IND(ctx, "constant instance_acceleration_structure &_kk_as,\n");
   P_IND(ctx, "uint _kk_sbt_record_offset,\n");
   P_IND(ctx, "uint _kk_sbt_record_stride,\n");
   P_IND(ctx, "uint _kk_miss_shader_index,\n");
   P_IND(ctx, "float3 _kk_ray_origin,\n");
   P_IND(ctx, "float _kk_ray_tmin,\n");
   P_IND(ctx, "float3 _kk_ray_direction,\n");
   P_IND(ctx, "float _kk_ray_tmax,\n");
   P_IND(ctx, "uint _kk_ray_flags,\n");
   P_IND(ctx, "uint _kk_cull_mask,\n");
   P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
   ctx->indentlevel--;
   P(ctx, ");\n");
}

// Emit MSL helper structures and enums
static void
emit_msl_helper_structures(struct nir_to_msl_ctx *ctx)
{
   P(ctx, "struct OpacityResult {\n");
   P(ctx, "    bool should_invoke_any_hit;\n");
   P(ctx, "    bool geometry_culled;\n");
   P(ctx, "};\n\n");

   P(ctx, "enum IntersectionAction {\n");
   P(ctx,
     "    INTERSECTION_CONTINUE,     // Continue searching (skip this hit)\n");
   P(ctx,
     "    INTERSECTION_COMMIT_STOP,  // Commit this hit and stop searching\n");
   P(ctx, "    INTERSECTION_CULL          // Cull this geometry\n");
   P(ctx, "};\n\n");

   P(ctx, "struct IntersectionResult {\n");
   P(ctx, "    IntersectionAction action;\n");
   P(ctx, "    bool committed;\n");
   P(ctx, "};\n\n");
}

// Emit MSL helper function for opacity determination
static void
emit_msl_opacity_helper_function(struct nir_to_msl_ctx *ctx)
{

   P(ctx, "static OpacityResult determine_opacity_and_culling(\n");
   P(ctx, "    constant instance_acceleration_structure &_kk_as,\n");
   P(ctx, "    uint instance_id,\n");
   P(ctx, "    uint geometry_id,\n");
   P(ctx, "    uint ray_flags\n");
   P(ctx, ") {\n");
   ctx->indentlevel++;

   P_IND(ctx, "// 1. Read geometry opacity from BLAS\n");
   P_IND(
      ctx,
      "uint64_t instance_geom_flags_buffers_addr = *(constant uint64_t*)((constant uint8_t*)&_kk_as + 88);\n");
   P_IND(ctx, "bool geometry_is_opaque = false;\n");
   P_IND(ctx, "if (instance_geom_flags_buffers_addr != 0) {\n");
   P_IND(
      ctx,
      "    uint64_t geom_flags_buf_addr = *(constant uint64_t*)(instance_geom_flags_buffers_addr + instance_id * sizeof(uint64_t));\n");
   P_IND(ctx, "    if (geom_flags_buf_addr != 0) {\n");
   P_IND(
      ctx,
      "        uint8_t geom_flag_byte = *(constant uint8_t*)(geom_flags_buf_addr + geometry_id);\n");
   P_IND(ctx, "        geometry_is_opaque = geom_flag_byte & 0x1;\n");
   P_IND(ctx, "    }\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "// 2. Read instance opacity flags from TLAS\n");
   P_IND(
      ctx,
      "uint64_t instance_flags_addr = *(constant uint64_t*)((constant uint8_t*)&_kk_as + 96);\n");
   P_IND(ctx, "uint8_t instance_flags = 0;\n");
   P_IND(ctx, "if (instance_flags_addr != 0) {\n");
   P_IND(
      ctx,
      "    instance_flags = *(constant uint8_t*)(instance_flags_addr + instance_id);\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "bool inst_force_opaque = (instance_flags & 0x04) != 0;\n");
   P_IND(ctx, "bool inst_force_non_opaque = (instance_flags & 0x08) != 0;\n");
   P_IND(
      ctx,
      "// 3. Determine final opacity with precedence: ray flags > instance flags > geometry flags\n");
   P_IND(ctx, "bool should_invoke_any_hit = false;\n");
   P_IND(ctx, "if (ray_flags & 0x01u) {\n");
   P_IND(ctx, "    should_invoke_any_hit = false;\n");
   P_IND(ctx, "} else if (ray_flags & 0x02u) {\n");
   P_IND(ctx, "    should_invoke_any_hit = true;\n");
   P_IND(ctx, "} else if (inst_force_opaque) {\n");
   P_IND(ctx, "    should_invoke_any_hit = false;\n");
   P_IND(ctx, "} else if (inst_force_non_opaque) {\n");
   P_IND(ctx, "    should_invoke_any_hit = true;\n");
   P_IND(ctx, "} else {\n");
   P_IND(ctx, "    should_invoke_any_hit = !geometry_is_opaque;\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "// Check if geometry should be culled based on ray flags\n");
   P_IND(ctx, "bool geometry_culled = false;\n");
   P_IND(ctx, "if ((ray_flags & 0x40u) && !should_invoke_any_hit) {\n");
   P_IND(ctx, "    geometry_culled = true;\n");
   P_IND(ctx, "} else if ((ray_flags & 0x80u) && should_invoke_any_hit) {\n");
   P_IND(ctx, "    geometry_culled = true;\n");
   P_IND(ctx, "}\n");
   P_IND(ctx,
         "return OpacityResult{should_invoke_any_hit, geometry_culled};\n");

   ctx->indentlevel--;
   P(ctx, "}\n\n");
}

// Emit MSL helper function for handling triangle intersections
static void
emit_msl_triangle_intersection_handler(struct nir_to_msl_ctx *ctx,
                                       nir_shader **shaders,
                                       uint32_t shader_count)
{
   /* KK_WORKAROUND_16 */
   P(ctx, "__attribute__((noinline))\n");
   P(ctx, "static IntersectionResult handle_triangle_intersection(\n");
   P(ctx, "    constant Buffer &buf0,\n");
   P(ctx, "    constant SamplerTable &sampler_table,\n");
   P(ctx, "    thread kk_ray_context &rt_ctx,\n");
   P(ctx, "    constant instance_acceleration_structure &_kk_as\n");
   P(ctx, ") {\n");
   ctx->indentlevel++;

   // Calculate shader record address for this hit group
   P_IND(ctx, "// Calculate SBT record address for shader record access\n");
   P_IND(
      ctx,
      "uint instanceSBTOffset = ((constant uint32_t*)*((constant uint64_t*)rt_ctx.as_header + 8))[rt_ctx.instance_id] & 0x00FFFFFF;\n");
   P_IND(
      ctx,
      "uint hitGroupIndex = instanceSBTOffset + (rt_ctx.geometry_id * (rt_ctx.sbt_record_stride & 0xF)) + (rt_ctx.sbt_record_offset & 0xF);\n");
   P_IND(
      ctx,
      "uint64_t hit_record_addr = rt_ctx.sbt_hit_base_addr + (hitGroupIndex * rt_ctx.sbt_hit_stride);\n");
   P_IND(
      ctx,
      "rt_ctx.shader_record_ptr = hit_record_addr + 32; // Shader record starts after 32-byte handle\n");
   P_IND(ctx, "\n");

   P_IND(ctx,
         "// Call MSL helper function for opacity determination and culling\n");
   P_IND(
      ctx,
      "OpacityResult opacity_result = determine_opacity_and_culling(_kk_as, rt_ctx.instance_id, rt_ctx.geometry_id, rt_ctx.ray_flags);\n");
   P_IND(ctx, "if (opacity_result.geometry_culled) {\n");
   P_IND(
      ctx,
      "    rt_ctx.current_tmin = nextafter(rt_ctx.hit_distance, as_type<float>(0x7f800000u));\n");
   P_IND(ctx, "    return IntersectionResult{INTERSECTION_CONTINUE, false};\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "if (opacity_result.should_invoke_any_hit) {\n");
   ctx->indentlevel++;

   // Emit any-hit switch for triangles
   P_IND(ctx, "// Call any-hit shader if present\n");
   P_IND(
      ctx,
      "rt_ctx.shader_base_offset = %u;  // isec_size (for any-hit after intersection)\n",
      ctx->scratch_layout.isec_size);
   P_IND(ctx, "switch (rt_ctx.hit_group_handle) {\n");
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];
      // Include both TRIANGLES_HIT_GROUP and PROCEDURAL_HIT_GROUP for triangle
      // any-hit
      if (group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR &&
          group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      bool has_any_hit = false;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_ANY_HIT) {
            has_any_hit = true;
            break;
         }
      }

      if (has_any_hit) {
         P_IND(ctx,
               "case %u: any_hit_%u(buf0, sampler_table, rt_ctx); break;\n",
               group_idx, group_idx);
      }
   }
   P_IND(ctx, "default: break;\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "// Reset shader_base_offset after any-hit section\n");
   P_IND(ctx, "rt_ctx.shader_base_offset = 0;\n");

   ctx->indentlevel--;
   P_IND(ctx, "}\n");

   // Handle any-hit result
   P_IND(ctx, "if (rt_ctx.ray_terminated) {\n");
   P_IND(ctx,
         "    return IntersectionResult{INTERSECTION_COMMIT_STOP, true};\n");
   P_IND(ctx, "} else if (rt_ctx.intersection_ignored) {\n");
   P_IND(
      ctx,
      "    rt_ctx.current_tmin = nextafter(rt_ctx.hit_distance, as_type<float>(0x7f800000u));\n");
   P_IND(ctx, "    return IntersectionResult{INTERSECTION_CONTINUE, false};\n");
   P_IND(ctx, "} else {\n");
   P_IND(ctx,
         "    return IntersectionResult{INTERSECTION_COMMIT_STOP, true};\n");
   P_IND(ctx, "}\n");

   ctx->indentlevel--;
   P(ctx, "}\n\n");
}

// Emit MSL helper function for handling AABB intersections
static void
emit_msl_aabb_intersection_handler(struct nir_to_msl_ctx *ctx,
                                   nir_shader **shaders, uint32_t shader_count)
{
   /* KK_WORKAROUND_16 */
   P(ctx, "__attribute__((noinline))\n");
   P(ctx, "static IntersectionResult handle_aabb_intersection(\n");
   P(ctx, "    constant Buffer &buf0,\n");
   P(ctx, "    constant SamplerTable &sampler_table,\n");
   P(ctx, "    thread kk_ray_context &rt_ctx,\n");
   P(ctx, "    constant instance_acceleration_structure &_kk_as\n");
   P(ctx, ") {\n");
   ctx->indentlevel++;

   P_IND(ctx, "\n");

   // Calculate shader record address for this hit group
   P_IND(ctx, "// Calculate SBT record address for shader record access\n");
   P_IND(
      ctx,
      "uint instanceSBTOffset = ((constant uint32_t*)*((constant uint64_t*)rt_ctx.as_header + 8))[rt_ctx.instance_id] & 0x00FFFFFF;\n");
   P_IND(
      ctx,
      "uint hitGroupIndex = instanceSBTOffset + (rt_ctx.geometry_id * (rt_ctx.sbt_record_stride & 0xF)) + (rt_ctx.sbt_record_offset & 0xF);\n");
   P_IND(
      ctx,
      "uint64_t hit_record_addr = rt_ctx.sbt_hit_base_addr + (hitGroupIndex * rt_ctx.sbt_hit_stride);\n");
   P_IND(
      ctx,
      "rt_ctx.shader_record_ptr = hit_record_addr + 32; // Shader record starts after 32-byte handle\n");
   P_IND(ctx, "\n");

   P_IND(ctx,
         "// Call MSL helper function for opacity determination and culling\n");
   P_IND(
      ctx,
      "OpacityResult opacity_result = determine_opacity_and_culling(_kk_as, rt_ctx.instance_id, rt_ctx.geometry_id, rt_ctx.ray_flags);\n");
   P_IND(ctx, "if (opacity_result.geometry_culled) {\n");
   P_IND(
      ctx,
      "    rt_ctx.current_tmin = nextafter(rt_ctx.hit_distance, as_type<float>(0x7f800000u));\n");
   P_IND(ctx, "    return IntersectionResult{INTERSECTION_CONTINUE, false};\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "if (opacity_result.should_invoke_any_hit) {\n");
   ctx->indentlevel++;

   // Emit any-hit switch for AABBs
   P_IND(ctx, "// Call any-hit shader if present\n");
   P_IND(
      ctx,
      "rt_ctx.shader_base_offset = %u;  // isec_size (for any-hit after intersection)\n",
      ctx->scratch_layout.isec_size);
   P_IND(ctx, "switch (rt_ctx.hit_group_handle) {\n");
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];
      if (group->type !=
          VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      bool has_any_hit = false;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_ANY_HIT) {
            has_any_hit = true;
            break;
         }
      }

      if (has_any_hit) {
         P_IND(ctx,
               "case %u: any_hit_%u(buf0, sampler_table, rt_ctx); break;\n",
               group_idx, group_idx);
      }
   }
   P_IND(ctx, "default: break;\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "// Reset shader_base_offset after any-hit section\n");
   P_IND(ctx, "rt_ctx.shader_base_offset = 0;\n");

   ctx->indentlevel--;
   P_IND(ctx, "}\n");

   // Handle any-hit result
   P_IND(ctx, "if (rt_ctx.ray_terminated) {\n");
   P_IND(ctx,
         "    return IntersectionResult{INTERSECTION_COMMIT_STOP, true};\n");
   P_IND(ctx, "} else if (rt_ctx.intersection_ignored) {\n");
   P_IND(
      ctx,
      "    rt_ctx.current_tmin = nextafter(rt_ctx.hit_distance, as_type<float>(0x7f800000u));\n");
   P_IND(ctx, "    return IntersectionResult{INTERSECTION_CONTINUE, false};\n");
   P_IND(ctx, "} else {\n");
   P_IND(ctx,
         "    return IntersectionResult{INTERSECTION_COMMIT_STOP, true};\n");
   P_IND(ctx, "}\n");

   ctx->indentlevel--;
   P(ctx, "}\n\n");
}

static void
msl_emit_recursive_trace_function(struct nir_to_msl_ctx *ctx,
                                  nir_shader **shaders, uint32_t shader_count)
{
   /* Find the raygen shader (not necessarily at index 0 when using pipeline
    * libraries) */
   nir_shader *shader = NULL;
   for (uint32_t i = 0; i < shader_count; i++) {
      if (shaders[i]->info.stage == MESA_SHADER_RAYGEN) {
         shader = shaders[i];
         break;
      }
   }
   assert(shader && "No raygen shader found");

   /* KK_WORKAROUND_16 */
   P(ctx, "__attribute__((noinline))\n");
   P(ctx, "void trace_ray_recursive(\n");
   ctx->indentlevel++;
   emit_prepended_inputs_no_attributes(ctx, shader);
   P_IND(ctx, "constant instance_acceleration_structure &_kk_as,\n");
   P_IND(ctx, "uint _kk_sbt_record_offset,\n");
   P_IND(ctx, "uint _kk_sbt_record_stride,\n");
   P_IND(ctx, "uint _kk_miss_shader_index,\n");
   P_IND(ctx, "float3 _kk_ray_origin,\n");
   P_IND(ctx, "float _kk_ray_tmin,\n");
   P_IND(ctx, "float3 _kk_ray_direction,\n");
   P_IND(ctx, "float _kk_ray_tmax,\n");
   P_IND(ctx, "uint _kk_ray_flags,\n");
   P_IND(ctx, "uint _kk_cull_mask,\n");
   P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
   ctx->indentlevel--;
   P(ctx, ") {\n");
   ctx->indentlevel++;

   /* Check if we have intersection shaders (AABB primitives) */
   bool has_intersection_shaders = false;
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      if (ctx->groups[group_idx].type ==
          VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR) {
         has_intersection_shaders = true;
         break;
      }
   }

   P_IND(ctx, "intersector<triangle_data, instancing, world_space_data> i;\n");

   /* Pipeline flags affect traversal but are not included in the value of
    * IncomingRayFlagsEXT, which only reports the flags passed to traceRay. */
   if (ctx->rt_pipeline_flags &
       VK_PIPELINE_CREATE_2_RAY_TRACING_SKIP_TRIANGLES_BIT_KHR)
      P_IND(
         ctx,
         "i.set_geometry_cull_mode(raytracing::geometry_cull_mode::triangle);\n");
   if (ctx->rt_pipeline_flags &
       VK_PIPELINE_CREATE_2_RAY_TRACING_SKIP_AABBS_BIT_KHR)
      P_IND(
         ctx,
         "i.set_geometry_cull_mode(raytracing::geometry_cull_mode::bounding_box);\n");

   // Handle ray flags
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

   P_IND(ctx, "if (_kk_ray_flags & 0x01u) {\n");
   P_IND(ctx, "   i.force_opacity(raytracing::forced_opacity::opaque);\n");
   P_IND(ctx, "} else if (_kk_ray_flags & 0x02u) {\n");
   P_IND(ctx, "   i.force_opacity(raytracing::forced_opacity::non_opaque);\n");
   P_IND(ctx, "}\n");

   P_IND(ctx, "if (_kk_ray_flags & 0x04u) {\n");
   P_IND(ctx, "   i.accept_any_intersection(true);\n");
   P_IND(ctx, "}\n");

   P_IND(ctx, "if (_kk_ray_flags & 0x10u) {\n");
   P_IND(
      ctx,
      "   i.set_triangle_cull_mode(raytracing::triangle_cull_mode::front);\n");
   P_IND(ctx, "}\n");

   P_IND(ctx, "if (_kk_ray_flags & 0x20u) {\n");
   P_IND(
      ctx,
      "   i.set_triangle_cull_mode(raytracing::triangle_cull_mode::back);\n");
   P_IND(ctx, "}\n");

   /* Note: 0x40 (cull opaque) and 0x80 (cull non-opaque) are handled manually
      in the any-hit loop since Metal's opacity cull modes don't match Vulkan
      semantics */

   P_IND(ctx, "if (_kk_ray_flags & 0x100u) {\n");
   P_IND(
      ctx,
      "   i.set_geometry_cull_mode(raytracing::geometry_cull_mode::triangle);\n");
   P_IND(ctx, "}\n");

   P_IND(ctx, "if (_kk_ray_flags & 0x200u) {\n");
   P_IND(
      ctx,
      "   i.set_geometry_cull_mode(raytracing::geometry_cull_mode::bounding_box);\n");
   P_IND(ctx, "}\n");

   /* 0x400 (force opacity micromap ext) - Metal doesn't support opacity
    * micromaps */

   if (!has_intersection_shaders) {
      P_IND(ctx, "i.assume_geometry_type(geometry_type::triangle);\n");
   }
   P_IND(
      ctx,
      "typename intersector<triangle_data, instancing, world_space_data>::result_type intersection;\n");

   P_IND(
      ctx,
      "ray _kk_ray(_kk_ray_origin, _kk_ray_direction, _kk_ray_tmin, _kk_ray_tmax);\n");
   /* Vulkan only uses the low eight cull-mask bits for traversal and exposes
    * that masked value through CullMaskKHR. */
   P_IND(ctx, "uint _kk_mask = _kk_cull_mask & 0xffu;\n\n");

   P_IND(
      ctx,
      "// Update ray tracing context for this trace (reuse rt_ctx from caller)\n");
   P_IND(
      ctx,
      "rt_ctx.ray_obj = KK_Ray(_kk_ray.origin, _kk_ray.direction, _kk_ray.min_distance, _kk_ray.max_distance);\n");
   P_IND(ctx, "rt_ctx.current_tmin = _kk_ray_tmin;\n");
   P_IND(ctx, "rt_ctx.world_ray_origin = _kk_ray_origin;\n");
   P_IND(ctx, "rt_ctx.world_ray_direction = _kk_ray_direction;\n");
   P_IND(ctx, "rt_ctx.ray_flags = _kk_ray_flags;\n");
   P_IND(ctx, "rt_ctx.cull_mask = _kk_mask;\n");
   P_IND(ctx, "rt_ctx.buf0_addr = (uint64_t)&buf0;\n");
   P_IND(ctx, "rt_ctx.sampler_table_addr = (uint64_t)&sampler_table;\n");
   P_IND(ctx, "rt_ctx.as_header = (uint64_t)&_kk_as;\n");
   P_IND(ctx, "rt_ctx.sbt_record_offset = _kk_sbt_record_offset;\n");
   P_IND(ctx, "rt_ctx.sbt_record_stride = _kk_sbt_record_stride;\n");
   P_IND(
      ctx,
      "rt_ctx.sbt_hit_base_addr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_addr_offset);
   P_IND(
      ctx,
      "rt_ctx.sbt_hit_stride = *(constant uint32_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_stride_offset);
   P_IND(ctx, "// Reset per-trace state\n");
   P_IND(ctx, "rt_ctx.hit_distance = 0.0f;\n");
   P_IND(ctx, "rt_ctx.intersection_ignored = false;\n");
   P_IND(ctx, "rt_ctx.ray_terminated = false;\n\n");

   // This allows proper any-hit semantics with multi-layer transparency
   P_IND(ctx,
         "// Loop until we commit an intersection or run out of candidates\n");
   P_IND(ctx, "bool committed = false;\n");
   P_IND(
      ctx,
      "typename intersector<triangle_data, instancing, world_space_data>::result_type committed_intersection;\n");
   if (has_intersection_shaders) {
      P_IND(ctx, "float committed_aabb_hit_t = 0.0f;\n");
      P_IND(ctx, "uint committed_aabb_hit_kind = 0u;\n");
      P_IND(ctx, "uint committed_aabb_primitive_id = 0xffffffffu;\n");
      P_IND(ctx, "uint committed_aabb_geometry_id = 0xffffffffu;\n");
      P_IND(ctx, "uint committed_aabb_instance_id = 0xffffffffu;\n");
      P_IND(ctx, "rt_ctx.aabb_target = 0;\n");
   }
   P_IND(ctx, "\n");
   P_IND(ctx,
         "for (uint no_crash = 0u; no_crash < 0x00100000u; ++no_crash) {\n");
   ctx->indentlevel++;

   P_IND(
      ctx,
      "ray current_ray(_kk_ray_origin, _kk_ray_direction, rt_ctx.current_tmin, _kk_ray_tmax);\n");
   if (has_intersection_shaders) {
      P_IND(
         ctx,
         "// Update ray_obj.max_distance for this iteration (RayTMax builtin)\n");
      P_IND(
         ctx,
         "// Note: ray_obj.min_distance stays as _kk_ray_tmin (RayTMin is always the original tmin per Vulkan spec)\n");
      P_IND(ctx, "rt_ctx.ray_obj.max_distance = _kk_ray_tmax;\n");
      P_IND(ctx, "kk_intersection_payload intersection_payload {\n");
      ctx->indentlevel++;
      P_IND(ctx, ".as_header = rt_ctx.as_header,\n");
      P_IND(ctx, ".ray_flags = rt_ctx.ray_flags,\n");
      P_IND(ctx, ".aabb_counter = 0,\n");
      P_IND(ctx, ".aabb_target = rt_ctx.aabb_target,\n");
      P_IND(ctx, ".committed_primitive_id = committed_aabb_primitive_id,\n");
      P_IND(ctx, ".committed_geometry_id = committed_aabb_geometry_id,\n");
      P_IND(ctx, ".committed_instance_id = committed_aabb_instance_id,\n");
      ctx->indentlevel--;
      P_IND(ctx, "};\n");
      P_IND(ctx, "// Call intersect with a compact traversal payload\n");
      P_IND(
         ctx,
         "intersection = i.intersect(current_ray, _kk_as, _kk_mask, _kk_ift, intersection_payload);\n");
   } else {
      // Triangle-only path: no need for kk_ray_context or IFT
      P_IND(ctx, "// Update ray with current tmin for this iteration\n");
      P_IND(ctx,
            "intersection = i.intersect(current_ray, _kk_as, _kk_mask);\n");
   }

   P_IND(ctx, "\n");
   P_IND(ctx, "if (intersection.type == intersection_type::none) {\n");
   ctx->indentlevel++;
   P_IND(ctx, "// No more intersections - finalize ray\n");
   P_IND(ctx, "if (!committed && !rt_ctx.ray_terminated) {\n");
   ctx->indentlevel++;

   // MISS - Calculate shader record address
   P_IND(ctx,
         "// No committed hit and ray not terminated - call miss shader\n");
   P_IND(
      ctx,
      "uint64_t sbt_miss_base_addr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.miss_addr_offset);
   P_IND(
      ctx,
      "uint32_t sbt_miss_stride = *(constant uint32_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.miss_stride_offset);
   // Per Vulkan spec: only lower 16 bits of missIndex are used
   P_IND(ctx, "uint miss_index_masked = _kk_miss_shader_index & 0xFFFF;\n");
   P_IND(
      ctx,
      "uint64_t miss_record_addr = sbt_miss_base_addr + (miss_index_masked * sbt_miss_stride);\n");
   P_IND(
      ctx,
      "uint32_t miss_group_handle = *(constant uint32_t*)miss_record_addr;\n");
   P_IND(
      ctx,
      "rt_ctx.shader_record_ptr = miss_record_addr + 32; // Shader record starts after 32-byte handle\n");
   P_IND(ctx, "switch (miss_group_handle) {\n");
   // Emit switch cases for all groups with miss shaders
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];
      if (group->type != VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
         continue;

      // Check if this group has a miss shader
      bool has_miss = false;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_MISS) {
            has_miss = true;
            break;
         }
      }

      if (has_miss) {
         P_IND(
            ctx,
            "case %u: miss_%u(buf0, sampler_table, _kk_ift, rt_ctx); break;\n",
            group_idx, group_idx);
      }
   }
   P_IND(ctx, "}\n");
   ctx->indentlevel--;
   P_IND(ctx, "} else {\n");
   ctx->indentlevel++;
   P_IND(
      ctx,
      "// We committed a hit earlier - dispatch closest-hit for committed intersection\n");
   P_IND(ctx, "intersection = committed_intersection;\n");
   P_IND(ctx, "// Fall through to hit shader dispatch below\n");
   ctx->indentlevel--;
   P_IND(ctx, "}\n");
   P_IND(ctx, "break; // Exit iteration loop\n");
   ctx->indentlevel--;
   P_IND(ctx, "}\n");
   P_IND(ctx, "\n");
   P_IND(ctx, "// We have a candidate intersection - process with any-hit\n");

   // Calculate hit group index using Vulkan formula:
   // hitGroupIndex = instanceSBTOffset + (geometryIndex * sbtRecordStride) +
   // sbtRecordOffset

   // Read SBT hit base address and stride from root buffer
   // Note: cast to uint8_t* for byte-level addressing
   P_IND(
      ctx,
      "uint64_t sbt_hit_base_addr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_addr_offset);
   P_IND(
      ctx,
      "uint32_t sbt_hit_stride = *(constant uint32_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_stride_offset);

   // Get instance SBT offset from the instance SBT offsets buffer
   // The buffer address is stored at offset 64 (8 * sizeof(uint64_t)) in the AS
   // header The buffer contains uint32_t values with SBT offset in lower 24 bits
   P_IND(
      ctx,
      "uint instanceSBTOffset = ((constant uint32_t*)*((constant uint64_t*)&_kk_as + 8))[intersection.instance_id] & 0x00FFFFFF;\n");

   // Get geometry_id from intersection result
   P_IND(ctx, "rt_ctx.geometry_id = intersection.geometry_id;\n");

   // Calculate hit group SBT record index
   // Per Vulkan spec: only lower 4 bits of sbtRecordOffset and sbtRecordStride
   // are used
   P_IND(
      ctx,
      "uint hitGroupIndex = instanceSBTOffset + (rt_ctx.geometry_id * (_kk_sbt_record_stride & 0xF)) + (_kk_sbt_record_offset & 0xF);\n");

   // Read shader group handle from SBT
   P_IND(
      ctx,
      "uint64_t hit_record_addr = sbt_hit_base_addr + (hitGroupIndex * sbt_hit_stride);\n");
   P_IND(ctx,
         "rt_ctx.hit_group_handle = *(constant uint32_t*)hit_record_addr;\n");

   // TRIANGLE vs AABB - call appropriate handler
   P_IND(ctx, "if (intersection.type == intersection_type::triangle) {\n");
   ctx->indentlevel++;

   P_IND(ctx, "rt_ctx.hit_distance = intersection.distance;\n");
   P_IND(ctx, "rt_ctx.ray_obj.max_distance = intersection.distance;\n");
   P_IND(ctx, "rt_ctx.primitive_id = intersection.primitive_id;\n");
   P_IND(ctx, "rt_ctx.instance_id = intersection.instance_id;\n");
   P_IND(ctx,
         "rt_ctx.instance_custom_index = intersection.user_instance_id;\n");
   P_IND(ctx,
         "rt_ctx.object_to_world = intersection.object_to_world_transform;\n");
   P_IND(ctx,
         "rt_ctx.world_to_object = intersection.world_to_object_transform;\n");
   P_IND(
      ctx,
      "rt_ctx.object_ray_origin = (rt_ctx.world_to_object * float4(rt_ctx.world_ray_origin, 1.0f));\n");
   P_IND(
      ctx,
      "rt_ctx.object_ray_direction = (rt_ctx.world_to_object * float4(rt_ctx.world_ray_direction, 0.0f));\n");
   P_IND(ctx, "rt_ctx.intersection_ignored = false;\n");
   P_IND(ctx, "rt_ctx.ray_terminated = false;\n");

   P_IND(ctx, "// Update ray tracing context for triangle hit shaders\n");
   P_IND(
      ctx,
      "// Barycentrics go at scratch[stack_ptr + shader_base_offset + 0] (following lavapipe design)\n");
   P_IND(
      ctx,
      "*((device float2*)&((device char*)rt_ctx.scratch_addr)[rt_ctx.stack_ptr + rt_ctx.shader_base_offset + 0]) = intersection.triangle_barycentric_coord;\n");
   // Metal has opposite winding
   P_IND(
      ctx,
      "rt_ctx.hit_kind = intersection.triangle_front_facing ? 0xFFu : 0xFEu;\n");
   P_IND(
      ctx,
      "rt_ctx.intersection_result = handle_triangle_intersection(buf0, sampler_table, rt_ctx, _kk_as);\n");
   P_IND(ctx, "\n");
   P_IND(
      ctx,
      "if (rt_ctx.intersection_result.action == INTERSECTION_CONTINUE || rt_ctx.intersection_result.action == INTERSECTION_CULL) {\n");
   P_IND(ctx, "    continue;\n");
   P_IND(
      ctx,
      "} else if (rt_ctx.intersection_result.action == INTERSECTION_COMMIT_STOP) {\n");
   P_IND(ctx, "    committed = rt_ctx.intersection_result.committed;\n");
   P_IND(ctx, "    committed_intersection = intersection;\n");
   P_IND(ctx, "    break;\n");
   P_IND(ctx, "}\n");
   ctx->indentlevel--;

   if (has_intersection_shaders) {
      P_IND(
         ctx,
         "} else if (intersection.type == intersection_type::bounding_box) {\n");
      ctx->indentlevel++;
      P_IND(
         ctx,
         "// Populate rt_ctx from intersection result (not payload - payload may have stale data\n");
      P_IND(ctx, "// if Metal visited multiple AABBs during traversal)\n");
      P_IND(ctx, "rt_ctx.hit_distance = _kk_ray_tmax;\n");
      P_IND(ctx, "rt_ctx.primitive_id = intersection.primitive_id;\n");
      P_IND(ctx, "rt_ctx.instance_id = intersection.instance_id;\n");
      P_IND(ctx,
            "rt_ctx.instance_custom_index = intersection.user_instance_id;\n");
      P_IND(
         ctx,
         "rt_ctx.object_to_world = intersection.object_to_world_transform;\n");
      P_IND(
         ctx,
         "rt_ctx.world_to_object = intersection.world_to_object_transform;\n");
      P_IND(
         ctx,
         "rt_ctx.object_ray_origin = (rt_ctx.world_to_object * float4(rt_ctx.world_ray_origin, 1.0f));\n");
      P_IND(
         ctx,
         "rt_ctx.object_ray_direction = (rt_ctx.world_to_object * float4(rt_ctx.world_ray_direction, 0.0f));\n");
      P_IND(ctx, "rt_ctx.shader_record_ptr = hit_record_addr + 32;\n");
      P_IND(ctx, "\n");
      P_IND(ctx, "// Reset intersection state\n");
      P_IND(ctx, "rt_ctx.intersection_ignored = false;\n");
      P_IND(ctx, "rt_ctx.ray_terminated = false;\n");
      P_IND(ctx, "\n");
      P_IND(
         ctx,
         "// Dispatch intersection shader in compute context (intersection_query is legal here)\n");
      P_IND(ctx, "BoundingBoxIntersection bb;\n");
      P_IND(ctx, "switch (rt_ctx.hit_group_handle) {\n");

      for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
         struct kk_rt_group *group = &ctx->groups[group_idx];

         if (group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
            continue;

         ctx->indentlevel++;
         P_IND(
            ctx,
            "case %u: bb = ray_int_%u(rt_ctx, buf0, sampler_table); break;\n",
            group_idx, group_idx);
         ctx->indentlevel--;
      }

      P_IND(ctx, "default: bb = BoundingBoxIntersection{}; break;\n");
      P_IND(ctx, "}\n");
      P_IND(ctx, "\n");
      P_IND(
         ctx,
         "bool valid_aabb_hit = bb.accept && bb.hit_t >= rt_ctx.current_tmin;\n");
      P_IND(
         ctx,
         "if (valid_aabb_hit && (!committed || bb.hit_t < committed_aabb_hit_t)) {\n");
      ctx->indentlevel++;
      P_IND(ctx, "// A closer procedural hit changes Metal's candidate set.\n");
      P_IND(ctx, "// Skip it and restart enumeration in the narrowed range.\n");
      P_IND(ctx, "_kk_ray_tmax = bb.hit_t;\n");
      P_IND(ctx, "committed = true;\n");
      P_IND(ctx, "committed_intersection = intersection;\n");
      P_IND(ctx, "committed_aabb_hit_t = bb.hit_t;\n");
      P_IND(ctx, "committed_aabb_hit_kind = rt_ctx.hit_kind;\n");
      P_IND(ctx, "committed_aabb_primitive_id = intersection.primitive_id;\n");
      P_IND(ctx, "committed_aabb_geometry_id = intersection.geometry_id;\n");
      P_IND(ctx, "committed_aabb_instance_id = intersection.instance_id;\n");
      P_IND(ctx, "rt_ctx.aabb_target = 0;\n");
      ctx->indentlevel--;
      P_IND(ctx, "} else {\n");
      P_IND(ctx,
            "    // The candidate set is unchanged; advance its ordinal.\n");
      P_IND(ctx, "    rt_ctx.aabb_target++;\n");
      P_IND(ctx, "}\n");
      P_IND(ctx, "\n");
      P_IND(
         ctx,
         "if (rt_ctx.ray_terminated || (valid_aabb_hit && (rt_ctx.ray_flags & 0x04u))) {\n");
      P_IND(ctx, "    break; // terminateRayEXT or terminate_on_first_hit\n");
      P_IND(ctx, "}\n");
      P_IND(ctx, "\n");
      P_IND(ctx, "continue;\n");
      ctx->indentlevel--;
   }
   P_IND(ctx, "}\n");

   // Close the iteration loop
   ctx->indentlevel--;
   P_IND(ctx, "} // end for(;;) iteration loop\n");
   P_IND(ctx, "\n");

   // After the loop, if we committed an intersection, call closest-hit
   P_IND(
      ctx,
      "// If we committed an intersection, call the appropriate closest-hit shader\n");
   P_IND(ctx,
         "bool should_invoke_closest_hit = ((_kk_ray_flags & 0x08) == 0);\n");
   P_IND(ctx, "if (should_invoke_closest_hit && committed) {\n");
   ctx->indentlevel++;
   P_IND(
      ctx,
      "// Use the committed intersection (may be different from last candidate if terminated early)\n");
   P_IND(ctx, "intersection = committed_intersection;\n");
   P_IND(ctx, "\n");
   P_IND(ctx, "// Recalculate hit group for the committed intersection\n");
   P_IND(
      ctx,
      "uint64_t sbt_hit_base_addr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_addr_offset);
   P_IND(
      ctx,
      "uint32_t sbt_hit_stride = *(constant uint32_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.hit_stride_offset);
   // Get instance SBT offset from the instance SBT offsets buffer (lower 24 bits)
   P_IND(
      ctx,
      "uint instanceSBTOffset = ((constant uint32_t*)*((constant uint64_t*)&_kk_as + 8))[intersection.instance_id] & 0x00FFFFFF;\n");
   P_IND(ctx, "uint geometry_id = intersection.geometry_id;\n");
   // Per Vulkan spec: only lower 4 bits of sbtRecordOffset and sbtRecordStride
   // are used
   P_IND(
      ctx,
      "uint hitGroupIndex = instanceSBTOffset + (geometry_id * (_kk_sbt_record_stride & 0xF)) + (_kk_sbt_record_offset & 0xF);\n");
   P_IND(
      ctx,
      "uint64_t hit_record_addr = sbt_hit_base_addr + (hitGroupIndex * sbt_hit_stride);\n");
   P_IND(ctx,
         "rt_ctx.hit_group_handle = *(constant uint32_t*)hit_record_addr;\n");
   P_IND(
      ctx,
      "rt_ctx.shader_record_ptr = hit_record_addr + 32; // Shader record starts after 32-byte handle\n");
   P_IND(ctx, "\n");

   // Update rt_ctx with committed intersection data
   P_IND(ctx, "rt_ctx.hit_distance = intersection.distance;\n");
   P_IND(ctx, "rt_ctx.primitive_id = intersection.primitive_id;\n");
   P_IND(ctx, "rt_ctx.geometry_id = geometry_id;\n");
   P_IND(ctx, "rt_ctx.instance_id = intersection.instance_id;\n");
   P_IND(ctx,
         "rt_ctx.instance_custom_index = intersection.user_instance_id;\n");
   P_IND(ctx,
         "rt_ctx.object_to_world = intersection.object_to_world_transform;\n");
   P_IND(ctx,
         "rt_ctx.world_to_object = intersection.world_to_object_transform;\n");
   P_IND(
      ctx,
      "// Transform world-space ray to object-space using world_to_object matrix\n");
   P_IND(
      ctx,
      "rt_ctx.object_ray_origin = rt_ctx.world_to_object * float4(rt_ctx.world_ray_origin, 1.0f);\n");
   P_IND(
      ctx,
      "rt_ctx.object_ray_direction = rt_ctx.world_to_object * float4(rt_ctx.world_ray_direction, 0.0f);\n");
   P_IND(ctx, "\n");

   if (has_intersection_shaders) {
      P_IND(
         ctx,
         "// For AABB commits, use saved procedural hit distance/kind instead of bounding-box entry\n");
      P_IND(ctx,
            "if (intersection.type == intersection_type::bounding_box) {\n");
      P_IND(ctx, "    rt_ctx.hit_distance = committed_aabb_hit_t;\n");
      P_IND(ctx, "    rt_ctx.hit_kind = committed_aabb_hit_kind;\n");
      P_IND(ctx, "}\n");
      P_IND(ctx, "\n");
   }

   P_IND(ctx, "if (intersection.type == intersection_type::triangle) {\n");
   ctx->indentlevel++;
   P_IND(ctx,
         "// Barycentrics at scratch[stack_ptr + shader_base_offset + 0]\n");
   P_IND(
      ctx,
      "*((device float2*)&((device char*)rt_ctx.scratch_addr)[rt_ctx.stack_ptr + rt_ctx.shader_base_offset + 0]) = intersection.triangle_barycentric_coord;\n");
   /* Metal has opposite winding */
   P_IND(
      ctx,
      "rt_ctx.hit_kind = intersection.triangle_front_facing ? 0xFFu : 0xFEu;\n");
   P_IND(ctx, "\n");

   P_IND(ctx, "// Call closest-hit for triangle\n");
   P_IND(ctx, "switch (rt_ctx.hit_group_handle) {\n");
   // Emit switch cases for triangle closest-hit
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];
      // Include both TRIANGLES_HIT_GROUP and PROCEDURAL_HIT_GROUP for triangle
      // hits PROCEDURAL groups can be used with triangle geometry in the SBT
      if (group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR &&
          group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      bool has_closest_hit = false;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_CLOSEST_HIT) {
            has_closest_hit = true;
            break;
         }
      }

      if (has_closest_hit) {
         P_IND(
            ctx,
            "case %u: closest_hit_%u(buf0, sampler_table, _kk_ift, rt_ctx); break;\n",
            group_idx, group_idx);
      }
   }
   P_IND(ctx, "default: break;\n");
   P_IND(ctx, "}\n");
   ctx->indentlevel--;
   P_IND(ctx, "} else { // AABB\n");
   ctx->indentlevel++;
   P_IND(ctx, "rt_ctx.barycentrics = float2(0.0f);\n");
   P_IND(ctx, "\n");
   P_IND(ctx, "// Call closest-hit for AABB\n");
   P_IND(ctx, "switch (rt_ctx.hit_group_handle) {\n");
   // Emit switch cases for AABB closest-hit
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];
      if (group->type !=
          VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      bool has_closest_hit = false;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_CLOSEST_HIT) {
            has_closest_hit = true;
            break;
         }
      }

      if (has_closest_hit) {
         P_IND(
            ctx,
            "case %u: closest_hit_%u(buf0, sampler_table, _kk_ift, rt_ctx); break;\n",
            group_idx, group_idx);
      }
   }
   P_IND(ctx, "default: break;\n");
   P_IND(ctx, "}\n");
   ctx->indentlevel--;
   P_IND(ctx, "}\n");
   ctx->indentlevel--;
   P_IND(ctx, "}\n");

   P(ctx, "}\n");
}

static void
emit_miss_shaders(struct nir_to_msl_ctx *ctx, nir_shader **shaders,
                  uint32_t shader_count)
{
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      if (group->type != VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
         continue;

      // Find the miss shader in this group
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_MISS) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader) {
         // No miss shader in this group
         continue;
      }

      // Run type inference for this miss shader
      nir_shader *saved_shader = ctx->shader;
      struct hash_table *saved_types = ctx->types;
      ctx->shader = shader;
      ctx->types = msl_infer_types(shader);

      nir_function_impl *impl = nir_shader_get_entrypoint(shader);
      /* KK_WORKAROUND_16 */
      P(ctx, "__attribute__((noinline))\n");
      P(ctx, "%s miss_%u(\n", output_type(shader), group_idx);
      ctx->indentlevel++;
      // emit_sysvals(ctx, shader);
      emit_prepended_inputs_no_attributes(ctx, shader);
      P_IND(
         ctx,
         "intersection_function_table<triangle_data, instancing, world_space_data> _kk_ift,\n");
      P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
      ctx->indentlevel--;
      P(ctx, ")\n");
      P(ctx, "{\n");
      ctx->indentlevel++;
      msl_emit_output_var(ctx, shader);
      predeclare_ray_queries(ctx, impl);
      predeclare_ssa_values(ctx, impl);
      foreach_list_typed(nir_cf_node, node, node, &impl->body) {
         cf_node_to_metal(ctx, node);
      }
      emit_output_return(ctx, shader);
      ctx->indentlevel--;
      P(ctx, "}\n");

      // Restore context
      _mesa_hash_table_destroy(ctx->types, NULL);
      ctx->shader = saved_shader;
      ctx->types = saved_types;
   }
}

static void
emit_intersection_shaders(struct nir_to_msl_ctx *ctx, nir_shader **shaders,
                          uint32_t shader_count)
{
   // Loop over groups instead of shaders
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      // Only emit for groups with intersection shaders
      if (group->type !=
          VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      // Find the intersection shader in this group's stages
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_INTERSECTION) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader) {
         // No intersection shader in this group (shouldn't happen for
         // procedural groups)
         continue;
      }

      // Run type inference for this intersection shader
      nir_shader *saved_shader = ctx->shader;
      struct hash_table *saved_types = ctx->types;
      ctx->shader = shader;
      ctx->types = msl_infer_types(shader);

      nir_function_impl *impl = nir_shader_get_entrypoint(shader);
      /* KK_WORKAROUND_16 */
      P(ctx, "__attribute__((noinline))\n");
      P(ctx, "%s ray_int_%u(\n", output_type(shader), group_idx);
      ctx->indentlevel++;
      P_IND(ctx, "thread kk_ray_context &rt_ctx,\n");
      P_IND(ctx, "constant Buffer &buf0,\n");
      P_IND(ctx, "constant SamplerTable &sampler_table\n");
      ctx->indentlevel--;
      P(ctx, ")\n");
      P(ctx, "{\n");
      ctx->indentlevel++;

      msl_emit_output_var(ctx, shader);
      P_IND(ctx, "BoundingBoxIntersection bb{};\n");
      emit_local_vars(ctx, shader);
      predeclare_ray_queries(ctx, impl);
      predeclare_ssa_values(ctx, impl);

      foreach_list_typed(nir_cf_node, node, node, &impl->body) {
         cf_node_to_metal(ctx, node);
      }
      emit_output_return(ctx, shader);
      ctx->indentlevel--;
      P(ctx, "}\n");

      // Restore context
      _mesa_hash_table_destroy(ctx->types, NULL);
      ctx->shader = saved_shader;
      ctx->types = saved_types;
   }
}

static void
emit_closest_hit_shaders(struct nir_to_msl_ctx *ctx, nir_shader **shaders,
                         uint32_t shader_count)
{
   // Loop over groups instead of shaders
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      // Only emit for groups with closest hit shaders
      if (group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR &&
          group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      // Find the closest hit shader in this group
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_CLOSEST_HIT) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader) {
         // No closest hit shader in this group
         continue;
      }

      // Run type inference for this closest hit shader
      nir_shader *saved_shader = ctx->shader;
      struct hash_table *saved_types = ctx->types;
      ctx->shader = shader;
      ctx->types = msl_infer_types(shader);

      nir_function_impl *impl = nir_shader_get_entrypoint(shader);
      /* KK_WORKAROUND_16 */
      P(ctx, "__attribute__((noinline))\n");
      P(ctx, "%s closest_hit_%u(\n", output_type(shader), group_idx);
      ctx->indentlevel++;
      emit_prepended_inputs_no_attributes(ctx, shader);
      P_IND(
         ctx,
         "intersection_function_table<triangle_data, instancing, world_space_data> _kk_ift,\n");
      P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
      ctx->indentlevel--;
      P(ctx, ")\n");
      P(ctx, "{\n");
      ctx->indentlevel++;
      msl_emit_output_var(ctx, shader);
      emit_local_vars(ctx, shader);
      predeclare_ray_queries(ctx, impl);
      predeclare_ssa_values(ctx, impl);
      foreach_list_typed(nir_cf_node, node, node, &impl->body) {
         cf_node_to_metal(ctx, node);
      }
      emit_output_return(ctx, shader);
      ctx->indentlevel--;
      P(ctx, "}\n");

      /* Restore context */
      _mesa_hash_table_destroy(ctx->types, NULL);
      ctx->shader = saved_shader;
      ctx->types = saved_types;
   }
}

static void
emit_any_hit_shaders(struct nir_to_msl_ctx *ctx, nir_shader **shaders,
                     uint32_t shader_count)
{
   // Loop over groups instead of shaders
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      // Only emit for groups with any hit shaders
      if (group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_TRIANGLES_HIT_GROUP_KHR &&
          group->type !=
             VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      // Find the any hit shader in this group
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_ANY_HIT) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader) {
         // No any hit shader in this group
         continue;
      }

      // Run type inference for this any hit shader
      nir_shader *saved_shader = ctx->shader;
      struct hash_table *saved_types = ctx->types;
      ctx->shader = shader;
      ctx->types = msl_infer_types(shader);

      nir_function_impl *impl = nir_shader_get_entrypoint(shader);
      /* KK_WORKAROUND_16 */
      P(ctx, "__attribute__((noinline))\n");
      P(ctx, "%s any_hit_%u(\n", output_type(shader), group_idx);
      ctx->indentlevel++;
      emit_prepended_inputs_no_attributes(ctx, shader);
      P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
      ctx->indentlevel--;
      P(ctx, ")\n");
      P(ctx, "{\n");
      ctx->indentlevel++;

      msl_emit_output_var(ctx, shader);
      emit_local_vars(ctx, shader);
      predeclare_ray_queries(ctx, impl);
      predeclare_ssa_values(ctx, impl);
      foreach_list_typed(nir_cf_node, node, node, &impl->body) {
         cf_node_to_metal(ctx, node);
      }

      // Reset shader_base_offset before returning (any-hit is the only shader
      // that uses non-zero offset)
      // TODO: This should be done by caller.
      P_IND(ctx, "rt_ctx.shader_base_offset = 0;\n");

      emit_output_return(ctx, shader);
      ctx->indentlevel--;
      P(ctx, "}\n");

      // Restore context
      _mesa_hash_table_destroy(ctx->types, NULL);
      ctx->shader = saved_shader;
      ctx->types = saved_types;
   }
}

static void
emit_report_ray_intersection_function(struct nir_to_msl_ctx *ctx)
{
   P(ctx, "// Helper function to handle OpReportIntersectionKHR calls\n");
   /* KK_WORKAROUND_16 */
   P(ctx, "__attribute__((noinline))\n");
   P(ctx,
     "bool report_ray_intersection(float hit_distance, uint hit_kind, thread kk_ray_context &rt_ctx)\n");
   P(ctx, "{\n");
   ctx->indentlevel++;
   P_IND(ctx, "constant Buffer &buf0 = *(constant Buffer*)rt_ctx.buf0_addr;\n");
   P_IND(
      ctx,
      "constant SamplerTable &sampler_table = *(constant SamplerTable*)rt_ctx.sampler_table_addr;\n");
   P_IND(
      ctx,
      "constant instance_acceleration_structure &_kk_as = *(constant instance_acceleration_structure*)rt_ctx.as_header;\n");
   P_IND(
      ctx,
      "if (hit_distance < rt_ctx.ray_obj.min_distance || hit_distance > rt_ctx.ray_obj.max_distance) return false;\n\n");
   P_IND(ctx, "// Reset intersection state for this report call\n");
   P_IND(ctx, "rt_ctx.intersection_ignored = false;\n");
   P_IND(ctx, "rt_ctx.ray_terminated = false;\n\n");

   P_IND(ctx,
         "// Update hit information for any-hit and closest-hit shaders\n");
   P_IND(ctx, "rt_ctx.hit_distance = hit_distance;\n");
   P_IND(ctx, "rt_ctx.hit_kind = hit_kind;\n");
   P_IND(ctx, "\n");

   P_IND(
      ctx,
      "rt_ctx.intersection_result = handle_aabb_intersection(buf0, sampler_table, rt_ctx, _kk_as);\n");
   P_IND(ctx, "\n");
   P_IND(ctx, "return rt_ctx.intersection_result.committed;\n");
   ctx->indentlevel--;
   P(ctx, "}\n\n");
}

static void
emit_callable_forward_declarations(struct nir_to_msl_ctx *ctx)
{
   P(ctx, "// Forward declarations for callable functions\n");
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      if (group->type != VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
         continue;

      // Find the callable shader in this group to get the return type
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_CALLABLE) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader)
         continue;

      P(ctx,
        "%s callable_%u(constant Buffer &buf0, constant SamplerTable &sampler_table, ulong shader_record_ptr, thread kk_ray_context &rt_ctx);\n",
        output_type(shader), group_idx);
   }
   P(ctx, "\n");
}

static void
emit_intersection_forward_declarations(struct nir_to_msl_ctx *ctx)
{
   P(ctx, "// Forward declarations for intersection functions\n");
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      // Only emit for groups with intersection shaders
      if (group->type !=
          VK_RAY_TRACING_SHADER_GROUP_TYPE_PROCEDURAL_HIT_GROUP_KHR)
         continue;

      // Find the intersection shader in this group to get the return type
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_INTERSECTION) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader)
         continue;

      // Forward declare ray_int_<group_idx> with rt_ctx and buffer parameters
      P(ctx,
        "%s ray_int_%u(thread kk_ray_context &rt_ctx, constant Buffer &buf0, constant SamplerTable &sampler_table);\n",
        output_type(shader), group_idx);
   }
   P(ctx, "\n");
}

static void
emit_intersection_dispatcher(struct nir_to_msl_ctx *ctx)
{
   P(ctx, "// Runtime dispatcher - the only Metal intersection function\n");
   P(ctx,
     "[[intersection(bounding_box, triangle_data, instancing, world_space_data)]]\n");
   P(ctx, "BoundingBoxIntersection intersection_dispatcher(\n");
   ctx->indentlevel++;
   P_IND(
      ctx,
      "ray_data kk_intersection_payload &intersection_payload [[payload]],\n");
   P_IND(ctx, "uint primitive_id [[primitive_id]],\n");
   P_IND(ctx, "uint geometry_id [[geometry_id]],\n");
   P_IND(ctx, "uint instance_id [[instance_id]],\n");
   P_IND(ctx, "float ray_min_distance [[min_distance]]\n");
   ctx->indentlevel--;
   P(ctx, ")\n");
   P(ctx, "{\n");
   ctx->indentlevel++;
   P_IND(ctx, "// Opacity culling at hardware traversal level\n");
   P_IND(ctx, "BoundingBoxIntersection result;\n");
   P_IND(
      ctx,
      "constant instance_acceleration_structure &_kk_as = *(constant instance_acceleration_structure*)intersection_payload.as_header;\n");
   P_IND(
      ctx,
      "OpacityResult opacity_result = determine_opacity_and_culling(_kk_as, instance_id, geometry_id, intersection_payload.ray_flags);\n");
   P_IND(ctx, "if (opacity_result.geometry_culled) {\n");
   P_IND(ctx, "    return BoundingBoxIntersection{};\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "\n");
   P_IND(
      ctx,
      "// A tmax change invalidates the old ordinals. Omit the committed AABB\n");
   P_IND(ctx, "// when enumeration restarts in the narrowed candidate set.\n");
   P_IND(
      ctx,
      "if (primitive_id == intersection_payload.committed_primitive_id &&\n");
   P_IND(ctx,
         "    geometry_id == intersection_payload.committed_geometry_id &&\n");
   P_IND(ctx,
         "    instance_id == intersection_payload.committed_instance_id) {\n");
   P_IND(ctx, "    return BoundingBoxIntersection{};\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "\n");
   P_IND(ctx,
         "// Use counter to accept only the Nth AABB in traversal order\n");
   P_IND(ctx, "uint my_aabb_idx = intersection_payload.aabb_counter++;\n");
   P_IND(ctx, "if (my_aabb_idx != intersection_payload.aabb_target) {\n");
   P_IND(ctx, "    // Not our target AABB - reject it\n");
   P_IND(ctx, "    return BoundingBoxIntersection{};\n");
   P_IND(ctx, "}\n");
   P_IND(ctx, "// Accept this AABB; actual intersection shader\n");
   P_IND(
      ctx,
      "// runs in compute context (trace_ray_recursive) where intersection_query is legal\n");
   P_IND(ctx, "result.accept = true;\n");
   P_IND(
      ctx,
      "// The real procedural distance is unknown here, so report the candidate at\n");
   P_IND(
      ctx,
      "// the ray's near limit. Metal keeps only the nearest intersection, so\n");
   P_IND(
      ctx,
      "// reporting at [[max_distance]] would let any triangle in the interval win\n");
   P_IND(
      ctx,
      "// even when the procedural hit is closer. trace_ray_recursive resolves the\n");
   P_IND(
      ctx,
      "// true ordering by narrowing the ray tmax once the intersection shader ran.\n");
   P_IND(ctx, "result.hit_t = ray_min_distance;\n");
   P_IND(ctx, "\n");
   P_IND(ctx, "return result;\n");
   ctx->indentlevel--;
   P(ctx, "}\n\n");
}

static void
emit_callable_shaders(struct nir_to_msl_ctx *ctx, nir_shader **shaders,
                      uint32_t shader_count)
{
   for (uint32_t group_idx = 0; group_idx < ctx->group_count; group_idx++) {
      struct kk_rt_group *group = &ctx->groups[group_idx];

      if (group->type != VK_RAY_TRACING_SHADER_GROUP_TYPE_GENERAL_KHR)
         continue;

      // Find the miss shader in this group
      nir_shader *shader = NULL;
      for (uint32_t stage_idx = 0; stage_idx < group->stage_count;
           stage_idx++) {
         if (group->stages[stage_idx].stage == MESA_SHADER_CALLABLE) {
            shader = group->stages[stage_idx].nir;
            break;
         }
      }

      if (!shader) {
         // No callable shader in this group
         continue;
      }

      // Run type inference for this callable shader
      nir_shader *saved_shader = ctx->shader;
      struct hash_table *saved_types = ctx->types;
      ctx->shader = shader;
      ctx->types = msl_infer_types(shader);

      nir_function_impl *impl = nir_shader_get_entrypoint(shader);
      P(ctx, "%s callable_%u(\n", output_type(shader), group_idx);
      ctx->indentlevel++;
      emit_prepended_inputs_no_attributes(ctx, shader);
      P_IND(ctx, "ulong shader_record_ptr,\n");
      P_IND(ctx, "thread kk_ray_context &rt_ctx\n");
      ctx->indentlevel--;
      P(ctx, ")\n");
      P(ctx, "{\n");
      ctx->indentlevel++;
      msl_emit_output_var(ctx, shader);
      emit_local_vars(ctx, shader);
      predeclare_ray_queries(ctx, impl);
      predeclare_ssa_values(ctx, impl);
      foreach_list_typed(nir_cf_node, node, node, &impl->body) {
         cf_node_to_metal(ctx, node);
      }
      emit_output_return(ctx, shader);
      ctx->indentlevel--;
      P(ctx, "}\n");

      // Restore context
      _mesa_hash_table_destroy(ctx->types, NULL);
      ctx->shader = saved_shader;
      ctx->types = saved_types;
   }
}

// Emit the kernel entry point. Direct launches are split into bounded Metal
// dispatches and use the root table's base/count to select each chunk.
// Indirect launches use a zero chunk count and wrap the body in a grid-stride
// loop over the full launch. Both paths reuse one scratch frame per Metal
// worker (indexed by thread_position_in_grid, not by logical ray). The worker
// count is always at least one, so the loop can never stride by zero.
static void
emit_raygen_shader(struct nir_to_msl_ctx *ctx, nir_shader *shader)
{
   nir_function_impl *impl = nir_shader_get_entrypoint(shader);
   P(ctx, "%s %s %s(\n", get_stage_string(shader->info.stage),
     output_type(shader), get_entrypoint_name(shader));
   ctx->indentlevel++;
   P_IND(ctx,
         "uint3 _kk_thread_position_in_grid [[thread_position_in_grid]],\n");
   P_IND(ctx,
         "uint3 gl_LocalInvocationID [[thread_position_in_threadgroup]],\n");
   emit_inputs(ctx, shader);
   ctx->indentlevel--;
   P(ctx, ")\n");
   P(ctx, "{\n");
   // Read gl_RayLaunchSizeEXT via indirection (allows both direct and indirect
   // dispatch to work)
   P_IND(
      ctx,
      "uint64_t ray_launch_size_ptr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.ray_launch_size_addr_offset);
   P_IND(ctx, "uint3 gl_RayLaunchSizeEXT = uint3(\n");
   ctx->indentlevel++;
   P_IND(ctx, "*(device uint32_t*)(ray_launch_size_ptr),\n");
   P_IND(ctx, "*(device uint32_t*)(ray_launch_size_ptr + 4),\n");
   P_IND(ctx, "*(device uint32_t*)(ray_launch_size_ptr + 8));\n");
   ctx->indentlevel--;
   P_IND(ctx, "uint _kk_worker_count = "
              "*(device uint32_t*)(ray_launch_size_ptr + 12);\n");
   P_IND(
      ctx,
      "uint64_t _kk_ray_launch_base = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.ray_launch_base_offset);
   P_IND(
      ctx,
      "uint64_t _kk_ray_launch_count = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.ray_launch_count_offset);
   P_IND(ctx, "uint64_t _kk_total_threads = "
              "(uint64_t)gl_RayLaunchSizeEXT.x * "
              "gl_RayLaunchSizeEXT.y * gl_RayLaunchSizeEXT.z;\n");
   P_IND(ctx, "uint64_t _kk_global_thread_id = "
              "_kk_ray_launch_base + _kk_thread_position_in_grid.x;\n");
   P_IND(ctx, "uint64_t _kk_dispatch_end = _kk_ray_launch_count == 0 ? "
              "_kk_total_threads : min(_kk_total_threads, "
              "_kk_ray_launch_base + _kk_ray_launch_count);\n");
   P_IND(ctx, "if (_kk_thread_position_in_grid.x >= _kk_worker_count)\n");
   ctx->indentlevel++;
   P_IND(ctx, "return;\n");
   ctx->indentlevel--;
   P_IND(ctx, "// Read scratch buffer base address from root buffer\n");
   P_IND(
      ctx,
      "uint64_t scratch_buffer_base = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.scratch_buffer_addr_offset);
   P_IND(
      ctx,
      "uint64_t scratch_buffer_stride = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u);\n",
      ctx->sbt.scratch_buffer_stride_offset);
   P_IND(ctx, "while (_kk_global_thread_id < _kk_dispatch_end) {\n");
   ctx->indentlevel++;
   P_IND(ctx, "uint3 gl_RayLaunchIDEXT = uint3(\n");
   ctx->indentlevel++;
   P_IND(ctx, "uint(_kk_global_thread_id %% gl_RayLaunchSizeEXT.x),\n");
   P_IND(ctx, "uint((_kk_global_thread_id / gl_RayLaunchSizeEXT.x) %% "
              "gl_RayLaunchSizeEXT.y),\n");
   P_IND(ctx, "uint(_kk_global_thread_id / "
              "((uint64_t)gl_RayLaunchSizeEXT.x * "
              "gl_RayLaunchSizeEXT.y)));\n");
   ctx->indentlevel--;
   P_IND(ctx, "// Scratch is reused by sequential logical rays.\n");
   P_IND(
      ctx,
      "uint64_t scratch_buffer_addr = scratch_buffer_base + (uint64_t)_kk_thread_position_in_grid.x * scratch_buffer_stride;\n");
   P_IND(ctx, "kk_ray_context rt_ctx {\n");
   ctx->indentlevel++;
   P_IND(ctx, ".ray_launch_id = gl_RayLaunchIDEXT,\n");
   P_IND(ctx, ".ray_launch_size = gl_RayLaunchSizeEXT,\n");
   P_IND(ctx, ".stack_ptr = 0,  // Raygen starts at stack offset 0\n");
   P_IND(ctx, ".shader_base_offset = 0,\n");
   P_IND(
      ctx,
      ".shader_call_data_offset = 0,  // Raygen payload at offset 0 (no adjustment needed)\n");
   // Raygen shader record is at raygen SBT base + 32 bytes (after shader group
   // handle)
   P_IND(
      ctx,
      ".shader_record_ptr = *(constant uint64_t*)((constant uint8_t*)&buf0.contents[0] + %u) + 32,\n",
      ctx->sbt.raygen_addr_offset);
   P_IND(ctx, ".scratch_addr = scratch_buffer_addr,\n");
   ctx->indentlevel--;
   P_IND(ctx, "};\n");
   msl_emit_output_var(ctx, shader);
   emit_local_vars(ctx, shader);

   predeclare_ray_queries(ctx, impl);
   predeclare_ssa_values(ctx, impl);
   foreach_list_typed(nir_cf_node, node, node, &impl->body) {
      cf_node_to_metal(ctx, node);
   }

   emit_output_return(ctx, shader);
   P_IND(ctx, "_kk_global_thread_id += _kk_worker_count;\n");
   ctx->indentlevel--;
   P_IND(ctx, "}\n");
   P(ctx, "}\n");
}

char *
rt_nir_to_msl(nir_shader **shaders, uint32_t shader_count,
              struct kk_rt_scratch_layout *scratch_layout,
              struct kk_rt_group *groups, uint32_t group_count,
              uint64_t rt_pipeline_flags,
              const struct shader_binding_table_info *sbt_options,
              void *mem_ctx)
{
   /* Find the raygen shader (not necessarily at index 0 when using pipeline
    * libraries) */
   nir_shader *raygen_shader = NULL;
   for (uint32_t i = 0; i < shader_count; i++) {
      if (shaders[i]->info.stage == MESA_SHADER_RAYGEN) {
         raygen_shader = shaders[i];
         break;
      }
   }
   assert(raygen_shader && "No raygen shader found");
   /* Need to rename the entrypoint here since hardcoded shaders used by vk_meta
    * don't go through the preprocess step since we are the ones creating them.
    */
   rename_main_entrypoint(raygen_shader);

   // for (uint32_t i = 0; i < shader_count; i++) {
   //    nir_shader *shader = shaders[i];
   //    nir_print_shader(shader, stdout);
   // }

   struct nir_to_msl_ctx ctx = {
      .shader = raygen_shader,
      .text = _mesa_string_buffer_create(mem_ctx, 1024),
      .ray_query_vars = _mesa_hash_table_create(mem_ctx, _mesa_hash_pointer,
                                                _mesa_key_pointer_equal),
      .ray_query_counter = 0,
      .scratch_layout = *scratch_layout,
      .groups = groups,
      .group_count = group_count,
      .rt_pipeline_flags = rt_pipeline_flags,
      .sbt = *sbt_options};
   msl_gather_info(&ctx, NULL);

   P(&ctx, "// Generated by Mesa compiler\n");
   P(&ctx, "#include <metal_stdlib>\n");
   P(&ctx, "#include <metal_raytracing>\n");
   P(&ctx, "#include <simd/simd.h>\n");
   P(&ctx, "using namespace metal;\n");
   P(&ctx, "using namespace raytracing;\n");

   msl_emit_io_blocks(&ctx, raygen_shader);

   emit_msl_helper_structures(&ctx);

   // Emit the full translated-shader thread context separately from the small
   // payload Metal carries through procedural intersection traversal.
   P(&ctx, "\n// Ray tracing thread context\n");
   P(&ctx,
     "struct KK_Ray { float3 origin; float3 direction; float min_distance; float max_distance; KK_Ray(float3 o, float3 d, float min_d, float max_d) : origin(o), direction(d), min_distance(min_d), max_distance(max_d) {} KK_Ray() {} };\n");
   P(&ctx, "struct kk_ray_context {\n");
   P(&ctx,
     "    // Ray launch context (copyable fields only - other intrinsics available via Metal attributes)\n");
   P(&ctx, "    KK_Ray ray_obj;\n");
   P(&ctx, "    uint3 ray_launch_id;\n");
   P(&ctx, "    uint3 ray_launch_size;\n");
   P(&ctx, "    float current_tmin;\n");
   P(&ctx,
     "    float hit_distance;          // Valid in closest_hit/any_hit\n");
   P(&ctx,
     "    float2 barycentrics;         // Valid in triangle closest_hit/any_hit\n");
   P(&ctx, "    uint primitive_id;           // Valid in hit shaders\n");
   P(&ctx, "    uint geometry_id;            // Valid in hit shaders\n");
   P(&ctx, "    uint instance_id;            // Valid in hit shaders\n");
   P(&ctx, "    uint instance_custom_index;  // Valid in hit shaders\n");
   P(&ctx, "    uint hit_group_handle;       // Valid in hit shaders\n");
   P(&ctx, "    // Any-hit control flow flags\n");
   P(&ctx,
     "    bool intersection_ignored;   // Set by ignoreIntersectionEXT() in any-hit\n");
   P(&ctx, "    float3 world_ray_origin;     // Ray origin in world space\n");
   P(&ctx,
     "    float3 world_ray_direction;  // Ray direction in world space\n");
   P(&ctx, "    float3 object_ray_origin;    // Ray origin in object space\n");
   P(&ctx,
     "    float3 object_ray_direction; // Ray direction in object space\n");
   P(&ctx,
     "    float4x3 world_to_object;   // Transform from world to object space\n");
   P(&ctx,
     "    float4x3 object_to_world;   // Transform from object to world space\n");
   P(&ctx,
     "    bool ray_terminated;        // Set by terminateRayEXT() in any-hit\n");
   P(&ctx,
     "    // Buffer addresses (Metal doesn't allow pointers in payload, so use uint64_t)\n");
   P(&ctx, "    uint64_t buf0_addr;\n");
   P(&ctx, "    uint64_t sampler_table_addr;\n");
   P(&ctx, "    uint64_t as_header;\n");
   P(&ctx, "    // uint64_t fields for alignment\n");
   P(&ctx, "    uint64_t sbt_hit_base_addr;\n");
   P(&ctx,
     "    uint64_t shader_record_ptr;  // Address of current shader's record data\n");
   P(&ctx, "    // uint32_t fields\n");
   P(&ctx, "    uint32_t sbt_record_offset;\n");
   P(&ctx, "    uint32_t sbt_record_stride;\n");
   P(&ctx, "    uint32_t sbt_hit_stride;\n");
   P(&ctx, "    uint32_t hit_kind;\n");
   P(&ctx, "    uint32_t ray_flags;\n");
   P(&ctx, "    uint32_t cull_mask;\n");
   P(&ctx,
     "    uint32_t aabb_target;   // Which AABB to accept (by traversal order index)\n");
   P(&ctx, "    // Stack management (lavapipe standard approach)\n");
   P(&ctx,
     "    uint32_t stack_ptr;                 // Current stack pointer for scratch allocation\n");
   P(&ctx,
     "    uint32_t shader_base_offset;        // base offset needed for any-hit called by isec\n");
   P(&ctx,
     "    int32_t shader_call_data_offset;    // Runtime offset for payload access (can be negative!)\n");
   P(&ctx, "    IntersectionResult intersection_result;\n");
   P(&ctx, "    // Unified scratch buffer (following lavapipe design)\n");
   P(&ctx,
     "    // Layout per recursion level: [hit_attribs(32)][local_vars][payloads]\n");
   P(&ctx,
     "    // Hit attributes at scratch[stack_ptr + shader_base_offset + 0], payloads at scratch[stack_ptr + shader_base_offset + shader_call_data_offset]\n");
   P(&ctx,
     "    uint64_t scratch_addr;  // Device buffer address for scratch allocation\n");
   P(&ctx, "};\n\n");
   P(&ctx, "struct kk_intersection_payload {\n");
   P(&ctx, "    uint64_t as_header;\n");
   P(&ctx, "    uint32_t ray_flags;\n");
   P(&ctx, "    uint32_t aabb_counter;\n");
   P(&ctx, "    uint32_t aabb_target;\n");
   P(&ctx, "    uint32_t committed_primitive_id;\n");
   P(&ctx, "    uint32_t committed_geometry_id;\n");
   P(&ctx, "    uint32_t committed_instance_id;\n");
   P(&ctx, "};\n\n");

   // Emit MSL helper functions for trace_ray_recursive

   emit_msl_opacity_helper_function(&ctx);

   msl_forward_declare_recursive_trace_function(&ctx, raygen_shader);

   emit_callable_forward_declarations(&ctx);

   emit_intersection_forward_declarations(&ctx);

   emit_intersection_dispatcher(&ctx);

   emit_any_hit_shaders(&ctx, shaders, shader_count);

   emit_msl_aabb_intersection_handler(&ctx, shaders, shader_count);

   emit_msl_triangle_intersection_handler(&ctx, shaders, shader_count);

   emit_report_ray_intersection_function(&ctx);

   emit_intersection_shaders(&ctx, shaders, shader_count);

   emit_miss_shaders(&ctx, shaders, shader_count);

   emit_closest_hit_shaders(&ctx, shaders, shader_count);

   emit_callable_shaders(&ctx, shaders, shader_count);

   msl_emit_recursive_trace_function(&ctx, shaders, shader_count);

   emit_raygen_shader(&ctx, raygen_shader);

   char *ret = ctx.text->buf;
   ralloc_steal(mem_ctx, ctx.text->buf);
   ralloc_free(ctx.text);
   _mesa_hash_table_destroy(ctx.types, NULL);
   _mesa_hash_table_destroy(ctx.ray_query_vars, NULL);
   return ret;
}
