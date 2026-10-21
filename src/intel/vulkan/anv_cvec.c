/*
 * Copyright 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

/**
 * \file anv_cvec.c
 * VK_NV_cooperative_vector matrix conversion (host side).
 *
 * vkConvertCooperativeVectorMatrixNV is implemented with CPU-only code.
 * The device-side vkCmdConvertCooperativeVectorMatrixNV implementation
 * lives in the internal kernels (see cooperative_vector.cl) and must be
 * kept semantically aligned with this file.
 */

#include "anv_private.h"
#include "anv_internal_kernels.h"

#include "compiler/intel_nir.h"
#include "util/float8.h"
#include "util/half_float.h"

static bool
anv_cvec_layout_is_row_major(VkCooperativeVectorMatrixLayoutNV layout)
{
   return layout != VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_COLUMN_MAJOR_NV;
}

static size_t
anv_cvec_component_size(VkComponentTypeKHR type)
{
   switch (type) {
   case VK_COMPONENT_TYPE_SINT8_KHR:
   case VK_COMPONENT_TYPE_FLOAT_E4M3_NV:
   case VK_COMPONENT_TYPE_FLOAT_E5M2_NV:
      return 1;
   case VK_COMPONENT_TYPE_FLOAT16_KHR:
      return 2;
   case VK_COMPONENT_TYPE_FLOAT32_KHR:
   case VK_COMPONENT_TYPE_SINT32_KHR:
      return 4;
   default:
      UNREACHABLE("invalid cooperative vector component type");
   }
}

