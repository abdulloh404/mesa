/*
 * Copyright © 2021 Google
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "tu_device_generated_commands.h"

#include "tu_device.h"
#include "tu_cmd_buffer.h"
#include "tu_shader.h"
#include "tu_tracepoints.h"
#include "vk_common_entrypoints.h"
#include "common/freedreno_gpu_event.h"

VKAPI_ATTR VkResult VKAPI_CALL
tu_CreateIndirectCommandsLayoutEXT(VkDevice _device,
                                   const VkIndirectCommandsLayoutCreateInfoEXT *info,
                                   const VkAllocationCallbacks *alloc,
                                   VkIndirectCommandsLayoutEXT *out)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   auto *layout = static_cast<tu_indirect_command_layout *>(
      vk_indirect_command_layout_create(&device->vk, info, alloc, sizeof(struct tu_indirect_command_layout)));
   if (!layout)
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);
   VkResult result = tu_dgc_create_pipeline(device, layout);
   if (result != VK_SUCCESS) {
      vk_indirect_command_layout_destroy(&device->vk, alloc, &layout->vk);
      return result;
   }
   *out = tu_indirect_command_layout_to_handle(layout);
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
tu_DestroyIndirectCommandsLayoutEXT(VkDevice _device,
                                    VkIndirectCommandsLayoutEXT _layout,
                                    const VkAllocationCallbacks *alloc)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   VK_FROM_HANDLE(tu_indirect_command_layout, layout, _layout);
   if (layout) {
      tu_DestroyPipeline(_device, layout->pipeline, NULL);
      vk_indirect_command_layout_destroy(&device->vk, alloc, &layout->vk);
   }
}

static uint32_t
tu_dgc_chunk_count(uint32_t count, uint32_t sequences_per_ib)
{
   return MAX2(DIV_ROUND_UP(static_cast<uint64_t>(count), sequences_per_ib), 1);
}

static uint64_t
tu_dgc_chunk_buffer_offset(const struct tu_dgc_preprocess_layout *layout, unsigned chunk, tu_dgc_buffer buffer)
{
   assert(chunk < layout->chunk_count);
   assert(buffer < TU_DGC_MAX_BUFFERS);

   uint64_t sequence_offset = static_cast<uint64_t>(chunk) * layout->sequences_per_ib;
   uint64_t offset = layout->buffers[buffer] + sequence_offset * layout->strides[buffer] * sizeof(uint32_t);
   if (buffer == TU_DGC_MAIN)
      offset += static_cast<uint64_t>(chunk) * TU_DGC_TRAMPOLINE_DWORDS * sizeof(uint32_t);

   return offset;
}

/* Calculate the offsets of the buffers inside the preprocess buffer and the
 * number of MAIN chunks, see TU_DGC_MAX_IB_DWORDS.
 */
void
tu_dgc_get_preprocess_layout(uint32_t count, const uint32_t strides[TU_DGC_MAX_BUFFERS],
                             struct tu_dgc_preprocess_layout *layout)
{
   const uint32_t trampoline_bytes = TU_DGC_TRAMPOLINE_DWORDS * sizeof(uint32_t);

   for (tu_dgc_buffer b : tu_dgc_buffers)
      layout->strides[b] = strides[b];
   assert(layout->strides[TU_DGC_MAIN] > 0);

   assert(layout->strides[TU_DGC_MAIN] <= TU_DGC_MAX_IB_DWORDS - TU_DGC_TRAMPOLINE_DWORDS);
   layout->sequences_per_ib = (TU_DGC_MAX_IB_DWORDS - TU_DGC_TRAMPOLINE_DWORDS) / layout->strides[TU_DGC_MAIN];
   layout->chunk_count = tu_dgc_chunk_count(count, layout->sequences_per_ib);
   layout->buffers[TU_DGC_MAIN] = trampoline_bytes;

   uint64_t size = static_cast<uint64_t>(layout->chunk_count) * trampoline_bytes +
                   static_cast<uint64_t>(count) * layout->strides[TU_DGC_MAIN] * sizeof(uint32_t);
   for (unsigned i = 1; i < TU_DGC_MAX_BUFFERS; i++) {
      /* Some of the buffers are bound as UBOs. */
      size = align64(size, 64);
      layout->buffers[i] = size;
      size += static_cast<uint64_t>(count) * layout->strides[i] * 4;
   }

   layout->size = align64(size, 64);
}

VKAPI_ATTR void VKAPI_CALL
tu_GetGeneratedCommandsMemoryRequirementsEXT(VkDevice _device,
                                             const VkGeneratedCommandsMemoryRequirementsInfoEXT *info,
                                             VkMemoryRequirements2 *requirements)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   struct tu_dgc_preprocess_layout layout;
   VK_FROM_HANDLE(tu_indirect_command_layout, commands, info->indirectCommandsLayout);

   uint32_t strides[TU_DGC_MAX_BUFFERS];
   tu_dgc_get_buffer_strides(device->physical_device->info, &commands->vk, strides);
   tu_dgc_get_preprocess_layout(info->maxSequenceCount, strides, &layout);

   requirements->memoryRequirements = VkMemoryRequirements {
      .size = layout.size,
      .alignment = 64,
      .memoryTypeBits = (1u << device->physical_device->memory.type_count) - 1,
   };
}

static void
tu_ies_release_pipeline(struct tu_device *device, struct tu_indirect_execution_set *set, unsigned index)
{
   struct tu_pipeline *pipeline = set->pipelines[index];
   if (!pipeline)
      return;

   for (unsigned i = 0; i < ARRAY_SIZE(pipeline->shaders); i++) {
      if (pipeline->shaders[i])
         vk_pipeline_cache_object_unref(&device->vk, &pipeline->shaders[i]->base);
   }

   if (pipeline->bo.bo)
      tu_bo_finish(device, pipeline->bo.bo);

   set->pipelines[index] = NULL;
}

