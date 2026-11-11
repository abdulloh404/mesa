/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * Copyright © 2026 Valve Corporation
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef TU_DEVICE_GENERATED_COMMANDS_H
#define TU_DEVICE_GENERATED_COMMANDS_H

#include "tu_common.h"

#include "tu_cs.h"
#include "ir3/ir3_shader.h"
#include "tu_descriptor_set.h"
extern "C" {
#include "vk_device_generated_commands.h"
}

/* The preprocess buffer is split into four buffers, each with a fixed-size
 * slot per sequence. A buffer that the layout doesn't use has a zero-sized
 * slot.
 */
enum tu_dgc_buffer : uint32_t {
   /* Packets of each sequence, called through the trampoline. */
   TU_DGC_MAIN = 0,
   /* Per-sequence copy of the constants draw state. */
   TU_DGC_CONSTS = 1,
   /* Vertex buffer draw state, only with vertex buffer tokens. */
   TU_DGC_VB = 2,
   /* Dispatches: compute driver params, which CP_EXEC_CS_INDIRECT also reads
    * the workgroup counts from. Split draws: VS driver params of each packet.
    */
   TU_DGC_PARAMS = 3,
   TU_DGC_MAX_BUFFERS,
};

/* Slot sizes in dwords. */
#define TU_DGC_MAIN_DWORDS 64
#define TU_DGC_PIPELINE_COMMAND_DWORDS 64
#define TU_DGC_PIPELINE_MAIN_DWORDS (TU_DGC_MAIN_DWORDS + TU_DGC_PIPELINE_COMMAND_DWORDS)
#define TU_DGC_CONSTS_DWORDS 640
#define TU_DGC_VB_DWORDS 192
#define TU_DGC_PARAMS_DWORDS 16

/* On A8XX a single CP_DRAW_INDIRECT_MULTI can fetch at most ~4MB of draw
 * records, see tu_indirect_draw_max_count(), so the preprocess shader splits
 * a draw count token into up to TU_DGC_DRAW_SPLIT_PACKETS packets.
 *
 * Each packet needs its own VS driver params with the draw_id_offset of its
 * first draw. They live in the PARAMS slot, TU_DGC_DRAW_SPLIT_PARAMS_DWORDS
 * per packet: a CP_LOAD_STATE6 of the driver params UBO followed by the
 * params at TU_DGC_DRAW_SPLIT_PARAMS_OFFSET.
 */
#define TU_DGC_DRAW_SPLIT_PACKETS 4
#define TU_DGC_DRAW_SPLIT_PARAMS_DWORDS 16
#define TU_DGC_DRAW_SPLIT_PARAMS_OFFSET 8
#define TU_DGC_DRAW_SPLIT_UBO_LOAD_DWORDS 6
/* CP_SET_DRAW_STATE for the params and an indexed CP_DRAW_INDIRECT_MULTI. */
#define TU_DGC_DRAW_SPLIT_PACKET_MAIN_DWORDS (4 + 12)
/* TU_DGC_MAIN_DWORDS already has space for one CP_DRAW_INDIRECT_MULTI. */
#define TU_DGC_DRAW_SPLIT_MAIN_DWORDS (TU_DGC_DRAW_SPLIT_PACKETS * TU_DGC_DRAW_SPLIT_PACKET_MAIN_DWORDS - 12)

#define TU_DGC_MAX_TOKENS 128

/* MAIN is called with CP_INDIRECT_BUFFER, so it runs at IB2 for dispatches
 * and at IB3 for draws. Since the size of an IB is limited, MAIN is split
 * into chunks chained by trampolines:
 *
 *    TRAMPOLINE_0 -> CP_INDIRECT_BUFFER_CHAIN to chunk 0
 *    chunk 0: SEQUENCE_0 ... SEQUENCE_N, TRAMPOLINE_1 -> chain to chunk 1
 *    ...
 *
 * The cmdstream calls the first trampoline, the following ones sit at the end
 * of the previous chunk.
 */