#define ASSERT_LAYOUT_MATCH(name)                                             \
   static_assert((unsigned)VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_##name##_NV == \
                 (unsigned)NIR_CVEC_MATRIX_LAYOUT_##name, "must match")
ASSERT_LAYOUT_MATCH(ROW_MAJOR);
ASSERT_LAYOUT_MATCH(COLUMN_MAJOR);
ASSERT_LAYOUT_MATCH(INFERENCING_OPTIMAL);
ASSERT_LAYOUT_MATCH(TRAINING_OPTIMAL);
#undef ASSERT_LAYOUT_MATCH

#define ASSERT_TYPE_MATCH(vk_name, nir_name)                 \
   static_assert((unsigned)VK_COMPONENT_TYPE_##vk_name ==    \
                 (unsigned)NIR_CVEC_TYPE_##nir_name, "must match")
ASSERT_TYPE_MATCH(FLOAT16_KHR, FLOAT16);
ASSERT_TYPE_MATCH(FLOAT32_KHR, FLOAT32);
ASSERT_TYPE_MATCH(SINT8_KHR, SINT8);
ASSERT_TYPE_MATCH(SINT32_KHR, SINT32);
ASSERT_TYPE_MATCH(FLOAT_E4M3_NV, FLOAT_E4M3);
ASSERT_TYPE_MATCH(FLOAT_E5M2_NV, FLOAT_E5M2);
#undef ASSERT_TYPE_MATCH

static bool
anv_cvec_layout_is_tiled(VkCooperativeVectorMatrixLayoutNV layout,
                         VkComponentTypeKHR type)
{
   return intel_cvec_layout_is_tiled((nir_cvec_matrix_layout)layout,
                                     (nir_cvec_type)type);
}

/* Stride between consecutive rows (row-major) or columns (column-major),
 * in bytes.  The stride parameters are ignored for the optimal layouts,
 * which are tightly packed row-major when untiled.
 */
static uint64_t
anv_cvec_layout_stride(VkCooperativeVectorMatrixLayoutNV layout, size_t stride,
                       uint32_t cols, size_t elem_size)
{
   switch (layout) {
   case VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_ROW_MAJOR_NV:
   case VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_COLUMN_MAJOR_NV:
      return stride;
   case VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_INFERENCING_OPTIMAL_NV:
   case VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_TRAINING_OPTIMAL_NV:
      return (uint64_t)cols * elem_size;
   default:
      UNREACHABLE("invalid cooperative vector matrix layout");
   }
}

static bool
anv_cvec_matrix_size(VkCooperativeVectorMatrixLayoutNV layout, size_t stride,
                     uint32_t rows, uint32_t cols, VkComponentTypeKHR type,
                     size_t *out_size)
{
   if (rows == 0 || cols == 0) {
      *out_size = 0;
      return true;
   }

   const size_t elem_size = anv_cvec_component_size(type);
   if (anv_cvec_layout_is_tiled(layout, type)) {
      uint64_t size;
      if (!intel_cvec_matrix_size(rows, cols, elem_size, &size) ||
          size > SIZE_MAX)
         return false;
      *out_size = size;
      return true;
   }

   if (layout == VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_INFERENCING_OPTIMAL_NV ||
       layout == VK_COOPERATIVE_VECTOR_MATRIX_LAYOUT_TRAINING_OPTIMAL_NV) {
      /* Tightly packed row-major, padded to 64 bytes.  The padding matches
       * the device address alignment required for the optimal layouts and
       * keeps consecutively allocated matrices aligned.  Only the tight
       * row-major portion is ever read or written.
       */
      size_t row_bytes, raw_bytes, aligned_bytes;
      if (__builtin_mul_overflow((size_t)cols, elem_size, &row_bytes) ||
          __builtin_mul_overflow((size_t)rows, row_bytes, &raw_bytes) ||
          __builtin_add_overflow(raw_bytes, (size_t)63, &aligned_bytes))
         return false;
      *out_size = aligned_bytes & ~(size_t)63;
      return true;
   }

   const size_t major = anv_cvec_layout_is_row_major(layout) ? rows : cols;
   const size_t minor = anv_cvec_layout_is_row_major(layout) ? cols : rows;
   size_t major_bytes, minor_bytes, total_bytes;
   if (__builtin_mul_overflow(stride, major - 1, &major_bytes) ||
       __builtin_mul_overflow(minor, elem_size, &minor_bytes) ||
       __builtin_add_overflow(major_bytes, minor_bytes, &total_bytes))
      return false;

   *out_size = total_bytes;
   return true;
}

static size_t
anv_cvec_elem_offset(VkCooperativeVectorMatrixLayoutNV layout, size_t stride,
                     uint32_t row, uint32_t col, uint32_t cols,
                     VkComponentTypeKHR type)
{
   const size_t elem_size = anv_cvec_component_size(type);
   if (anv_cvec_layout_is_tiled(layout, type))
      return intel_cvec_element_offset(row, col, cols, elem_size);
   if (anv_cvec_layout_is_row_major(layout))
      return row * stride + col * elem_size;
   else
      return col * stride + row * elem_size;
}

/* Convert a single element value.  Per the Vulkan spec only conversions
 * between FLOAT32/FLOAT16 and lower-precision floating-point types are
 * supported (otherwise the types must match and this is not called);
 * float-to-float conversions use round-to-nearest-even.
 */
static void
anv_cvec_convert_elem(VkComponentTypeKHR dst_type, void *dst,
                      VkComponentTypeKHR src_type, const void *src)
{
   float value;

   switch (src_type) {
   case VK_COMPONENT_TYPE_FLOAT32_KHR:
      memcpy(&value, src, sizeof(float));
      break;
   case VK_COMPONENT_TYPE_FLOAT16_KHR: {
      uint16_t half;
      memcpy(&half, src, sizeof(half));
      value = _mesa_half_to_float(half);
      break;
   }
   case VK_COMPONENT_TYPE_FLOAT_E4M3_NV:
      value = _mesa_e4m3fn_to_float(*(const uint8_t *)src);
      break;
   case VK_COMPONENT_TYPE_FLOAT_E5M2_NV:
      value = _mesa_e5m2_to_float(*(const uint8_t *)src);
      break;
   default:
      UNREACHABLE("invalid cooperative vector conversion source type");
   }

   switch (dst_type) {
   case VK_COMPONENT_TYPE_FLOAT32_KHR:
      memcpy(dst, &value, sizeof(float));
      break;
   case VK_COMPONENT_TYPE_FLOAT16_KHR: {
      uint16_t half = _mesa_float_to_half(value);
      memcpy(dst, &half, sizeof(half));
      break;
   }
   case VK_COMPONENT_TYPE_FLOAT_E4M3_NV:
      *(uint8_t *)dst = _mesa_float_to_e4m3fn(value);
      break;
   case VK_COMPONENT_TYPE_FLOAT_E5M2_NV:
      *(uint8_t *)dst = _mesa_float_to_e5m2(value);
      break;
   default:
      UNREACHABLE("invalid cooperative vector conversion destination type");
   }
}

/* Helpers shared with the device-side implementation of
 * vkCmdConvertCooperativeVectorMatrixNV (see genX_cmd_compute.c and
 * cooperative_vector.cl).
 */

static uint32_t
anv_cvec_convert_type(VkComponentTypeKHR type)
{
   switch (type) {
   case VK_COMPONENT_TYPE_FLOAT16_KHR:    return ANV_CVEC_TYPE_FLOAT16;
   case VK_COMPONENT_TYPE_FLOAT32_KHR:    return ANV_CVEC_TYPE_FLOAT32;
   case VK_COMPONENT_TYPE_FLOAT_E4M3_NV:  return ANV_CVEC_TYPE_FLOAT_E4M3;
   case VK_COMPONENT_TYPE_FLOAT_E5M2_NV:  return ANV_CVEC_TYPE_FLOAT_E5M2;
   case VK_COMPONENT_TYPE_SINT8_KHR:      return ANV_CVEC_TYPE_SINT8;
   case VK_COMPONENT_TYPE_SINT32_KHR:     return ANV_CVEC_TYPE_SINT32;
   default:
      UNREACHABLE("invalid cooperative vector component type");
   }
}

bool
anv_cvec_prepare_convert(const VkConvertCooperativeVectorMatrixInfoNV *info,
                         struct anv_cvec_convert_params *params,
                         uint64_t *elem_count)
{
   const size_t src_elem_size = anv_cvec_component_size(info->srcComponentType);
   const size_t dst_elem_size = anv_cvec_component_size(info->dstComponentType);
   const uint64_t src_stride =
      anv_cvec_layout_stride(info->srcLayout, info->srcStride,
                             info->numColumns, src_elem_size);
   const uint64_t dst_stride =
      anv_cvec_layout_stride(info->dstLayout, info->dstStride,
                             info->numColumns, dst_elem_size);

   uint32_t flags =
      (anv_cvec_convert_type(info->srcComponentType) <<
       ANV_CVEC_CONVERT_SRC_TYPE_SHIFT) |
      (anv_cvec_convert_type(info->dstComponentType) <<
       ANV_CVEC_CONVERT_DST_TYPE_SHIFT);
   if (anv_cvec_layout_is_tiled(info->srcLayout, info->srcComponentType))
      flags |= ANV_CVEC_CONVERT_SRC_TILED;
   else if (anv_cvec_layout_is_row_major(info->srcLayout))
      flags |= ANV_CVEC_CONVERT_SRC_ROW_MAJOR;
   if (anv_cvec_layout_is_tiled(info->dstLayout, info->dstComponentType))
      flags |= ANV_CVEC_CONVERT_DST_TILED;
   else if (anv_cvec_layout_is_row_major(info->dstLayout))
      flags |= ANV_CVEC_CONVERT_DST_ROW_MAJOR;

   *params = (struct anv_cvec_convert_params) {
      .rows       = info->numRows,
      .cols       = info->numColumns,
      .src_stride = src_stride,
      .dst_stride = dst_stride,
      .flags      = flags,
      .src_addr   = info->srcData.deviceAddress,
      .dst_addr   = info->dstData.deviceAddress,
   };

   if (flags & ANV_CVEC_CONVERT_DST_TILED) {
      uint64_t size;
      if (!intel_cvec_matrix_size(info->numRows, info->numColumns,
                                  dst_elem_size, &size))
         return false;
      *elem_count = size / dst_elem_size;
   } else {
      *elem_count = (uint64_t)info->numRows * info->numColumns;
   }
   return true;
}

VkResult anv_ConvertCooperativeVectorMatrixNV(
    VkDevice                                    _device,
    const VkConvertCooperativeVectorMatrixInfoNV* pInfo)
{
   const size_t src_elem_size = anv_cvec_component_size(pInfo->srcComponentType);
   const size_t dst_elem_size = anv_cvec_component_size(pInfo->dstComponentType);
   const uint32_t rows = pInfo->numRows;
   const uint32_t cols = pInfo->numColumns;

   size_t dst_size;
   if (!anv_cvec_matrix_size(pInfo->dstLayout, pInfo->dstStride,
                             rows, cols, pInfo->dstComponentType, &dst_size))
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   /* Size query. */
   if (pInfo->dstData.hostAddress == NULL) {
      *pInfo->pDstSize = dst_size;
      return VK_SUCCESS;
   }

   if (*pInfo->pDstSize < dst_size)
      return VK_INCOMPLETE;

   *pInfo->pDstSize = dst_size;

   const size_t src_stride =
      anv_cvec_layout_stride(pInfo->srcLayout, pInfo->srcStride,
                             cols, src_elem_size);
   const size_t dst_stride =
      anv_cvec_layout_stride(pInfo->dstLayout, pInfo->dstStride,
                             cols, dst_elem_size);

   const char *src = pInfo->srcData.hostAddress;
   char *dst = pInfo->dstData.hostAddress;

   if (anv_cvec_layout_is_tiled(pInfo->dstLayout, pInfo->dstComponentType))
      memset(dst, 0, dst_size);

   for (uint32_t r = 0; r < rows; r++) {
      for (uint32_t c = 0; c < cols; c++) {
         char *d = dst +
            anv_cvec_elem_offset(pInfo->dstLayout, dst_stride, r, c, cols,
                                 pInfo->dstComponentType);
         const char *s = src +
            anv_cvec_elem_offset(pInfo->srcLayout, src_stride, r, c, cols,
                                 pInfo->srcComponentType);

         if (pInfo->srcComponentType == pInfo->dstComponentType)
            memcpy(d, s, src_elem_size);
         else
            anv_cvec_convert_elem(pInfo->dstComponentType, d,
                                  pInfo->srcComponentType, s);
      }
   }

   return VK_SUCCESS;
}