static void
tu_ies_set_pipeline(struct tu_device *device, struct tu_indirect_execution_set *set, unsigned index,
                    VkPipeline _pipeline)
{
   VK_FROM_HANDLE(tu_pipeline, pipeline, _pipeline);

   assert(index < set->capacity);
   tu_ies_release_pipeline(device, set, index);

   struct tu_pipeline *copy = &set->storage[index];
   *copy = *pipeline;

   /* Not owned by the copy. */
   copy->base = {};
   copy->cs = {};
   copy->executables_mem_ctx = NULL;
   copy->executables = {};

   for (unsigned i = 0; i < ARRAY_SIZE(copy->shaders); i++) {
      if (copy->shaders[i])
         vk_pipeline_cache_object_ref(&copy->shaders[i]->base);
   }
   if (copy->bo.bo)
      tu_bo_get_ref(copy->bo.bo);

   set->pipelines[index] = copy;
   set->pipeline_count = MAX2(set->pipeline_count, index + 1);
}

VKAPI_ATTR VkResult VKAPI_CALL
tu_CreateIndirectExecutionSetEXT(VkDevice _device,
                                 const VkIndirectExecutionSetCreateInfoEXT *info,
                                 const VkAllocationCallbacks *alloc,
                                 VkIndirectExecutionSetEXT *out)
{
   VK_FROM_HANDLE(tu_device, device, _device);

   if (info->type != VK_INDIRECT_EXECUTION_SET_INFO_TYPE_PIPELINES_EXT)
      return vk_error(device, VK_ERROR_FEATURE_NOT_PRESENT);

   const VkIndirectExecutionSetPipelineInfoEXT *pipeline_info = info->info.pPipelineInfo;
   VK_MULTIALLOC(ma);
   VK_MULTIALLOC_DECL_SIZE(&ma, struct tu_indirect_execution_set, set,
                           sizeof(struct tu_indirect_execution_set) +
                           pipeline_info->maxPipelineCount * sizeof(struct tu_pipeline *));
   VK_MULTIALLOC_DECL(&ma, struct tu_pipeline, storage, pipeline_info->maxPipelineCount);
   if (!vk_object_multizalloc(&device->vk, &ma, alloc, VK_OBJECT_TYPE_INDIRECT_EXECUTION_SET_EXT))
      return vk_error(device, VK_ERROR_OUT_OF_HOST_MEMORY);

   set->capacity = pipeline_info->maxPipelineCount;
   set->storage = storage;
   tu_ies_set_pipeline(device, set, 0, pipeline_info->initialPipeline);

   *out = tu_indirect_execution_set_to_handle(set);
   return VK_SUCCESS;
}

VKAPI_ATTR void VKAPI_CALL
tu_DestroyIndirectExecutionSetEXT(VkDevice _device, VkIndirectExecutionSetEXT _set, const VkAllocationCallbacks *alloc)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   VK_FROM_HANDLE(tu_indirect_execution_set, set, _set);

   if (!set)
      return;

   for (unsigned i = 0; i < set->pipeline_count; i++)
      tu_ies_release_pipeline(device, set, i);
   vk_object_free(&device->vk, alloc, set);
}

VKAPI_ATTR void VKAPI_CALL
tu_UpdateIndirectExecutionSetPipelineEXT(VkDevice _device,
                                         VkIndirectExecutionSetEXT _set,
                                         uint32_t count,
                                         const VkWriteIndirectExecutionSetPipelineEXT *writes)
{
   VK_FROM_HANDLE(tu_device, device, _device);
   VK_FROM_HANDLE(tu_indirect_execution_set, set, _set);

   for (unsigned i = 0; i < count; i++)
      tu_ies_set_pipeline(device, set, writes[i].index, writes[i].pipeline);
}

VKAPI_ATTR void VKAPI_CALL
tu_UpdateIndirectExecutionSetShaderEXT(VkDevice device,
                                       VkIndirectExecutionSetEXT set,
                                       uint32_t count,
                                       const VkWriteIndirectExecutionSetShaderEXT *writes)
{
   UNREACHABLE("Indirect shader binding is not supported");
}

struct tu_dgc_shader_state {
   const struct tu_pipeline *pipeline;
   struct tu_draw_state load_state;
   const struct tu_program_state *program;
   struct tu_shader *const *shaders;
};

static unsigned
tu_dgc_template_size(const struct tu_dgc_template *templ)
{
   return templ->cs.cur - templ->cs.start;
}

static void
tu_dgc_record_push_range(struct tu_dgc_template *templ, uint32_t *data,
                         const struct tu_push_constant_range *range, unsigned slot)
{
   if (!data)
      return;

   assert(slot < tu_dgc_const_slots);
   assert(data >= templ->cs.start && data <= templ->cs.cur);

   templ->state.push_ranges[slot] = {
      .offset_dwords = static_cast<uint32_t>(data - templ->cs.start),
      .lo_dwords = range->lo_dwords,
      .dwords = range->dwords,
   };
}

static void
tu_dgc_relocate_ubo(struct tu_dgc_template *templ, uint32_t *descriptor,
                    mesa_shader_stage stage, unsigned index)
{
   if (!descriptor)
      return;

   uint64_t address = descriptor[0] | (static_cast<uint64_t>(descriptor[1] & A6XX_UBO_1_BASE_HI__MASK) << 32);
   assert(address >= templ->iova);
   uint64_t source_bytes = address - templ->iova;
   assert(source_bytes < tu_dgc_template_size(templ) * sizeof(uint32_t));

   templ->state.ubo_addresses[stage][index] = {
      .offset_bytes = static_cast<uint32_t>(descriptor - templ->cs.start) * sizeof(uint32_t),
      .source_bytes = static_cast<uint32_t>(source_bytes),
      .high_word_bits = descriptor[1] & A6XX_UBO_1_SIZE__MASK,
   };

   descriptor[0] = 0;
   descriptor[1] &= A6XX_UBO_1_SIZE__MASK;
}

/* Emit the constants with the push constants of the state command buffer. The
 * preprocess shader uses them as a template: it makes a copy for each
 * sequence and patches in the push constants of the sequence. For that it has
 * to know where the push constants are, and which UBO addresses point back
 * into the constants and have to be relocated to the copy.
 */
template <chip CHIP>
static void
tu_dgc_emit_consts(struct tu_cmd_buffer *cmd,
                   const struct tu_dgc_shader_state *shaders,
                   const struct vk_indirect_command_layout *layout,
                   struct tu_dgc_template *templ)
{
   bool compute = layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH);
   struct tu_consts_layout consts = {};
   tu_emit_consts<CHIP>(&templ->cs, shaders->program, shaders->shaders, cmd->push_constants,
                        tu_get_descriptors_state(cmd, compute ? VK_PIPELINE_BIND_POINT_COMPUTE :
                                                                VK_PIPELINE_BIND_POINT_GRAPHICS),
                        compute, &consts);

   tu_dgc_record_push_range(templ, consts.shared.data, consts.shared.range, 0);
   for (unsigned stage = 0; stage <= MESA_SHADER_COMPUTE; stage++) {
      tu_dgc_record_push_range(templ, consts.per_stage[stage].data, consts.per_stage[stage].range, stage + 1);
      for (unsigned index = 0; index < ARRAY_SIZE(consts.ubos[stage]); index++)
         tu_dgc_relocate_ubo(templ, consts.ubos[stage][index], static_cast<mesa_shader_stage>(stage), index);
   }
}

