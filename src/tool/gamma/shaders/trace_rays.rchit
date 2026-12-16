#version 460 core

#extension GL_GOOGLE_include_directive : require

#extension GL_EXT_buffer_reference : require
#extension GL_EXT_shader_explicit_arithmetic_types_int8 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int16 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int32 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require
#extension GL_EXT_scalar_block_layout : require
#extension GL_EXT_ray_tracing : require

#define GAMMA_USA_BDA
#include "gamma_shader_interface.h"

layout(push_constant, std430) uniform Constants {
   gamma_trace_rays_push_constants consts;
};

uint32_t
hash32(uint32_t x)
{
   x ^= x >> 17;
   x *= 0xed5ad4bbU;
   x ^= x >> 11;
   x *= 0xac4c1b51U;
   x ^= x >> 15;
   x *= 0x31848babU;
   x ^= x >> 14;
   return x;
}

void
main()
{
   uint32_t hash = hash32(gl_PrimitiveID);
   hash += hash32(gl_InstanceID);
   hash += hash32(gl_InstanceCustomIndexEXT);
   hash += hash32(gl_GeometryIndexEXT);
   hash += hash32(floatBitsToUint(gl_HitTEXT));

   atomicAdd(DEREF(REF(uint32_t)(consts.hash_addr)), hash);
}