/* TODO make this a common define and use in tu_cs */
#define TU_DGC_MAX_IB_DWORDS 0xfffff
/* CP_INDIRECT_BUFFER_CHAIN + address + size */
#define TU_DGC_TRAMPOLINE_DWORDS 4

/* Push constants of the preprocess shader. */
struct tu_dgc_args {
   uint64_t sequence_count_addr;
   uint64_t src_indirect_addr;
   uint64_t dst_buffer_addr[TU_DGC_MAX_BUFFERS];
   uint64_t trampoline_addr;
   uint64_t pipeline_states_addr;
   uint32_t sequences_per_ib;
   uint32_t max_sequence_count;
   uint32_t ib_sequence_offset;
   uint32_t max_draw_count;
};

static_assert(TU_DGC_CONSTS_DWORDS >=
              (MESA_SHADER_FRAGMENT + 1) * (MAX_PUSH_CONSTANTS_SIZE / 4 + 4 + MAX_INLINE_UBOS * 8 + 4 + MAX_SETS * 2));
static_assert(sizeof(struct tu_dgc_args) <= MAX_PUSH_CONSTANTS_SIZE);
static constexpr unsigned tu_dgc_const_slots = MESA_SHADER_COMPUTE + 2;
static constexpr unsigned tu_dgc_constants_binding = 0;
static constexpr unsigned tu_dgc_state_binding = 1;
static constexpr unsigned tu_dgc_vertex_buffer_packet_headers = 2;
static_assert(TU_DGC_VB_DWORDS >=
              MAX_VBS * (tu_dgc_vertex_buffer_packet_headers + dword_sizeof(VkBindVertexBufferIndirectCommandEXT)));

struct tu_dgc_push_range {
   uint32_t offset_dwords;
   uint32_t lo_dwords;
   uint32_t dwords;
};

struct tu_dgc_ubo_address {
   uint32_t offset_bytes;
   uint32_t source_bytes;
   uint32_t high_word_bits;
};

struct tu_dgc_pipeline_state {
   uint32_t const_dwords;
   struct tu_dgc_push_range push_ranges[tu_dgc_const_slots];
   struct tu_dgc_ubo_address ubo_addresses[MESA_SHADER_COMPUTE + 1][2];
   uint32_t draw_initiator;
   uint32_t vs_params;
   uint32_t nd_range[2];
   uint32_t exec_local_size;
   uint32_t driver_params_control;
   uint32_t driver_params_ubo_size;
   /* CP_LOAD_STATE6 dwords for the VS driver params UBO of split draws, zero
    * if the VS doesn't use the UBO.
    */
   uint32_t vs_params_ubo_control;
   uint32_t vs_params_ubo_size;
   uint32_t subgroup_size;
   uint32_t subgroup_id_shift;
   uint32_t const_address[2];
   uint32_t program_address[2];
   uint32_t program_dwords;
   uint32_t compute_end_commands[2];
};

struct tu_dgc_state {
   struct tu_dgc_pipeline_state pipeline;
   uint32_t index_address[2];
   uint32_t max_index_count;
   uint32_t vertex_buffers[MAX_VBS][4];
};
static_assert(sizeof(struct tu_dgc_state) <= MAX_UNIFORM_BUFFER_RANGE);
static_assert(TU_DGC_CONSTS_DWORDS * sizeof(uint32_t) <= MAX_UNIFORM_BUFFER_RANGE);
static_assert(sizeof(struct ir3_driver_params_cs) <= TU_DGC_PARAMS_DWORDS * sizeof(uint32_t));
static_assert(TU_DGC_DRAW_SPLIT_UBO_LOAD_DWORDS <= TU_DGC_DRAW_SPLIT_PARAMS_OFFSET);
static_assert(TU_DGC_DRAW_SPLIT_PARAMS_OFFSET + 8 <= TU_DGC_DRAW_SPLIT_PARAMS_DWORDS);