template <chip CHIP>
static void
tu_dgc_prepare_compute_state(struct tu_device *device, struct tu_shader *shader,
                             struct tu_dgc_pipeline_state *state)
{
   const struct ir3_const_state *ir_state = shader->variant->const_state;
   const uint16_t *local = shader->variant->local_size;

   state->nd_range[0] = SP_CS_NDRANGE_0(CHIP,
      .kerneldim = 3, .localsizex = static_cast<uint32_t>(local[0] - 1),
       .localsizey = static_cast<uint32_t>(local[1] - 1), .localsizez = static_cast<uint32_t>(local[2] - 1)).value;
   if (CHIP >= A7XX)
      state->nd_range[1] = SP_CS_NDRANGE_7(CHIP,
      .localsizex = static_cast<uint32_t>(local[0] - 1), .localsizey = static_cast<uint32_t>(local[1] - 1),
       .localsizez = static_cast<uint32_t>(local[2] - 1)).value;

   state->exec_local_size = A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEX(local[0] - 1) |
                           A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEY(local[1] - 1) |
                           A5XX_CP_EXEC_CS_INDIRECT_3_LOCALSIZEZ(local[2] - 1);

   state->subgroup_size = shader->variant->info.subgroup_size;
   state->subgroup_id_shift = util_logbase2(state->subgroup_size);

   if (device->physical_device->info->props.load_shader_consts_via_preamble && ir_state->driver_params_ubo.size) {
      state->driver_params_control = CP_LOAD_STATE6_0_DST_OFF(ir_state->driver_params_ubo.idx) |
         CP_LOAD_STATE6_0_STATE_TYPE(ST6_UBO) | CP_LOAD_STATE6_0_STATE_SRC(SS6_DIRECT) |
         CP_LOAD_STATE6_0_STATE_BLOCK(tu6_stage2shadersb(MESA_SHADER_COMPUTE)) | CP_LOAD_STATE6_0_NUM_UNIT(1);
      state->driver_params_ubo_size = A6XX_UBO_1_SIZE(DIV_ROUND_UP(ir_state->driver_params_ubo.size, 4));
   } else if (!device->physical_device->info->props.load_shader_consts_via_preamble &&
              ir3_const_can_upload(&ir_state->allocs, IR3_CONST_ALLOC_DRIVER_PARAMS, shader->variant->constlen)) {
      unsigned offset = ir_state->allocs.consts[IR3_CONST_ALLOC_DRIVER_PARAMS].offset_vec4;
      unsigned count = MIN2(ir_state->num_driver_params, (shader->variant->constlen - offset) * 4);
      state->driver_params_control = CP_LOAD_STATE6_0_DST_OFF(offset) | CP_LOAD_STATE6_0_STATE_TYPE(ST6_CONSTANTS) |
         CP_LOAD_STATE6_0_STATE_SRC(SS6_INDIRECT) | CP_LOAD_STATE6_0_STATE_BLOCK(tu6_stage2shadersb(MESA_SHADER_COMPUTE)) |
         CP_LOAD_STATE6_0_NUM_UNIT(count / 4);
   }
}

static void
tu_dgc_prepare_graphics_state(struct tu_cmd_buffer *cmd, const struct tu_dgc_shader_state *shaders,
                              const struct vk_indirect_command_layout *layout, struct tu_dgc_pipeline_state *state)
{
   bool indexed = layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DRAW_INDEXED);

   state->draw_initiator = tu_draw_initiator_from_state(
      static_cast<VkPrimitiveTopology>(cmd->vk.dynamic_graphics_state.ia.primitive_topology),
      cmd->vk.dynamic_graphics_state.ts.patch_control_points, shaders->shaders,
      static_cast<a4xx_index_size>(cmd->state.index_size), indexed ? DI_SRC_SEL_DMA : DI_SRC_SEL_AUTO_INDEX);
   if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IB))
      state->draw_initiator &= ~CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__MASK;

   state->vs_params = tu_vs_params_offset(&shaders->program->link[MESA_SHADER_VERTEX]);

   /* Split draws need draw_id_offset from the driver params UBO. */
   const struct ir3_const_state *ir_state = shaders->shaders[MESA_SHADER_VERTEX]->variant->const_state;
   if (tu_dgc_splits_draws(cmd->device->physical_device->info, layout) && state->vs_params &&
       cmd->device->compiler->options.lower_draw_id && ir_state->driver_params_ubo.idx >= 0 &&
       ir_state->driver_params_ubo.size) {
      assert(cmd->device->physical_device->info->props.load_shader_consts_via_preamble);
      state->vs_params_ubo_control = CP_LOAD_STATE6_0_DST_OFF(ir_state->driver_params_ubo.idx) |
         CP_LOAD_STATE6_0_STATE_TYPE(ST6_UBO) | CP_LOAD_STATE6_0_STATE_SRC(SS6_DIRECT) |
         CP_LOAD_STATE6_0_STATE_BLOCK(SB6_VS_SHADER) | CP_LOAD_STATE6_0_NUM_UNIT(1);
      state->vs_params_ubo_size = A6XX_UBO_1_SIZE(DIV_ROUND_UP(ir_state->driver_params_ubo.size, 4));
   }
}

static void
tu_dgc_prepare_common_state(struct tu_cmd_buffer *cmd, const struct vk_indirect_command_layout *layout,
                            struct tu_dgc_state *state)
{
   state->index_address[0] = cmd->state.index_va;
   state->index_address[1] = cmd->state.index_va >> 32;
   state->max_index_count = cmd->state.max_index_count;

