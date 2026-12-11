
#include "ctn_nir_intrinsics.h"

/* C math.h compatibility functions */

unsigned long
lrintf(float f)
{
   return op_f2i32_rtne(f);
}

float
fabsf(float f)
{
   return op_fabs(f);
}

double
fmax(double d1, double d2)
{
   return op_fmax(d1, d2);
}

double
fmin(double d1, double d2)
{
   return op_fmin(d1, d2);
}

float
fmaxf(float f1, float f2)
{
   return op_fmax(f1, f2);
}

float
fminf(float f1, float f2)
{
   return op_fmin(f1, f2);
}

double
round(double f)
{
   return op_fround_even(f);
}

float
roundf(float f)
{
   return op_fround_even(f);
}

double
fract(double f)
{
   return op_ffract(f);
}

float
fractf(float f)
{
   return op_ffract(f);
}

uint32_t
uclamp1(uint32_t val, uint32_t min, uint32_t max)
{
   return op_umin(op_umax(val, min), max);
}

unsigned2
uclamp2(unsigned2 val, unsigned2 min, unsigned2 max)
{
   return op_umin(op_umax(val, min), max);
}

unsigned3
uclamp3(unsigned3 val, unsigned3 min, unsigned3 max)
{
   return op_umin(op_umax(val, min), max);
}

unsigned4
uclamp4(unsigned4 val, unsigned4 min, unsigned4 max)
{
   return op_umin(op_umax(val, min), max);
}

float
fclamp1(float val, float min, float max)
{
   return op_fmin(op_fmax(val, min), max);
}

float2
fclamp2(float2 val, float2 min, float2 max)
{
   return op_fmin(op_fmax(val, min), max);
}

float3
fclamp3(float3 val, float3 min, float3 max)
{
   return op_fmin(op_fmax(val, min), max);
}

float4
fclamp4(float4 val, float4 min, float4 max)
{
   return op_fmin(op_fmax(val, min), max);
}

mat3x4
mat3x4_from_array(float arr[3][4])
{
   mat3x4 ret = {
      {arr[0][0], arr[0][1], arr[0][2], arr[0][3]},
      {arr[1][0], arr[1][1], arr[1][2], arr[1][3]},
      {arr[2][0], arr[2][1], arr[2][2], arr[2][3]},
   };
   return ret;
}

mat3
mat3x4_to_mat3(mat3x4 mat)
{
   mat3 ret = {
      {mat[0].x, mat[0].y, mat[0].z},
      {mat[1].x, mat[1].y, mat[1].z},
      {mat[2].x, mat[2].y, mat[2].z},
   };
   return ret;
}

mat4
mat3x4_to_mat4(mat3x4 mat)
{
   mat4 ret = {
      {mat[0].x, mat[0].y, mat[0].z, mat[0].w},
      {mat[1].x, mat[1].y, mat[1].z, mat[1].w},
      {mat[2].x, mat[2].y, mat[2].z, mat[2].w},
      {0.0f, 0.0f, 0.0f, 1.0f},
   };
   return ret;
}

mat3x4
mat4_to_mat3x4(mat4 mat)
{
   mat3x4 ret = {
      {mat[0].x, mat[0].y, mat[0].z, mat[0].w},
      {mat[1].x, mat[1].y, mat[1].z, mat[1].w},
      {mat[2].x, mat[2].y, mat[2].z, mat[2].w},
   };
   return ret;
}

mat3
mat4_to_mat3(mat4 mat)
{
   mat3 ret = {
      {mat[0].x, mat[0].y, mat[0].z},
      {mat[1].x, mat[1].y, mat[1].z},
      {mat[2].x, mat[2].y, mat[2].z},
   };
   return ret;
}

float
mat3_det(mat3 mat)
{
   float pos1 = mat[0][0] * mat[1][1] * mat[2][2];
   float pos2 = mat[0][1] * mat[1][2] * mat[2][0];
   float pos3 = mat[0][2] * mat[1][0] * mat[2][1];
   float neg1 = mat[0][2] * mat[1][1] * mat[2][0];
   float neg2 = mat[0][1] * mat[1][0] * mat[2][2];
   float neg3 = mat[0][0] * mat[1][2] * mat[2][1];

   return pos1 + pos2 + pos3 - neg1 - neg2 - neg3;
}

mat3 mat3_abs(mat3 in_mat) {
    mat3 ret = { op_fabs(in_mat[0]), op_fabs(in_mat[1]), op_fabs(in_mat[2]) };
    return ret;
}

mat4
transpose_mat4(mat4 mat)
{
   mat4 out = {
      {mat[0].x, mat[1].x, mat[2].x, mat[3].x},
      {mat[0].y, mat[1].y, mat[2].y, mat[3].y},
      {mat[0].z, mat[1].z, mat[2].z, mat[3].z},
      {mat[0].w, mat[1].w, mat[2].w, mat[3].w},
   };
   return out;
}