struct tu_indirect_command_layout {
   struct vk_indirect_command_layout vk;
   VkPipelineLayout pipeline_layout;
   VkPipeline pipeline;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(tu_indirect_command_layout,
                               vk.base,
                               VkIndirectCommandsLayoutEXT,
                               VK_OBJECT_TYPE_INDIRECT_COMMANDS_LAYOUT_EXT)

struct tu_indirect_execution_set {
   struct vk_object_base base;
   uint32_t capacity;
   uint32_t pipeline_count;
   /* The application may destroy a pipeline while it is still in the set, so
    * keep a copy of each one (struct tu_pipeline only) holding references to
    * its shaders and BO.
    */
   struct tu_pipeline *storage;
   /* Points into storage, NULL for unset entries. */
   struct tu_pipeline *pipelines[];
};

VK_DEFINE_NONDISP_HANDLE_CASTS(tu_indirect_execution_set,
                               base,
                               VkIndirectExecutionSetEXT,
                               VK_OBJECT_TYPE_INDIRECT_EXECUTION_SET_EXT)

struct tu_dgc_template {
   struct tu_cs cs;
   uint64_t iova;
   struct tu_dgc_pipeline_state state;
};

struct tu_dgc_preprocess_layout {
   uint64_t buffers[TU_DGC_MAX_BUFFERS];
   uint64_t size;
   uint32_t chunk_count;
   uint32_t strides[TU_DGC_MAX_BUFFERS];
   uint32_t sequences_per_ib;
};

static constexpr tu_dgc_buffer tu_dgc_buffers[] = {
   TU_DGC_MAIN,
   TU_DGC_CONSTS,
   TU_DGC_VB,
   TU_DGC_PARAMS,
};
static_assert(ARRAY_SIZE(tu_dgc_buffers) == TU_DGC_MAX_BUFFERS);

/* Whether the layout may split a draw count token into several packets. */
static inline bool
tu_dgc_splits_draws(const struct fd_dev_info *info, const struct vk_indirect_command_layout *layout)
{
   return info->chip >= A8XX && layout->draw_count;
}

/* Per-sequence slot size of the given buffer, in dwords. */
static inline uint32_t
tu_dgc_buffer_stride(const struct fd_dev_info *info, const struct vk_indirect_command_layout *layout,
                     tu_dgc_buffer buffer)
{
   bool split = tu_dgc_splits_draws(info, layout);
   switch (buffer) {
   case TU_DGC_MAIN:
      return ((layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES)) ? TU_DGC_PIPELINE_MAIN_DWORDS : TU_DGC_MAIN_DWORDS) +
             (split ? TU_DGC_DRAW_SPLIT_MAIN_DWORDS : 0);
   case TU_DGC_CONSTS:
      return TU_DGC_CONSTS_DWORDS;
   case TU_DGC_VB:
      return layout->n_vb_layouts ? TU_DGC_VB_DWORDS : 0;
   case TU_DGC_PARAMS:
      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH))
         return TU_DGC_PARAMS_DWORDS;
      return split ? TU_DGC_DRAW_SPLIT_PACKETS * TU_DGC_DRAW_SPLIT_PARAMS_DWORDS : 0;
   default:
      UNREACHABLE("Invalid DGC buffer");
   }
}

static inline void
tu_dgc_get_buffer_strides(const struct fd_dev_info *info, const struct vk_indirect_command_layout *layout,
                          uint32_t strides[TU_DGC_MAX_BUFFERS])
{
   for (tu_dgc_buffer buffer : tu_dgc_buffers)
      strides[buffer] = tu_dgc_buffer_stride(info, layout, buffer);
}

void
tu_dgc_get_preprocess_layout(uint32_t count, const uint32_t strides[TU_DGC_MAX_BUFFERS],
                             struct tu_dgc_preprocess_layout *layout);
VkResult
tu_dgc_create_pipeline(struct tu_device *device, struct tu_indirect_command_layout *layout);

#endif