   if (layout->n_vb_layouts) {
      for (unsigned binding = 0; binding < cmd->device->physical_device->info->props.vs_max_inputs_count; binding++) {
         state->vertex_buffers[binding][0] = cmd->state.vb[binding].base;
         state->vertex_buffers[binding][1] = cmd->state.vb[binding].base >> 32;
         state->vertex_buffers[binding][2] = cmd->state.vb[binding].size;
         state->vertex_buffers[binding][3] = cmd->vk.dynamic_graphics_state.vi_binding_strides[binding];
      }
   }
}

struct tu_dgc_preprocess_data {
   struct tu_cs_memory pipelines;
   struct tu_cs_memory state;
   struct tu_draw_state constants;
   struct tu_descriptor_set descriptor_set;
   uint64_t sequence_count_address;
};

template <chip CHIP>
static void
tu_dgc_write_ubo(struct tu_device *device, struct tu_descriptor_set *set,
                  unsigned binding, unsigned element, uint64_t address, unsigned size_bytes)
{
   const struct tu_descriptor_set_binding_layout *binding_layout = &set->layout->binding[binding];
   assert(element < binding_layout->array_size);
   assert(size_bytes <= MAX_UNIFORM_BUFFER_RANGE);
   unsigned offset = (binding_layout->offset + element * binding_layout->size) / sizeof(uint32_t);

   const VkDescriptorAddressInfoEXT address_info = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_ADDRESS_INFO_EXT,
      .address = address,
      .range = size_bytes,
   };
   const VkDescriptorGetInfoEXT descriptor_info = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_GET_INFO_EXT,
      .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
      .data = {
         .pUniformBuffer = &address_info,
      },
   };

   tu_GetDescriptorEXT<CHIP>(tu_device_to_handle(device), &descriptor_info,
                             binding_layout->size, set->mapped_ptr + offset);
}

template <chip CHIP>
static VkResult
tu_dgc_prepare_descriptors(struct tu_cmd_buffer *cmd, VkPipelineLayout pipeline_layout,
                           struct tu_dgc_preprocess_data *preprocess)
{
   VK_FROM_HANDLE(tu_pipeline_layout, layout, pipeline_layout);

   struct tu_descriptor_set *set = &preprocess->descriptor_set;
   set->base.type = VK_OBJECT_TYPE_DESCRIPTOR_SET;
   set->layout = layout->set[0].layout;
   set->size = set->layout->size;

   struct tu_cs_memory memory;
   VkResult result = tu_cs_alloc(&cmd->sub_cs, DIV_ROUND_UP(set->size, 4 * FDL6_TEX_CONST_DWORDS),
                                 FDL6_TEX_CONST_DWORDS, &memory);
   if (result != VK_SUCCESS)
      return result;

   set->va = memory.iova;
   set->mapped_ptr = memory.map;

   tu_dgc_write_ubo<CHIP>(cmd->device, set, tu_dgc_constants_binding, 0,
                          preprocess->constants.iova, preprocess->constants.size * sizeof(uint32_t));
   tu_dgc_write_ubo<CHIP>(cmd->device, set, tu_dgc_state_binding, 0,
                          preprocess->state.iova, sizeof(struct tu_dgc_state));

   return VK_SUCCESS;
}

template <chip CHIP>
static void
tu_dgc_emit_graphics_program(struct tu_cmd_buffer *cmd, const struct tu_dgc_shader_state *shaders,
                             struct tu_cs *cs)
{
   const struct tu_program_state *program = shaders->program;
   struct tu_graphics_shader_state shader_state = {};
   VkResult result = tu_build_graphics_pipeline_state<CHIP>(cmd, shaders->pipeline, &shader_state);
   if (result != VK_SUCCESS) {
      vk_command_buffer_set_error(&cmd->vk, result);
      return;
   }

   const struct tu_pipeline *pipeline = shaders->pipeline;
   struct tu_draw_state patch_control_points =
      pipeline->set_state_mask & BITFIELD_BIT(TU_DYNAMIC_STATE_PATCH_CONTROL_POINTS) ?
      pipeline->dynamic_state[TU_DYNAMIC_STATE_PATCH_CONTROL_POINTS] :
      tu_emit_patch_control_points<CHIP>(cmd, shaders->shaders, program,
         cmd->vk.dynamic_graphics_state.ts.patch_control_points);

   struct tu_draw_state fs_params = tu_emit_fs_params(cmd, shaders->shaders[MESA_SHADER_FRAGMENT],
      &program->link[MESA_SHADER_FRAGMENT]);

   struct tu_dgc_program_group {
      unsigned id;
      struct tu_draw_state state;
   } groups[] = {
      { TU_DRAW_STATE_PROGRAM_CONFIG, program->config_state },
      { TU_DRAW_STATE_VS, program->vs_state },
      { TU_DRAW_STATE_VS_BINNING, program->vs_binning_state },
      { TU_DRAW_STATE_HS, program->hs_state },
      { TU_DRAW_STATE_DS, program->ds_state },
      { TU_DRAW_STATE_GS, program->gs_state },
      { TU_DRAW_STATE_GS_BINNING, program->gs_binning_state },
      { TU_DRAW_STATE_FS, program->fs_state },
      { TU_DRAW_STATE_VPC, program->vpc_state },
      { TU_DRAW_STATE_DESC_SETS_LOAD, shaders->load_state },
      { TU_DRAW_STATE_DYNAMIC + TU_DYNAMIC_STATE_PATCH_CONTROL_POINTS, patch_control_points },
      { TU_DRAW_STATE_DYNAMIC + TU_DYNAMIC_STATE_VERTEX_INPUT, shader_state.vertex_input },
      { TU_DRAW_STATE_DYNAMIC + TU_DYNAMIC_STATE_RAST, shader_state.rasterization },
      { TU_DRAW_STATE_FS_PARAMS, fs_params },
      { TU_DRAW_STATE_VS_PARAMS, tu_emit_generated_draw_vs_params(cmd, &program->link[MESA_SHADER_VERTEX],
                                                                  shaders->shaders[MESA_SHADER_VERTEX]) },
   };

   /* The preprocess shader copies the program into the MAIN slot of each
    * sequence, which reserves TU_DGC_PIPELINE_COMMAND_DWORDS for it. The
    * worst case is CP_SET_DRAW_STATE with all the groups and FSR,
    * GRAS_SU/RB_DEPTH_PLANE_CNTL, PC_DS_PARAM and CP_SET_MARKER.
    */
   static_assert(1 + (ARRAY_SIZE(groups) + 1) * 3 + 2 * 2 + 2 + 2 <= TU_DGC_PIPELINE_COMMAND_DWORDS);

