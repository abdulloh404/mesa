/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "radv_elf_pipeline_layout.h"

#include "ac_gpu_info.h"
#include "radv_descriptor_set.h"
#include "radv_pipeline_layout.h"
#include "radv_shader.h"
#include "radv_shader_info.h"

#include "util/bitscan.h"
#include "util/u_math.h"

#include <string.h>

static uint16_t
alloc_entries(uint16_t *next, uint16_t count)
{
   uint16_t result = *next;
   *next += count;
   return result;
}

void
radv_elf_pipeline_layout_init(const VkPipelineLayoutCreateInfo *create_info, struct radv_pipeline_layout *layout)
{
   struct radv_elf_user_data_layout *elf = &layout->elf_user_data_layout;
   uint16_t next = 0;
   memset(elf, 0xff, sizeof(*elf));
   elf->valid = true;

   /* Virtual user-data entries:
    *   [0] vertex-buffer table pointer
    *   then push-constant dwords
    *   Per set: dynamic buffer SRDs (4 dwords each), followed by a
    *   descriptor-table pointer when the set contains non-dynamic descriptors.
    */
   alloc_entries(&next, 1);

   uint32_t push_size = 0;
   for (uint32_t i = 0; i < create_info->pushConstantRangeCount; i++)
      push_size =
         MAX2(push_size, create_info->pPushConstantRanges[i].offset + create_info->pPushConstantRanges[i].size);
   elf->push_constant_base = next;
   elf->push_constant_count = align(push_size, 4) / 4;
   alloc_entries(&next, elf->push_constant_count);

   unsigned static_binding_count = 0;
   for (unsigned set = 0; set < layout->num_sets; set++) {
      const struct radv_descriptor_set_layout *set_layout = layout->set[set].layout;
      if (!set_layout)
         continue;
      if (!set_layout->elf_compatible || layout->dynamic_offset_count > MAX_DYNAMIC_BUFFERS) {
         elf->valid = false;
         return;
      }

      for (unsigned binding = 0; binding < set_layout->binding_count && binding < RADV_ELF_MAX_BINDINGS; binding++) {
         const struct radv_descriptor_set_binding_layout *b = &set_layout->binding[binding];
         if (!vk_descriptor_type_is_dynamic(b->type) && b->size) {
            if (++static_binding_count > RADV_ELF_MAX_STATIC_BINDINGS) {
               elf->valid = false;
               return;
            }
            elf->set[set].binding_offset[binding] = b->elf_offset;
            elf->set[set].binding_stride[binding] = b->elf_stride;
         }

         if (vk_descriptor_type_is_dynamic(b->type)) {
            elf->set[set].dynamic_entry[binding] = next;
            alloc_entries(&next, b->array_size * RADV_ELF_DYNAMIC_DESC_DWORDS);
         }
      }
      elf->set[set].table_size = set_layout->elf_size;

      /* Dynamic-only sets have no set-table pointer. */
      if (set_layout->elf_size)
         elf->set[set].set_ptr_entry = alloc_entries(&next, 1);
   }

   elf->total_entry_count = next;
}

struct elf_spill_node {
   uint16_t entry;
   uint8_t size;
   uint8_t kind;
   uint8_t set;
   uint8_t binding;
   uint8_t push;
   bool spilled;
};

static void
place_nodes(struct elf_spill_node *nodes, unsigned count, unsigned available, uint16_t *threshold)
{
   unsigned used = 0;
   *threshold = RADV_ELF_NO_SPILL;
   for (unsigned i = 0; i < count; i++) {
      nodes[i].spilled = used + nodes[i].size > available;
      if (nodes[i].spilled)
         *threshold = MIN2(*threshold, nodes[i].entry);
      else
         used += nodes[i].size;
   }
}

void
radv_elf_determine_spill(const struct radv_elf_user_data_layout *layout, const struct radv_shader_info *info,
                         const struct radv_shader_layout *shader_layout, uint16_t reserved_sgprs,
                         uint16_t max_user_sgprs, struct radv_elf_user_data_mapping *mapping)
{
   enum { NODE_PUSH, NODE_DYNAMIC, NODE_SET };
   struct elf_spill_node nodes[MAX_PUSH_CONSTANTS_SIZE / 4 + MAX_DYNAMIC_BUFFERS + MAX_SETS];
   unsigned count = 0;
   memset(mapping, 0, sizeof(*mapping));
   mapping->spill_threshold = RADV_ELF_NO_SPILL;
   mapping->spill_table_sgpr = -1;

   if (!layout || !layout->valid || !shader_layout)
      return;

   uint64_t push_mask = info->inline_push_constant_mask;
   u_foreach_bit64 (push, push_mask) {
      if (push >= layout->push_constant_count)
         continue;
      nodes[count++] = (struct elf_spill_node){
         .entry = layout->push_constant_base + push,
         .size = 1,
         .kind = NODE_PUSH,
         .push = push,
      };
   }

   for (unsigned set = 0; set < shader_layout->num_sets; set++) {
      if (!(info->desc_set_used_mask & BITFIELD_BIT(set)) || !shader_layout->set[set].layout)
         continue;

      const struct radv_descriptor_set_layout *set_layout = shader_layout->set[set].layout;
      for (unsigned binding = 0; binding < set_layout->binding_count && binding < RADV_ELF_MAX_BINDINGS; binding++) {
         const struct radv_descriptor_set_binding_layout *b = &set_layout->binding[binding];
         if (!vk_descriptor_type_is_dynamic(b->type) ||
             layout->set[set].dynamic_entry[binding] == RADV_ELF_USER_DATA_INVALID)
            continue;
         /* Keep spill placement simple by treating the entire dynamic binding as one node.
          * Its array elements therefore either all use user SGPRs or all use the spill table.
          */
         nodes[count++] = (struct elf_spill_node){
            .entry = layout->set[set].dynamic_entry[binding],
            .size = b->array_size * RADV_ELF_DYNAMIC_DESC_DWORDS,
            .kind = NODE_DYNAMIC,
            .set = set,
            .binding = binding,
         };
      }

      if (layout->set[set].set_ptr_entry != RADV_ELF_USER_DATA_INVALID) {
         nodes[count++] = (struct elf_spill_node){
            .entry = layout->set[set].set_ptr_entry,
            .size = 1,
            .kind = NODE_SET,
            .set = set,
         };
      }
   }

   unsigned available = reserved_sgprs < max_user_sgprs ? max_user_sgprs - reserved_sgprs : 0;
   place_nodes(nodes, count, available, &mapping->spill_threshold);
   if (mapping->spill_threshold != RADV_ELF_NO_SPILL && available) {
      available--;
      place_nodes(nodes, count, available, &mapping->spill_threshold);
   }

   for (unsigned i = 0; i < count; i++) {
      if (!nodes[i].spilled)
         continue;
      switch (nodes[i].kind) {
      case NODE_PUSH:
         mapping->spilled_push_constants |= BITFIELD64_BIT(nodes[i].push);
         break;
      case NODE_DYNAMIC:
         mapping->spilled_dynamic_bindings[nodes[i].set] |= BITFIELD64_BIT(nodes[i].binding);
         break;
      case NODE_SET:
         mapping->spilled_set_ptrs |= BITFIELD_BIT(nodes[i].set);
         break;
      }
   }

   mapping->valid = true;
   mapping->user_data_limit = layout->total_entry_count;
}

