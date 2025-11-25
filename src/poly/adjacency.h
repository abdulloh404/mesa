/*
 * Copyright 2025 Collabora Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "prim.h"

#pragma once

static inline uint32_t
poly_reduced_index_count(enum mesa_prim mode, uint32_t vertex_count)
{
   const uint32_t prims = u_decomposed_prims_for_vertices(mode, vertex_count);
   const uint32_t per_prim = mesa_vertices_per_prim(u_reduced_prim(mode));
   return prims * per_prim;
}

static inline void
poly_write_index(void *dst, uint32_t index_size_B, uint32_t i, uint32_t idx)
{
   switch (index_size_B) {
   case 1:
      ((uint8_t *)dst)[i] = idx;
      break;
   case 2:
      ((uint16_t *)dst)[i] = idx;
      break;
   case 4:
      ((uint32_t *)dst)[i] = idx;
      break;
   default:
      UNREACHABLE("Invalid index size");
   }
}

ALWAYS_INLINE static void
poly_write_reduced_indices_2(void *dst, uint32_t index_size_B,
                             enum mesa_prim mode, bool flatshade_first,
                             uint32_t vertex_count)
{
   const uint32_t prims = u_decomposed_prims_for_vertices(mode, vertex_count);
   const uint32_t per_prim = mesa_vertices_per_prim(u_reduced_prim(mode));

   for (uint32_t prim = 0; prim < prims; prim++) {
      for (uint32_t i = 0; i < per_prim; i++) {
         uint32_t vtx = poly_map_reduced_vertex(mode, i);
         uint32_t idx = poly_vertex_id_for_topology(mode, flatshade_first,
                                                    prim, vtx, prims);
         poly_write_index(dst, index_size_B, (prim * per_prim) + i, idx);
      }
   }
}

ALWAYS_INLINE static void
poly_write_reduced_indices_1(void *dst, uint32_t index_size_B,
                             enum mesa_prim mode, bool flatshade_first,
                             uint32_t vertex_count)
{
   switch (index_size_B) {
#define REDUCED_PRIM_CASE(__size)                                             \
   case __size:                                                               \
      poly_write_reduced_indices_2(dst, __size, mode,                         \
                                   flatshade_first, vertex_count);            \
      break;

   REDUCED_PRIM_CASE(1)
   REDUCED_PRIM_CASE(2)
   REDUCED_PRIM_CASE(4)

#undef REDUCED_PRIM_CASE
   default:
      UNREACHABLE("Invalid index size");
   }
}

static inline void
poly_write_reduced_indices(void *dst, uint32_t index_size_B,
                           enum mesa_prim mode, bool flatshade_first,
                           uint32_t vertex_count)
{
   switch (mode) {
#define REDUCED_PRIM_CASE(__mode)                                             \
   case __mode:                                                               \
      poly_write_reduced_indices_1(dst, index_size_B, __mode,                 \
                                   flatshade_first, vertex_count);            \
      break;

   REDUCED_PRIM_CASE(MESA_PRIM_LINES_ADJACENCY)
   REDUCED_PRIM_CASE(MESA_PRIM_LINE_STRIP_ADJACENCY)
   REDUCED_PRIM_CASE(MESA_PRIM_TRIANGLES_ADJACENCY)
   REDUCED_PRIM_CASE(MESA_PRIM_TRIANGLE_STRIP_ADJACENCY)

#undef REDUCED_PRIM_CASE
   default:
      UNREACHABLE("Not a mode with adjacency");
   }
}