   bool shading_rate = cmd->device->physical_device->info->props.has_attachment_shading_rate;
   tu_cs_emit_pkt7(cs, CP_SET_DRAW_STATE, (ARRAY_SIZE(groups) + shading_rate) * 3);
   for (const tu_dgc_program_group &group : groups)
      tu_cs_emit_draw_state(cs, group.id, group.state);
   if (shading_rate)
      tu_cs_emit_draw_state(cs, TU_DRAW_STATE_DYNAMIC + TU_DYNAMIC_STATE_A7XX_FRAGMENT_SHADING_RATE,
                           shader_state.fragment_shading_rate);

   tu_dgc_emit_depth_plane<CHIP>(cmd, cs, shaders->shaders[MESA_SHADER_FRAGMENT], shader_state.disable_fs);

   const struct tu_shader *tes = shaders->shaders[MESA_SHADER_TESS_EVAL];
   if (tes->variant) {
      bool upper_left = cmd->vk.dynamic_graphics_state.ts.domain_origin ==
                        VK_TESSELLATION_DOMAIN_ORIGIN_UPPER_LEFT;
      tu_cs_emit_regs(cs, PC_DS_PARAM(CHIP, .spacing = tes->tes.tess_spacing,
         .output = upper_left ? tes->tes.tess_output_upper_left : tes->tes.tess_output_lower_left));
   }

   if (FD_QUIRK(cmd->device->physical_device->info, QCTDD10497382_rt_workaround) && program->uses_ray_intersection)
      tu_set_render_mode<CHIP>(cs, { .shader_uses_rt = true });
}

template <chip CHIP>
static void
tu_dgc_emit_compute_program(struct tu_cmd_buffer *cmd, const struct tu_dgc_shader_state *shaders,
                            struct tu_cs *cs, struct tu_dgc_pipeline_state *data)
{
   struct tu_shader *shader = shaders->shaders[MESA_SHADER_COMPUTE];

   /* The worst case is two CP_INDIRECT_BUFFERs, SP_PS_INSTR_SIZE, an event
    * and CP_SET_MARKER, see tu_dgc_emit_graphics_program().
    */
   static_assert(2 * 4 + 2 + 4 + 2 <= TU_DGC_PIPELINE_COMMAND_DWORDS);

   tu_cs_emit_state_ib(cs, shader->state);
   tu_cs_emit_state_ib(cs, shaders->load_state);

   bool instrlen_workaround = shader->variant->instrlen >
      cmd->device->physical_device->info->props.instr_cache_size;
   if (instrlen_workaround) {
      tu_cs_emit_regs(cs, A6XX_SP_PS_INSTR_SIZE(shader->variant->instrlen));
      tu_emit_event_write<CHIP>(cmd, cs, FD_LABEL);
   }

   if (FD_QUIRK(cmd->device->physical_device->info, QCTDD10497382_rt_workaround) && shader->variant->info.uses_ray_intersection)
      tu_set_render_mode<CHIP>(cs, { .shader_uses_rt = true });

   struct tu_cs end_cs;
   tu_cs_init_external(&end_cs, cmd->device, data->compute_end_commands,
                       data->compute_end_commands + ARRAY_SIZE(data->compute_end_commands), 0, false);
   tu_cs_begin(&end_cs);
   tu_cs_reserve_space(&end_cs, ARRAY_SIZE(data->compute_end_commands));
   if (instrlen_workaround)
      tu_emit_event_write<CHIP>(cmd, &end_cs, FD_LABEL);
   else {
      tu_cs_emit_pkt7(&end_cs, CP_NOP, ARRAY_SIZE(data->compute_end_commands) - 1);
      tu_cs_emit(&end_cs, 0);
   }

   tu_cs_sanity_check(&end_cs);
   assert(end_cs.cur == end_cs.end);
}

template <chip CHIP>
static VkResult
tu_dgc_prepare_program(struct tu_cmd_buffer *cmd,
                        const struct tu_dgc_shader_state *shaders,
                        const struct vk_indirect_command_layout *layout,
                        struct tu_dgc_pipeline_state *data)
{
   struct tu_cs cs;
   struct tu_draw_state program = tu_cs_draw_state(&cmd->sub_cs, &cs, TU_DGC_PIPELINE_COMMAND_DWORDS);
   if (cs.status != VK_SUCCESS)
      return cs.status;

   if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH))
      tu_dgc_emit_compute_program<CHIP>(cmd, shaders, &cs, data);
   else
      tu_dgc_emit_graphics_program<CHIP>(cmd, shaders, &cs);

   tu_cs_sanity_check(&cs);
   data->program_address[0] = program.iova;
   data->program_address[1] = program.iova >> 32;
   data->program_dwords = cs.cur - cs.start;
   assert(data->program_dwords <= TU_DGC_PIPELINE_COMMAND_DWORDS);

   return cmd->vk.record_result;
}

template <chip CHIP>
static VkResult
tu_dgc_prepare_pipeline_state(struct tu_cmd_buffer *cmd, struct tu_cmd_buffer *state,
                               const struct tu_dgc_shader_state *shaders,
                               const struct vk_indirect_command_layout *layout,
                               struct tu_dgc_pipeline_state *data, struct tu_draw_state *constants_out)
{
   struct tu_dgc_template templ = {};
   struct tu_cs_memory constants;
   VkResult result = tu_cs_alloc(&cmd->sub_cs, DIV_ROUND_UP(TU_DGC_CONSTS_DWORDS, 16), 16, &constants);
   if (result != VK_SUCCESS)
      return result;

   templ.iova = constants.iova;
   tu_cs_init_external(&templ.cs, cmd->device, constants.map, constants.map + TU_DGC_CONSTS_DWORDS,
                       constants.iova, constants.writeable);
   tu_cs_begin(&templ.cs);
   tu_cs_reserve_space(&templ.cs, TU_DGC_CONSTS_DWORDS);

   for (unsigned stage = 0; stage <= MESA_SHADER_COMPUTE; stage++) {
      for (unsigned index = 0; index < ARRAY_SIZE(templ.state.ubo_addresses[stage]); index++)
         templ.state.ubo_addresses[stage][index].offset_bytes = UINT32_MAX;
   }

   tu_dgc_emit_consts<CHIP>(state, shaders, layout, &templ);
   tu_cs_sanity_check(&templ.cs);