mat4
invert_mat4(mat4 in)
{
   float subfactor00 = in[2][2] * in[3][3] - in[3][2] * in[2][3];
   float subfactor01 = in[2][1] * in[3][3] - in[3][1] * in[2][3];
   float subfactor02 = in[2][1] * in[3][2] - in[3][1] * in[2][2];
   float subfactor03 = in[2][0] * in[3][3] - in[3][0] * in[2][3];
   float subfactor04 = in[2][0] * in[3][2] - in[3][0] * in[2][2];
   float subfactor05 = in[2][0] * in[3][1] - in[3][0] * in[2][1];
   float subfactor06 = in[1][2] * in[3][3] - in[3][2] * in[1][3];
   float subfactor07 = in[1][1] * in[3][3] - in[3][1] * in[1][3];
   float subfactor08 = in[1][1] * in[3][2] - in[3][1] * in[1][2];
   float subfactor09 = in[1][0] * in[3][3] - in[3][0] * in[1][3];
   float subfactor10 = in[1][0] * in[3][2] - in[3][0] * in[1][2];
   float subfactor11 = in[1][1] * in[3][3] - in[3][1] * in[1][3];
   float subfactor12 = in[1][0] * in[3][1] - in[3][0] * in[1][1];
   float subfactor13 = in[1][2] * in[2][3] - in[2][2] * in[1][3];
   float subfactor14 = in[1][1] * in[2][3] - in[2][1] * in[1][3];
   float subfactor15 = in[1][1] * in[2][2] - in[2][1] * in[1][2];
   float subfactor16 = in[1][0] * in[2][3] - in[2][0] * in[1][3];
   float subfactor17 = in[1][0] * in[2][2] - in[2][0] * in[1][2];
   float subfactor18 = in[1][0] * in[2][1] - in[2][0] * in[1][1];

   mat4 adj = {
      {
         in[1][1] * subfactor00 - in[1][2] * subfactor01 + in[1][3] * subfactor02,
         -(in[0][1] * subfactor00 - in[0][2] * subfactor01 + in[0][3] * subfactor02),
         in[0][1] * subfactor06 - in[0][2] * subfactor07 + in[0][3] * subfactor08,
         -(in[0][1] * subfactor13 - in[0][2] * subfactor14 + in[0][3] * subfactor15),
      },
      {
         -(in[1][0] * subfactor00 - in[1][2] * subfactor03 + in[1][3] * subfactor04),
         in[0][0] * subfactor00 - in[0][2] * subfactor03 + in[0][3] * subfactor04,
         -(in[0][0] * subfactor06 - in[0][2] * subfactor09 + in[0][3] * subfactor10),
         in[0][0] * subfactor13 - in[0][2] * subfactor16 + in[0][3] * subfactor17,
      },
      {
         in[1][0] * subfactor01 - in[1][1] * subfactor03 + in[1][3] * subfactor05,
         -(in[0][0] * subfactor01 - in[0][1] * subfactor03 + in[0][3] * subfactor05),
         in[0][0] * subfactor11 - in[0][1] * subfactor09 + in[0][3] * subfactor12,
         -(in[0][0] * subfactor14 - in[0][1] * subfactor16 + in[0][3] * subfactor18),
      },
      {

         -(in[1][0] * subfactor02 - in[1][1] * subfactor04 + in[1][2] * subfactor05),
         in[0][0] * subfactor02 - in[0][1] * subfactor04 + in[0][2] * subfactor05,
         -(in[0][0] * subfactor08 - in[0][1] * subfactor10 + in[0][2] * subfactor12),
         in[0][0] * subfactor15 - in[0][1] * subfactor17 + in[0][2] * subfactor18,
      },
   };

   float det = in[0][0] * adj[0][0] + in[0][1] * adj[1][0] + in[0][2] * adj[2][0] + in[0][3] * adj[3][0];
   float4 det4 = {det, det, det, det};

   mat4 ret = {
      adj[0] / det4,
      adj[1] / det4,
      adj[2] / det4,
      adj[3] / det4,
   };
   return ret;
}

float4
mult_mat4_vec4(mat4 mat, float4 vec)
{
   float4 ret = {
      op_fdot4(mat[0], vec),
      op_fdot4(mat[1], vec),
      op_fdot4(mat[2], vec),
      op_fdot4(mat[3], vec),
   };
   return ret;
}

float3
mult_mat3_vec3(mat3 mat, float3 vec)
{
   float3 ret = {
      op_fdot3(mat[0], vec),
      op_fdot3(mat[1], vec),
      op_fdot3(mat[2], vec),
   };
   return ret;
}
