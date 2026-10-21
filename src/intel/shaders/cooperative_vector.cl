/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "libintel_shaders.h"
#include "util/float8_impl.h"

/* VK_NV_cooperative_vector matrix conversion.  The FP8 helpers are shared
 * with the host-side vkConvertCooperativeVectorMatrixNV implementation.
 */

static float anv_cvec_load_value(global void *src, uint type)
{
   switch (type) {
   case ANV_CVEC_TYPE_FLOAT32:
      return *(global float *)src;
   case ANV_CVEC_TYPE_FLOAT16:
      return vload_half(0, (global half *)src);
   case ANV_CVEC_TYPE_FLOAT_E4M3:
      return _mesa_e4m3fn_to_float_impl(*(global uchar *)src);
   case ANV_CVEC_TYPE_FLOAT_E5M2:
      return _mesa_e5m2_to_float_impl(*(global uchar *)src);
   default:
      return 0.0f;
   }
}

static void anv_cvec_store_value(global void *dst, uint type, float value)
{
   switch (type) {
   case ANV_CVEC_TYPE_FLOAT32:
      *(global float *)dst = value;
      break;
   case ANV_CVEC_TYPE_FLOAT16:
      vstore_half_rte(value, 0, (global half *)dst);
      break;
   case ANV_CVEC_TYPE_FLOAT_E4M3:
      *(global uchar *)dst = _mesa_float_to_e4m3fn_impl(value);
      break;
   case ANV_CVEC_TYPE_FLOAT_E5M2:
      *(global uchar *)dst = _mesa_float_to_e5m2_impl(value);
      break;
   default:
      break;
   }
}

static uint anv_cvec_type_size(uint type)
{
   switch (type) {
   case ANV_CVEC_TYPE_FLOAT32:
   case ANV_CVEC_TYPE_SINT32:
      return 4;
   case ANV_CVEC_TYPE_FLOAT16:
      return 2;
   default:
      return 1;
   }
}

static ulong anv_cvec_elem_offset(bool tiled, bool row_major, ulong stride,
                                  uint r, uint c, uint cols, uint es)
{
   if (tiled)
      return intel_cvec_element_offset(r, c, cols, es);
   if (row_major)
      return r * stride + (ulong)c * es;
   return c * stride + (ulong)r * es;
}

/* Convert one matrix element per invocation. */
void genX(libanv_convert_cooperative_vector)(global void *dst_base,
                                             global void *src_base,
                                             uint rows,
                                             uint cols,
                                             ulong src_stride,
                                             ulong dst_stride,
                                             uint flags,
                                             ulong elem_index)
{
   uint src_type = (flags >> ANV_CVEC_CONVERT_SRC_TYPE_SHIFT) & 0xf;
   uint dst_type = (flags >> ANV_CVEC_CONVERT_DST_TYPE_SHIFT) & 0xf;
   bool src_row_major = (flags & ANV_CVEC_CONVERT_SRC_ROW_MAJOR) != 0;
   bool dst_row_major = (flags & ANV_CVEC_CONVERT_DST_ROW_MAJOR) != 0;

   uint src_es = anv_cvec_type_size(src_type);
   uint dst_es = anv_cvec_type_size(dst_type);
   bool src_tiled = (flags & ANV_CVEC_CONVERT_SRC_TILED) != 0;
   bool dst_tiled = (flags & ANV_CVEC_CONVERT_DST_TILED) != 0;
   ulong dst_rows = dst_tiled ? intel_cvec_tiled_rows(rows) : rows;
   ulong dst_cols = dst_tiled ? intel_cvec_tiled_cols(cols, dst_es) : cols;
   if (elem_index >= dst_rows * dst_cols)
      return;

   uint r = elem_index / dst_cols;
   uint c = elem_index % dst_cols;
   ulong dst_offset = anv_cvec_elem_offset(dst_tiled, dst_row_major,
                                           dst_stride, r, c, cols, dst_es);
   global void *dst = dst_base + dst_offset;
   if (r >= rows || c >= cols) {
      switch (dst_es) {
      case 4:
         *(global uint *)dst = 0;
         break;
      case 2:
         *(global ushort *)dst = 0;
         break;
      default:
         *(global uchar *)dst = 0;
         break;
      }
      return;
   }

   ulong src_offset = anv_cvec_elem_offset(src_tiled, src_row_major,
                                           src_stride, r, c, cols, src_es);
   global void *src = src_base + src_offset;

   if (src_type == dst_type) {
      /* Same type: raw copy of the element bytes. */
      switch (src_es) {
      case 4:
         *(global uint *)dst = *(global uint *)src;
         break;
      case 2:
         *(global ushort *)dst = *(global ushort *)src;
         break;
      default:
         *(global uchar *)dst = *(global uchar *)src;
         break;
      }
   } else {
      anv_cvec_store_value(dst, dst_type,
                           anv_cvec_load_value(src, src_type));
   }
}