   templ.state.const_dwords = tu_dgc_template_size(&templ);
   templ.state.const_address[0] = constants.iova;
   templ.state.const_address[1] = constants.iova >> 32;
   *constants_out = { .iova = constants.iova, .size = templ.state.const_dwords,
                     .writeable = constants.writeable };

   if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH))
      tu_dgc_prepare_compute_state<CHIP>(cmd->device, shaders->shaders[MESA_SHADER_COMPUTE], &templ.state);
   else
      tu_dgc_prepare_graphics_state(state, shaders, layout, &templ.state);

   *data = templ.state;

   if (shaders->pipeline) {
      /* Layouts with an IES are always preprocessed at execution, see
       * tu_CmdPreprocessGeneratedCommandsEXT().
       */
      assert(state == cmd);
      return tu_dgc_prepare_program<CHIP>(cmd, shaders, layout, data);
   }

   return VK_SUCCESS;
}

template <chip CHIP>
static VkResult
tu_dgc_prepare_state(struct tu_cmd_buffer *cmd, struct tu_cmd_buffer *state,
                      const VkGeneratedCommandsInfoEXT *info,
                      const struct vk_indirect_command_layout *layout,
                      struct tu_dgc_preprocess_data *preprocess)
{
   struct tu_dgc_state common = {};
   if (!(layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH)))
      tu_dgc_prepare_common_state(state, layout, &common);

   VkResult result;
   if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES)) {
      VK_FROM_HANDLE(tu_indirect_execution_set, set, info->indirectExecutionSet);
      assert(set && !layout->is_shaders);

      unsigned table_dwords = set->pipeline_count * dword_sizeof(struct tu_dgc_pipeline_state);
      result = tu_cs_alloc(&cmd->sub_cs, DIV_ROUND_UP(table_dwords, 16), 16, &preprocess->pipelines);
      if (result != VK_SUCCESS)
         return result;

      struct tu_dgc_pipeline_state *table =
         reinterpret_cast<tu_dgc_pipeline_state *>(preprocess->pipelines.map);
      memset(table, 0, set->pipeline_count * sizeof(*table));

      for (unsigned index = 0; index < set->pipeline_count; index++) {
         const struct tu_pipeline *pipeline = set->pipelines[index];
         if (!pipeline)
            continue;

         const struct tu_dgc_shader_state shaders = {
            .pipeline = pipeline,
            .load_state = pipeline->load_state,
            .program = &pipeline->program,
            .shaders = pipeline->shaders,
         };

         struct tu_draw_state constants;
         result = tu_dgc_prepare_pipeline_state<CHIP>(cmd, state, &shaders, layout, &table[index], &constants);
         if (result != VK_SUCCESS)
            return result;

         if (index == 0)
            preprocess->constants = constants;
      }
   } else {
      const struct tu_dgc_shader_state shaders = {
         .program = &state->state.program,
         .shaders = state->state.shaders,
      };
      result = tu_dgc_prepare_pipeline_state<CHIP>(cmd, state, &shaders, layout,
                                                  &common.pipeline, &preprocess->constants);
      if (result != VK_SUCCESS)
         return result;
   }

   unsigned state_dwords = dword_sizeof(struct tu_dgc_state);
   result = tu_cs_alloc(&cmd->sub_cs, DIV_ROUND_UP(state_dwords + 1, 16), 16, &preprocess->state);
   if (result != VK_SUCCESS)
      return result;

   memcpy(preprocess->state.map, &common, sizeof(common));
   preprocess->state.map[state_dwords] = info->maxSequenceCount;
   preprocess->sequence_count_address = preprocess->state.iova + sizeof(common);

   return VK_SUCCESS;
}

template <chip CHIP>
static void
tu_dgc_dispatch_preprocess(struct tu_cmd_buffer *cmd,
                           const struct vk_indirect_command_layout *layout,
                           const struct tu_dgc_preprocess_layout *memory,
                           const struct tu_dgc_preprocess_data *preprocess,
                           const VkGeneratedCommandsInfoEXT *info,
                           VkPipelineLayout pipeline_layout)
{
   struct tu_dgc_args args = {
      .sequence_count_addr = info->sequenceCountAddress ? info->sequenceCountAddress : preprocess->sequence_count_address,
      .src_indirect_addr = info->indirectAddress,
      .pipeline_states_addr = preprocess->pipelines.iova,
      .sequences_per_ib = memory->sequences_per_ib,
      .max_sequence_count = info->maxSequenceCount,
      .max_draw_count = info->maxDrawCount,
   };

   struct tu_cs *cs = cmd->state.pass ? &cmd->draw_cs : &cmd->cs;
   struct u_trace *trace = cmd->state.pass ? &cmd->rp_trace : &cmd->trace;
   trace_start_dgc_preprocess(trace, cs, cmd, info->maxSequenceCount, memory->chunk_count, layout->token_count);

   const uint32_t trampoline_bytes = TU_DGC_TRAMPOLINE_DWORDS * sizeof(uint32_t);
   for (uint32_t chunk = 0; chunk < memory->chunk_count; chunk++) {
      args.ib_sequence_offset = chunk * memory->sequences_per_ib;
      for (tu_dgc_buffer b : tu_dgc_buffers)
         args.dst_buffer_addr[b] = info->preprocessAddress + tu_dgc_chunk_buffer_offset(memory, chunk, b);
      args.trampoline_addr = args.dst_buffer_addr[TU_DGC_MAIN] - trampoline_bytes;

      vk_common_CmdPushConstants(tu_cmd_buffer_to_handle(cmd), pipeline_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0,
                                 sizeof(args), &args);

      uint32_t sequences = MIN2(info->maxSequenceCount - args.ib_sequence_offset, memory->sequences_per_ib);
      tu_CmdDispatchBase<CHIP>(tu_cmd_buffer_to_handle(cmd), 0, 0, 0, MAX2(DIV_ROUND_UP(sequences, 128), 1), 1, 1);
   }

   trace_end_dgc_preprocess(trace, cs);
}

struct tu_dgc_preprocess_range {
   uint64_t start, end;
};

/* Inside a render pass preprocessing runs only once, in the binning pass or
 * in sysmem, and every tile executes the result. If a later preprocess in the
 * same render pass overwrites that memory, the tiles would execute the wrong
 * commands, so fall back to sysmem.
 */