bool
radv_elf_common_supported(const struct radv_compiler_info *compiler_info, const struct radv_shader_stage *stage,
                          bool is_internal)
{
   const enum amd_gfx_level gfx_level = compiler_info->ac->gfx_level;
   const struct radv_elf_user_data_layout *layout = stage->layout.elf_user_data_layout;

   /* Since ELF does not map cs_state, use ELF only when that workaround is not needed.
    */
   const bool needs_mec_workaround = stage->stage == MESA_SHADER_COMPUTE &&
                                     !compiler_info->key.enable_custom_border_on_compute_queue &&
                                     stage->info.uses_sampler;

   return compiler_info->key.use_elf && !is_internal && !compiler_info->key.use_llvm && !needs_mec_workaround &&
          gfx_level >= GFX11 && gfx_level <= GFX12 && layout && layout->valid &&
          layout->total_entry_count <= RADV_ELF_MAX_SPILL_ENTRIES && !stage->layout.independent_sets &&
          !stage->info.descriptor_heap && !stage->info.force_indirect_descriptors &&
          (!stage->info.loads_push_constants || stage->info.can_inline_all_push_constants) &&
          stage->info.type == RADV_SHADER_TYPE_DEFAULT;
}

static bool
elf_ps_needs_private_state(const struct radv_shader_info *info, const struct radv_graphics_state_key *gfx_state)
{
   return info->ps.has_epilog || (info->ps.needs_sample_positions && gfx_state->dynamic_rasterization_samples) ||
          info->ps.needs_poly_line_smooth ||
          (info->ps.reads_sample_mask_in && (info->ps.uses_sample_shading || gfx_state->ms.sample_shading_enable)) ||
          info->ps.load_rasterization_prim || info->ps.selects_frag_coord_xy_dynamically ||
          info->ps.selects_quad_pos_dynamically || info->ps.selects_sample_mask_in_dynamically ||
          info->ps.selects_front_face_dynamically;
}

static bool
elf_graphics_stage_ok(const struct radv_shader_info *info, const struct radv_graphics_state_key *gfx_state)
{
   switch (info->stage) {
   case MESA_SHADER_VERTEX:
      return info->is_ngg && !info->vs.as_ls && !info->vs.as_es && !info->vs.has_prolog && !info->vs.dynamic_inputs &&
             (!info->vs.vb_desc_usage_mask || !info->vs.use_per_attribute_vb_descs) && !info->has_ngg_culling &&
             !info->so.enabled_stream_buffers_mask && !info->merged_shader_compiled_separately &&
             !info->has_prim_query && !info->has_xfb_query && !info->vs.dynamic_num_verts_per_prim &&
             !info->force_vrs_per_vertex && !gfx_state->dynamic_provoking_vtx_mode;
   case MESA_SHADER_FRAGMENT:
      return !elf_ps_needs_private_state(info, gfx_state);
   default:
      return false;
   }
}

bool
radv_elf_graphics_pipeline_supported(const struct radv_compiler_info *compiler_info,
                                     const struct radv_shader_stage *stages, VkShaderStageFlagBits active_stages,
                                     const struct radv_graphics_state_key *gfx_state, bool is_internal)
{
   const VkShaderStageFlags unsupported = VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT |
                                          VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT | VK_SHADER_STAGE_GEOMETRY_BIT |
                                          VK_SHADER_STAGE_MESH_BIT_EXT | VK_SHADER_STAGE_TASK_BIT_EXT;

   if (active_stages & unsupported)
      return false;

   if (!(active_stages & (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)))
      return false;

   radv_foreach_stage (s, active_stages) {
      if (!radv_elf_common_supported(compiler_info, &stages[s], is_internal) ||
          !elf_graphics_stage_ok(&stages[s].info, gfx_state))
         return false;
   }

   return true;
}
