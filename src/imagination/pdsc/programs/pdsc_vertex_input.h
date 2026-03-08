/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PDSC_VERTEX_INPUT_H
#define PDSC_VERTEX_INPUT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct _pdsc_program pdsc_program;
enum pdsc_feature;

pdsc_program *pdsc_vertex_input_gen(void *mem_ctx, enum pdsc_feature features);

struct pdsc_vertex_input_arguments {
   uint32_t vertex_id_start;
   uint32_t vertex_id_count;
   uint32_t instance_id_start;
   uint32_t instance_id_count;
   uint32_t base_vertex_start;
   uint32_t base_vertex_count;
   uint32_t base_instance_start;
   uint32_t base_instance_count;
   uint32_t draw_id_start;
   uint32_t draw_id_count;
   uint32_t view_index_start;
   uint32_t view_index_count;

   bool draw_indirect;
   uint32_t base_vertex;
   uint32_t base_instance;
   uint64_t robustness_addr;

   uint32_t attrib_count;
   struct {
      uint32_t start;
      uint32_t count;

      bool input_rate_vertex;
      uint32_t divisor;

      uint32_t format_offset;
      uint32_t stride;
      uint32_t max_index;
      uint64_t addr;
   } attrib[16];

   uint32_t temps;
   uint64_t addr;
};

void pdsc_patch_vertex_input(pdsc_program *p,
                             struct pdsc_vertex_input_arguments *args,
                             uint32_t *const_buffer);

#endif /* PDSC_VERTEX_INPUT_H */
