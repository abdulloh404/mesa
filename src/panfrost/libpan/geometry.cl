/*
 * Copyright 2025 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "poly/cl/restart.h"
#include "poly/geometry.h"

#if PAN_ARCH >= 10
static bool
panlib_get_draws(global uint32_t **out_draw,
                 uint32_t out_draw_stride_dw,
                 constant uint **in_draw,
                 uint32_t in_draw_stride_dw,
                 constant uint *in_draw_count,
                 enum mesa_prim mode)
{
   uint per_prim = mesa_vertices_per_prim(mode);

   *in_draw += cl_group_id.x * in_draw_stride_dw;
   *out_draw += cl_group_id.x * out_draw_stride_dw;

   bool skip_draw = in_draw_count && cl_group_id.x >= *in_draw_count;

   /* If we don't have enough vertices/indices for a complete prim, skip */
   if (in_draw[0] < per_prim)
      skip_draw = true;

   if (skip_draw) {
      if (cl_local_id.x == 0) {
         for (uint i = 0; i < out_draw_stride_dw; i++)
            out_draw[i] = 0;
      }
      return false;
   } else {
      return true;
   }
}

KERNEL(1)
panlib_adjust_draws_for_line_strip_with_adjacency(global uint32_t *out_draw,
                                                  uint32_t out_draw_stride_dw,
                                                  constant uint *in_draw,
                                                  uint32_t in_draw_stride_dw,
                                                  constant uint *in_draw_count)
{
   if (!panlib_get_draws(&out_draw, out_draw_stride_dw,
                         &in_draw, in_draw_stride_dw, in_draw_count,
                         MESA_PRIM_LINE_STRIP_ADJACENCY))
      return;

   out_draw[0] = in_draw[0] - 2;
   out_draw[1] = in_draw[1];
   /* firstVertex and firstInstance are at draw[2] */
   out_draw[2] = in_draw[2] + 1;
   for (uint i = 3; i < out_draw_stride_dw; i++)
      out_draw[i] = in_draw[i];
}

KERNEL(16)
panlib_unroll_adjacency(global uint32_t *out_draw,
                        global struct poly_heap *heap,
                        constant uint *in_draw,
                        uint32_t in_draw_stride_dw,
                        constant uint *in_draw_count,
                        uint32_t index_size_log2,
                        uint32_t flatshade_first,
                        uint mode__11)
{
   const uint index_size_B = 1 << index_size_log2;
   const enum mesa_prim mode = poly_uncompact_prim(mode__11);

   if (!panlib_get_draws(&out_draw, 5, &in_draw, in_draw_stride_dw,
                         in_draw_count, mode))
      return;

   poly_unroll_adjacency(out_draw, heap, in_draw, index_size_B,
                         flatshade_first, mode, NULL);
}

KERNEL(16)
panlib_unroll_restart(global uint32_t *out_draw,
                      global struct poly_heap *heap,
                      constant uint *in_draw,
                      uint32_t in_draw_stride_dw,
                      constant uint *in_draw_count,
                      uint64_t index_buffer,
                      uint32_t index_buffer_range_el,
                      uint32_t index_size_log2,
                      uint32_t restart_index,
                      uint32_t flatshade_first,
                      uint mode__11,
                      uint reduce__2)
{
   const uint32_t index_size_B = 1 << index_size_log2;
   const enum mesa_prim mode = poly_uncompact_prim(mode__11);

   if (!panlib_get_draws(&out_draw, 5, &in_draw, in_draw_stride_dw,
                         in_draw_count, mode))
      return;

   poly_unroll_restart(out_draw, heap, in_draw, index_buffer,
                       index_buffer_range_el, index_size_B, restart_index,
                       flatshade_first, mode, reduce__2, NULL);
}

KERNEL(1)
panlib_print_indexed_draw(constant uint *draw,
                          uint32_t draw_stride_dw,
                          uint32_t max_draws,
                          constant uint *draw_count,
                          uint64_t index_buffer,
                          uint32_t index_buffer_range_el,
                          uint32_t index_size_log2,
                          uint32_t restart_index)
{
   const uint32_t draws = draw_count ? *draw_count : max_draws;
   uint32_t index_size_B = 1 << index_size_log2;

   for (uint32_t d = 0; d < draws; d++) {
      const uint32_t index_count = draw[0];
      const uint32_t first_index = draw[2];

      uintptr_t in_ptr = (uintptr_t)(poly_index_buffer(
         index_buffer, index_buffer_range_el, first_index, index_size_B));

      printf("draw[%d] = VkDrawIndexedIndirectCommand {\n", d);
      printf("    indexCount     = %d,\n", index_count);
      printf("    instanceCount  = %d,\n", draw[1]);
      printf("    firstIndex     = %d,\n", first_index);
      printf("    vertexOffset   = %d,\n", draw[3]);
      printf("    firstInstance  = %d,\n", draw[4]);
      printf("};\n\nIndex buffer (first = 0x%lx):\n", in_ptr);

      for (uint32_t i = 0; i < index_count; i++) {
         const uint32_t idx = poly_load_index(in_ptr, index_buffer_range_el,
                                              i, index_size_B);
         if (idx == restart_index)
            printf("    [%d]: restart\n", i);
         else
            printf("    [%d]: %d\n", i, idx);
      }

      draw += draw_stride_dw;
   }
}

KERNEL(1)
panlib_gs_setup_indirect(global struct poly_vertex_params *vp /* output */,
                         global struct poly_geometry_params *gp /* output */,
                         global struct poly_heap *heap,
                         uint64_t index_buffer,
                         uint32_t index_size_B /* 0 if no index bffer */,
                         uint32_t index_buffer_range_el,
                         constant uint *draw,
                         uint64_t vs_outputs /* Vertex (TES) output mask */,
                         uint prim /* Input primitive type, mesa_prim */,
                         uint is_prefix_summing,
                         uint max_indices,
                         uint shape /* poly_gs_shape */)
{
   poly_gs_setup_indirect(index_buffer, draw, vp, gp, heap, vs_outputs,
                          index_size_B, index_buffer_range_el, prim,
                          is_prefix_summing, max_indices, shape);
}
#endif