static void
tu_dgc_track_preprocess_range(struct tu_cmd_buffer *cmd, uint64_t address, uint64_t size)
{
   if (!cmd->state.rp.has_dgc_preprocess)
      util_dynarray_clear(&cmd->dgc_preprocess_ranges);

   const struct tu_dgc_preprocess_range range = { address, address + size };
   util_dynarray_foreach (&cmd->dgc_preprocess_ranges, struct tu_dgc_preprocess_range, other) {
      if (range.start < other->end && other->start < range.end) {
         cmd->state.rp.disable_gmem = true;
         cmd->state.rp.force_render_mode_reason = "DGC preprocess buffer is reused in the render pass";
         break;
      }
   }

   util_dynarray_append(&cmd->dgc_preprocess_ranges, range);
   cmd->state.rp.has_dgc_preprocess = true;
}

template <chip CHIP>
static void
tu_dgc_preprocess(struct tu_cmd_buffer *cmd, struct tu_cmd_buffer *state, const VkGeneratedCommandsInfoEXT *info)
{
   VK_FROM_HANDLE(tu_indirect_command_layout, layout, info->indirectCommandsLayout);

   struct tu_dgc_preprocess_layout memory;
   uint32_t strides[TU_DGC_MAX_BUFFERS];
   tu_dgc_get_buffer_strides(cmd->device->physical_device->info, &layout->vk, strides);
   tu_dgc_get_preprocess_layout(info->maxSequenceCount, strides, &memory);

   struct tu_dgc_preprocess_data preprocess = {};
   VkResult result = tu_dgc_prepare_state<CHIP>(cmd, state, info, &layout->vk, &preprocess);
   if (result != VK_SUCCESS) {
      vk_command_buffer_set_error(&cmd->vk, result);
      return;
   }

   VkPipeline pipeline = layout->pipeline;
   VkPipelineLayout pipeline_layout = layout->pipeline_layout;
   result = tu_dgc_prepare_descriptors<CHIP>(cmd, pipeline_layout, &preprocess);
   if (result != VK_SUCCESS) {
      vk_command_buffer_set_error(&cmd->vk, result);
      return;
   }

   VK_FROM_HANDLE(tu_pipeline, meta_pipeline, pipeline);
   struct tu_shader *old_compute = cmd->state.shaders[MESA_SHADER_COMPUTE];
   struct tu_draw_state old_compute_load_state = cmd->state.compute_load_state;
   struct tu_descriptor_state old_descriptors = cmd->descriptors[VK_PIPELINE_BIND_POINT_COMPUTE];

   uint32_t old_push_constants[MAX_PUSH_CONSTANTS_SIZE / 4];
   memcpy(old_push_constants, cmd->push_constants, sizeof(old_push_constants));

   struct tu_cs *cs = cmd->state.pass ? &cmd->draw_cs : &cmd->cs;
   if (cmd->state.pass) {
      tu_dgc_track_preprocess_range(cmd, info->preprocessAddress, memory.size);
      /* Pending flushes are for the draws, which run in every tile, so they
       * can't be inside the conditional block.
       */
      tu_emit_cache_flush_renderpass<CHIP>(cmd);
      tu_cond_exec_start(cs, CP_COND_REG_EXEC_0_MODE(RENDER_MODE) |
                             CP_COND_REG_EXEC_0_BINNING | CP_COND_REG_EXEC_0_SYSMEM);
      tu_disable_draw_states(cmd, cs);
   }

   if (cmd->state.predication_active) {
      tu_cs_emit_pkt7(cs, CP_DRAW_PRED_ENABLE_LOCAL, 1);
      tu_cs_emit(cs, 0);
   }

   cmd->state.shaders[MESA_SHADER_COMPUTE] = meta_pipeline->shaders[MESA_SHADER_COMPUTE];
   cmd->state.compute_load_state = meta_pipeline->load_state;
   tu_cs_emit_state_ib(cs, meta_pipeline->shaders[MESA_SHADER_COMPUTE]->state);

   cmd->descriptors[VK_PIPELINE_BIND_POINT_COMPUTE] = {};
   const VkDescriptorSet descriptor_set = tu_descriptor_set_to_handle(&preprocess.descriptor_set);
   vk_common_CmdBindDescriptorSets(tu_cmd_buffer_to_handle(cmd), VK_PIPELINE_BIND_POINT_COMPUTE,
                                   pipeline_layout, 0, 1, &descriptor_set, 0, NULL);

   tu_dgc_dispatch_preprocess<CHIP>(cmd, &layout->vk, &memory, &preprocess, info, pipeline_layout);

   if (cmd->state.predication_active) {
      tu_cs_emit_pkt7(cs, CP_DRAW_PRED_ENABLE_LOCAL, 1);
      tu_cs_emit(cs, 1);
   }

   cmd->state.shaders[MESA_SHADER_COMPUTE] = old_compute;
   cmd->state.compute_load_state = old_compute_load_state;
   cmd->descriptors[VK_PIPELINE_BIND_POINT_COMPUTE] = old_descriptors;
   if (old_compute)
      tu_cs_emit_state_ib(cs, old_compute->state);

   memcpy(cmd->push_constants, old_push_constants, sizeof(old_push_constants));
   cmd->state.dirty |= TU_CMD_DIRTY_SHADER_CONSTS | TU_CMD_DIRTY_COMPUTE_DESC_SETS | TU_CMD_DIRTY_DRAW_STATE;

   struct tu_cache_state *cache = cmd->state.pass ? &cmd->state.renderpass_cache : &cmd->state.cache;
   tu_flush_for_access<CHIP>(cache, TU_ACCESS_UCHE_WRITE,
                             static_cast<tu_cmd_access_mask>(TU_ACCESS_UCHE_READ | TU_ACCESS_SYSMEM_READ));
   cache->flush_bits |= TU_CMD_FLAG_WAIT_FOR_IDLE | TU_CMD_FLAG_WAIT_FOR_ME;

   if (cmd->state.pass) {
      /* Preprocessing doesn't run in the GMEM tiles, no need to wait there.
       */
      tu_emit_cache_flush_renderpass<CHIP>(cmd);
      tu_cond_exec_end(cs);
   }
}

