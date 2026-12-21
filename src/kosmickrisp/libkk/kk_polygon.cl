/*
 * Copyright 2026 Nilton Perim Neto
 * SPDX-License-Identifier: MIT
 */

#include "kk_polygon.h"

#pragma OPENCL FP_CONTRACT OFF

/* Request the fused NIR operation directly. The generic bindgen compiler
 * has no libclc fallback for OpenCL fma().
 */
float nir_ffma(float a, float b, float c);

/* Expand along the first coordinate of the three vertices. */
static inline float
det3(float3 a, float3 b, float3 c)
{
   return a.x * (b.y * c.z - c.y * b.z) - b.x * (a.y * c.z - c.y * a.z) +
          c.x * (a.y * b.z - b.y * a.z);
}

/* Signed area in homogeneous coordinates, also used for depth slope. */
float
kk_polygon_det(float4 p0, float4 p1, float4 p2)
{
   return det3(p0.xyw, p1.xyw, p2.xyw);
}

/* Bias runs after clipping. Keep inside vertices in the clip volume and
 * leave outside vertices for Metal to clip at their original depth.
 */
static inline float
biased_z(float4 p, float bias, uint clip_z)
{
   float z = nir_ffma(bias, p.w, p.z);
   int inside = (p.z >= 0.0f) & (p.z <= p.w);
   float clipped = select(p.z, fmin(fmax(z, 0.0f), p.w), inside);
   return select(z, clipped, clip_z);
}

static inline float
window_depth(float4 p, float scale, float base)
{
   return select(0.0f, fabs(nir_ffma(scale, p.z / p.w, base)), p.w != 0.0f);
}

/* Fixed-size copies preserve vector loads in vtn_bindgen2. vload2 and
 * vload4 split into scalar loads, and the arrays need only float alignment.
 */
static inline float2
load_pair(constant float *src)
{
   float2 pair;
   __builtin_memcpy(&pair, src, sizeof(pair));
   return pair;
}

/* Compute the bias once for all three vertices of the triangle. */
float3
kk_polygon_biased_z(constant struct kk_polygon_params *params, uint viewport,
                    float4 p0, float4 p1, float4 p2, float det, uint z_emulated,
                    float coeff)
{
   float2 inv_size = load_pair(params->viewport_inv_size[viewport]);
   float2 depth = load_pair(params->viewport_depth[viewport]);
   float4 factors;
   __builtin_memcpy(&factors, params->depth_bias, sizeof(factors));
   uint clip_z = params->clip_z;

   /* If an earlier stage applied the viewport transform, use identity. */
   float scale = select(depth.y * (1.0f - coeff), 1.0f, z_emulated);
   float base = select(nir_ffma(depth.y, coeff, depth.x), 0.0f, z_emulated);

   float dx = det3(p0.yzw, p1.yzw, p2.yzw);
   float dy = det3(p0.xzw, p1.xzw, p2.xzw);
   float gradient = fmax(fabs(dx) * inv_size.x, fabs(dy) * inv_size.y);
   float slope = 2.0f * (gradient * fabs(scale)) / fabs(det);
   slope = select(0.0f, slope, det != 0.0f);

   /* For floating-point depth, r is one ULP at the largest absolute depth. */
   float max_z =
      fmax(window_depth(p0, scale, base),
           fmax(window_depth(p1, scale, base), window_depth(p2, scale, base)));
   int exponent = as_int(max_z) & 0x7f800000;
   float float_r = as_float(max(exponent - (23 << 23), 0));
   float r = select(float_r, factors.w, factors.w != 0.0f);

   float offset = nir_ffma(factors.y, slope, factors.x * r);
   offset = select(offset, fmin(offset, factors.z), factors.z > 0.0f);
   offset = select(offset, fmax(offset, factors.z), factors.z < 0.0f);

   float bias = select(0.0f, offset / scale, scale != 0.0f);
   return (float3)(biased_z(p0, bias, clip_z), biased_z(p1, bias, clip_z),
                   biased_z(p2, bias, clip_z));
}

/* Opposite corners of a one-pixel quad. Collapse it outside the XY clip
 * volume so a point just outside the viewport cannot cover an edge pixel.
 */
float4
kk_polygon_quad_bounds(constant struct kk_polygon_params *params, uint viewport,
                       float4 p)
{
   float2 inv_size = load_pair(params->viewport_inv_size[viewport]);
   int inside = (p.w > 0.0f) & (fabs(p.x) <= p.w) & (fabs(p.y) <= p.w);
   /* Vector select tests the sign bit of each mask component. */
   float2 radius = select((float2)(0.0f), p.w * inv_size, (int2)(-inside));
   return (float4)(p.xy - radius, p.xy + radius);
}