template <chip CHIP>
VKAPI_ATTR void VKAPI_CALL
tu_CmdPreprocessGeneratedCommandsEXT(VkCommandBuffer commandBuffer,
                                     const VkGeneratedCommandsInfoEXT *info,
                                     VkCommandBuffer stateCommandBuffer)
{
   VK_FROM_HANDLE(tu_cmd_buffer, cmd, commandBuffer);
   VK_FROM_HANDLE(tu_cmd_buffer, state, stateCommandBuffer);
   VK_FROM_HANDLE(tu_indirect_command_layout, layout, info->indirectCommandsLayout);

   /* With an IES we emit commands for each pipeline in the set. They live in
    * sub_cs of this command buffer and depend on state that may be different
    * at execution (render pass, active queries), so preprocess at execution
    * instead.
    */
   if (layout->vk.dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES))
      return;

   tu_dgc_preprocess<CHIP>(cmd, state, info);
}
TU_GENX(tu_CmdPreprocessGeneratedCommandsEXT);

template <chip CHIP>
VKAPI_ATTR void VKAPI_CALL
tu_CmdExecuteGeneratedCommandsEXT(VkCommandBuffer commandBuffer,
                                  VkBool32 isPreprocessed,
                                  const VkGeneratedCommandsInfoEXT *info)
{
   VK_FROM_HANDLE(tu_cmd_buffer, cmd, commandBuffer);
   VK_FROM_HANDLE(tu_indirect_command_layout, layout, info->indirectCommandsLayout);

   bool compute = layout->vk.dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH);
   bool indexed = layout->vk.dgc_info & BITFIELD_BIT(MESA_VK_DGC_DRAW_INDEXED);
   bool bind_pipeline = layout->vk.dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES);

   /* See tu_CmdPreprocessGeneratedCommandsEXT() for IES. */
   if (!isPreprocessed || bind_pipeline)
      tu_dgc_preprocess<CHIP>(cmd, cmd, info);

   if (vk_command_buffer_has_error(&cmd->vk))
      return;

   struct tu_cs *cs = compute ? &cmd->cs : &cmd->draw_cs;

   /* See emit_instrlen_workaround in `tu_dispatch` */
   bool emit_instrlen_workaround = false;
   if (compute) {
      struct tu_shader *shader = cmd->state.shaders[MESA_SHADER_COMPUTE];
      emit_instrlen_workaround = !bind_pipeline && shader->variant->instrlen > cmd->device->physical_device->info->props.instr_cache_size;

      if (!bind_pipeline)
         tu_cs_emit_state_ib(cs, shader->state);

      if (cmd->state.dirty & TU_CMD_DIRTY_COMPUTE_DESC_SETS) {
         tu6_emit_descriptor_sets<CHIP>(cmd, VK_PIPELINE_BIND_POINT_COMPUTE);
         if (!bind_pipeline)
            tu_cs_emit_state_ib(cs, cmd->state.compute_load_state);
      }
      cmd->state.dirty &= ~TU_CMD_DIRTY_COMPUTE_DESC_SETS;

      tu_set_render_mode<CHIP>(cs, { RM6_COMPUTE });

      if (emit_instrlen_workaround) {
         tu_cs_emit_regs(cs, A6XX_SP_PS_INSTR_SIZE(shader->variant->instrlen));
         tu_emit_event_write<CHIP>(cmd, cs, FD_LABEL);
      }

      if (!bind_pipeline && FD_QUIRK(cmd->device->physical_device->info, QCTDD10497382_rt_workaround) && shader->variant->info.uses_ray_intersection)
         tu_set_render_mode<CHIP>(cs, { .shader_uses_rt = true });

      tu_emit_cache_flush<CHIP>(cmd);
   } else {
      if (cmd->state.prim_counters_running || cmd->inherited_pipeline_statistics) {
         cmd->state.rp.disable_gmem = true;
         cmd->state.rp.force_render_mode_reason = "DGC primitive counters";
      }

      if (bind_pipeline) {
         cmd->state.dgc_ies = tu_indirect_execution_set_from_handle(info->indirectExecutionSet);
         cmd->state.dirty |= TU_CMD_DIRTY_LRZ;
      }

      tu_prepare_generated_draw<CHIP>(cmd, indexed);

      if (layout->vk.n_vb_layouts) {
         tu_cs_emit_pkt7(cs, CP_SET_DRAW_STATE, 3);
         tu_cs_emit(cs, CP_SET_DRAW_STATE__0_DISABLE |
                           CP_SET_DRAW_STATE__0_GROUP_ID(TU_DRAW_STATE_DYNAMIC + TU_DYNAMIC_STATE_VB_STRIDE));
         tu_cs_emit_qw(cs, 0);
      }

      tu_emit_cache_flush_renderpass<CHIP>(cmd);
   }

   struct u_trace *trace = compute ? &cmd->trace : &cmd->rp_trace;
   trace_start_dgc_execute(trace, cs, cmd, compute, indexed, isPreprocessed != VK_FALSE, info->maxSequenceCount);

   tu_cs_emit_pkt7(cs, CP_NOP, 0);
   /* Call the trampoline buffer. */
   tu_cs_emit_pkt7(cs, CP_INDIRECT_BUFFER, 3);
   tu_cs_emit_qw(cs, info->preprocessAddress);
   tu_cs_emit(cs, TU_DGC_TRAMPOLINE_DWORDS);

   /* Due to IB prefetching, if another CP_INDIRECT_BUFFER immediately follows
    * the one above, the SQE starts prefetching it before reaching the
    * CP_INDIRECT_BUFFER_CHAIN in the trampoline and the commands are fetched
    * out of order. The next command may well start with an IB, so stop the
    * prefetch with a NOP.
    */
   tu_cs_emit_pkt7(cs, CP_NOP, 0);
   trace_end_dgc_execute(trace, cs);

   if (emit_instrlen_workaround)
      tu_emit_event_write<CHIP>(cmd, cs, FD_LABEL);

   if (!compute)
      trace_end_draw(&cmd->rp_trace, cs);

   cmd->state.dgc_ies = NULL;
   if (bind_pipeline)
      cmd->state.dirty |= TU_CMD_DIRTY_LRZ | TU_CMD_DIRTY_COMPUTE_DESC_SETS;
   cmd->state.dirty |= TU_CMD_DIRTY_SHADER_CONSTS | TU_CMD_DIRTY_VERTEX_BUFFERS | TU_CMD_DIRTY_DRAW_STATE;
}
TU_GENX(tu_CmdExecuteGeneratedCommandsEXT);
