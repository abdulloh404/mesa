/*
 * Copyright © 2026 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#include "tu_cmd_buffer.h"
#include "tu_device.h"
#include "tu_device_generated_commands.h"
#include "tu_shader.h"

extern "C" {
#include "compiler/nir/nir_builder.h"
#include "vk_shader_module.h"
}

#include <algorithm>
#include <initializer_list>

#define load_arg(member)   load_arg_at(offsetof(struct tu_dgc_args, member), sizeof(tu_dgc_args::member) * 8)
#define load_pipeline(member) \
   load_pipeline_at(offsetof(struct tu_dgc_pipeline_state, member), dword_sizeof(tu_dgc_pipeline_state::member))
#define load_state(member) \
   load_state_at(offsetof(struct tu_dgc_state, member), dword_sizeof(tu_dgc_state::member))

static constexpr uint32_t tu_dgc_dxgi_r16_uint = 57;
static constexpr uint32_t tu_dgc_dxgi_r32_uint = 42;

/* Build the compute shader that translates the application's sequences into
 * PM4 packets. Each invocation handles one sequence of the current chunk and
 * writes its slot in each of the preprocess buffers.
 *
 * Everything that depends only on the layout is resolved here on the CPU.
 * Whatever depends on the bound state or on the pipeline is read from
 * tu_dgc_args, tu_dgc_state and tu_dgc_pipeline_state.
 */
template <chip CHIP> class tu_dgc_shader_builder {
   nir_builder b;
   const struct vk_indirect_command_layout *layout;
   struct tu_device *device;
   nir_def *constants_ubo;
   nir_def *state_ubo;
   /* Index of the sequence in the input buffer and within the current chunk.
    */
   nir_def *sequence_index;
   nir_def *chunk_sequence_index;
   nir_def *sequence_src_addr;
   nir_def *pipeline_state_addr;
   nir_def *constants_src_addr;
   nir_def *sequence_dst_addr[TU_DGC_MAX_BUFFERS];
   /* Dwords written to each slot: output_offsets is the runtime value,
    * max_dwords is the CPU-side upper bound over all branches.
    */
   nir_variable *output_offsets[TU_DGC_MAX_BUFFERS];
   unsigned max_dwords[TU_DGC_MAX_BUFFERS] = {};

 public:
   tu_dgc_shader_builder(struct tu_device *device, const struct vk_indirect_command_layout *layout)
       : b(nir_builder_init_simple_shader(MESA_SHADER_COMPUTE, NULL, "tu-dgc-generate")), layout(layout), device(device)
   {
      b.shader->info.workgroup_size[0] = 128;
      b.shader->info.num_ubos = 2;
      constants_ubo = load_ubo_descriptor(tu_dgc_constants_binding);
      state_ubo = load_ubo_descriptor(tu_dgc_state_binding);

      for (unsigned i = 0; i < TU_DGC_MAX_BUFFERS; i++) {
         output_offsets[i] = nir_variable_create(b.shader, nir_var_shader_temp, glsl_uint_type(), "output_offset");
         nir_store_var(&b, output_offsets[i], imm(0), 1);
      }
   }

   nir_shader *build()
   {
      chunk_sequence_index = nir_channel(&b, nir_load_global_invocation_id(&b, 32), 0);

      nir_def *count = nir_umin(&b, load_global(load_arg(sequence_count_addr), 0), load_arg(max_sequence_count));
      emit_trampoline(count);

      nir_def *base = load_arg(ib_sequence_offset);
      nir_def *remaining = nir_usub_sat(&b, count, base);
      nir_def *capacity = load_arg(sequences_per_ib);

      emit_if(nir_ult(&b, chunk_sequence_index, nir_umin(&b, remaining, capacity)), [&] {
         init_sequence_addresses(base);
         emit_pipeline_commands();
         emit_constants();
         if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH))
            emit_compute();
         else
            emit_graphics();
         pad_main();
      });

      return b.shader;
   }

 private:
   void init_sequence_addresses(nir_def *base)
   {
      sequence_index = nir_iadd(&b, base, chunk_sequence_index);
      sequence_src_addr =
         nir_iadd(&b, load_arg(src_indirect_addr), nir_imul_imm(&b, nir_u2u64(&b, sequence_index), layout->stride));

      for (tu_dgc_buffer buffer : tu_dgc_buffers) {
         nir_def *offset_bytes =
            nir_imul_imm(&b, nir_u2u64(&b, chunk_sequence_index), slot_dwords(buffer) * sizeof(uint32_t));
         nir_def *base_addr = load_arg_at(
            offsetof(struct tu_dgc_args, dst_buffer_addr) + buffer * sizeof(tu_dgc_args::dst_buffer_addr[0]),
            sizeof(tu_dgc_args::dst_buffer_addr[0]) * 8);
         sequence_dst_addr[buffer] = nir_iadd(&b, base_addr, offset_bytes);
      }

      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES)) {
         nir_def *index = load_global(sequence_src_addr, layout->ies_src_offset_B);
         nir_def *offset_bytes = nir_imul_imm(&b, nir_u2u64(&b, index), sizeof(struct tu_dgc_pipeline_state));
         pipeline_state_addr = nir_iadd(&b, load_arg(pipeline_states_addr), offset_bytes);
         constants_src_addr = nir_pack_64_2x32(&b, load_pipeline(const_address));
      }
   }

   /* Copy the program packets of the selected pipeline to the start of the
    * MAIN slot.
    */
   void emit_pipeline_commands()
   {
      if (!(layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES)))
         return;

      nir_def *address = nir_pack_64_2x32(&b, load_pipeline(program_address));
      nir_def *size = load_pipeline(program_dwords);
      nir_def *vectors = nir_ushr_imm(&b, size, 2);

      emit_loop(imm(0), vectors, 1, [&](nir_def *i) {
         nir_def *offset_bytes = nir_ishl_imm(&b, i, 4);
         nir_def *source_addr = offset_address(address, offset_bytes);
         store_global(sequence_dst_addr[TU_DGC_MAIN], offset_bytes, load_global(source_addr, 0, 4));
      });

      emit_loop(nir_ishl_imm(&b, vectors, 2), size, 1, [&](nir_def *i) {
         nir_def *offset_bytes = nir_ishl_imm(&b, i, 2);
         nir_def *source_addr = offset_address(address, offset_bytes);
         store_global(sequence_dst_addr[TU_DGC_MAIN], offset_bytes, load_global(source_addr, 0));
      });

      nir_store_var(&b, output_offsets[TU_DGC_MAIN], size, 1);
      max_dwords[TU_DGC_MAIN] += TU_DGC_PIPELINE_COMMAND_DWORDS;
   }

   /* Pad the rest of the slot with a NOP. The static asserts account for the
    * NOP header, so there is always a dword for it.
    */
   void pad_main()
   {
      /* The largest sequence, without the pipeline commands and with the
       * NOP header. Graphics: the CONST and VB draw states, PC_RESTART_INDEX
       * and an indexed CP_DRAW_INDIRECT_MULTI with a count. Compute: the
       * constants IB with its NOP, CP_LOAD_STATE6 of the driver params UBO,
       * SP_CS_NDRANGE_0/7, CP_EXEC_CS_INDIRECT and compute_end_commands.
       */
      static_assert(4 + 4 + 2 + 12 + 1 <= TU_DGC_MAIN_DWORDS);
      static_assert(5 + 6 + 2 * 2 + 5 + ARRAY_SIZE(tu_dgc_pipeline_state::compute_end_commands) + 1 <=
                    TU_DGC_MAIN_DWORDS);

      nir_def *used = nir_load_var(&b, output_offsets[TU_DGC_MAIN]);
      nir_def *padding = nir_isub(&b, imm(slot_dwords(TU_DGC_MAIN)), used);
      emit_dwords(TU_DGC_MAIN, pkt7_header(CP_NOP, nir_iadd_imm(&b, padding, -1)));
   }

   unsigned slot_dwords(tu_dgc_buffer buffer)
   {
      return tu_dgc_buffer_stride(device->physical_device->info, layout, buffer);
   }

   nir_def *imm(uint32_t value)
   {
      return nir_imm_int(&b, value);
   }

   nir_def *load_ubo_descriptor(unsigned binding)
   {
      nir_def *index = nir_vulkan_resource_index(&b, 2, 32, imm(0), .desc_set = 0, .binding = binding,
                                                 .desc_type = nir_descriptor_type_uniform_buffer);
      return nir_load_vulkan_descriptor(&b, 2, 32, index, .desc_type = nir_descriptor_type_uniform_buffer);
   }

   /* Turnip takes the range to upload from the first push constant load in a
    * block, so always declare the full range.
    */
   nir_def *load_arg_at(unsigned offset, unsigned bits)
   {
      return nir_load_push_constant(&b, 1, bits, imm(offset), .base = 0, .range = sizeof(struct tu_dgc_args));
   }

   nir_def *load_state_at(unsigned offset, unsigned count = 1)
   {
      return nir_load_ubo(&b, count, 32, state_ubo, imm(offset), .align_mul = 4, .align_offset = 0,
                          .range_base = offset, .range = count * 4);
   }

   /* With an IES each sequence selects its own pipeline state. */
   nir_def *load_pipeline_at(unsigned offset, unsigned count = 1)
   {
      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES))
         return load_global(pipeline_state_addr, offset, count);
      return load_state_at(offsetof(struct tu_dgc_state, pipeline) + offset, count);
   }

   nir_def *offset_address(nir_def *base, nir_def *offset)
   {
      return nir_iadd(&b, base, nir_u2u64(&b, offset));
   }

   nir_def *load_global(nir_def *base, unsigned offset, unsigned count = 1)
   {
      return nir_load_global(&b, count, 32, nir_iadd_imm(&b, base, offset), .access = ACCESS_NON_WRITEABLE,
                             .align_mul = 4, .align_offset = 0);
   }

   void store_global(nir_def *base, nir_def *offset, nir_def *value)
   {
      nir_store_global(&b, value, offset_address(base, offset), .access = ACCESS_NON_READABLE, .align_mul = 4,
                       .align_offset = 0);
   }

   void emit_dwords(tu_dgc_buffer buffer, nir_def *value)
   {
      max_dwords[buffer] += value->num_components;
      assert(max_dwords[buffer] <= slot_dwords(buffer));
      nir_def *offset = nir_load_var(&b, output_offsets[buffer]);
      store_global(sequence_dst_addr[buffer], nir_ishl_imm(&b, offset, 2), value);
      nir_store_var(&b, output_offsets[buffer], nir_iadd_imm(&b, offset, value->num_components), 1);
   }

   void emit_dwords(tu_dgc_buffer buffer, std::initializer_list<nir_def *> values)
   {
      assert(values.size() <= 4);
      nir_def *words[4];
      unsigned i = 0;
      for (nir_def *value : values)
         words[i++] = value;
      emit_dwords(buffer, nir_vec(&b, words, i));
   }

   void emit_registers(tu_dgc_buffer buffer, unsigned reg, std::initializer_list<nir_def *> values)
   {
      assert(values.size() <= 3);
      nir_def *words[4] = { imm(pm4_pkt4_hdr(reg, values.size())) };
      unsigned i = 1;
      for (nir_def *value : values)
         words[i++] = value;
      emit_dwords(buffer, nir_vec(&b, words, i));
   }

   /* Emit the header and the first payload dwords, the caller emits the rest.
    */
   void emit_pkt7(unsigned opcode, unsigned payload_dwords, std::initializer_list<nir_def *> prefix = {})
   {
      assert(prefix.size() <= 3 && prefix.size() <= payload_dwords);
      nir_def *header = imm(pm4_pkt7_hdr(opcode, payload_dwords));

      if (prefix.size() == 0) {
         emit_dwords(TU_DGC_MAIN, header);
         return;
      }

      nir_def *words[4] = { header };
      unsigned i = 1;
      for (nir_def *value : prefix)
         words[i++] = value;
      emit_dwords(TU_DGC_MAIN, nir_vec(&b, words, i));
   }

   template <typename F>
   void emit_if(nir_def *condition, F body)
   {
      nir_push_if(&b, condition);
      body();
      nir_pop_if(&b, NULL);
   }

   nir_def *in_range(nir_def *index, nir_def *first, nir_def *end)
   {
      return nir_iand(&b, nir_uge(&b, index, first), nir_ult(&b, index, end));
   }

   void emit_address(tu_dgc_buffer buffer, nir_def *value, nir_def *high_word_bits_or = NULL)
   {
      nir_def *words = nir_unpack_64_2x32(&b, value);
      nir_def *low_word = nir_channel(&b, words, 0);
      nir_def *high_word = nir_channel(&b, words, 1);
      if (high_word_bits_or)
         high_word = nir_ior(&b, high_word, high_word_bits_or);
      emit_dwords(buffer, { low_word, high_word });
   }

   template <typename F>
   void emit_loop(nir_def *first, nir_def *end, unsigned step, F body)
   {
      nir_variable *index = nir_variable_create(b.shader, nir_var_shader_temp, glsl_uint_type(), "index");
      nir_store_var(&b, index, first, 1);
      nir_push_loop(&b);
      nir_def *i = nir_load_var(&b, index);
      nir_push_if(&b, nir_uge(&b, i, end));
      nir_jump(&b, nir_jump_break);
      nir_pop_if(&b, NULL);
      body(i);
      nir_store_var(&b, index, nir_iadd_imm(&b, i, step), 1);
      nir_pop_loop(&b, NULL);
   }

   /* pm4_pkt7_hdr() for a payload size only known at runtime. */
   nir_def *pkt7_header(unsigned opcode, nir_def *count)
   {
      nir_def *odd = nir_ixor(&b, nir_iand_imm(&b, nir_bit_count(&b, count), 1), imm(1));
      nir_def *count_with_parity = nir_ior(&b, count, nir_ishl_imm(&b, odd, 15));
      return nir_ior_imm(&b, count_with_parity, pm4_pkt7_hdr(opcode, 0) & ~BIT(15));
   }

   /* The first invocation of a chunk writes the trampoline that jumps to it.
    * The trampoline of the next chunk directly follows the last sequence and
    * is included in the IB size of the chunk. An empty chunk gets a NOP
    * instead.
    */
   void emit_trampoline(nir_def *count)
   {
      emit_if(nir_ieq_imm(&b, chunk_sequence_index, 0), [&] {
         nir_def *offset = load_arg(ib_sequence_offset);
         nir_def *remaining = nir_usub_sat(&b, count, offset);
         nir_def *capacity = load_arg(sequences_per_ib);
         nir_def *size = nir_imul_imm(&b, nir_umin(&b, remaining, capacity), slot_dwords(TU_DGC_MAIN));

         nir_def *next_trampoline_dwords =
            nir_bcsel(&b, nir_ult(&b, capacity, remaining), imm(TU_DGC_TRAMPOLINE_DWORDS), imm(0));
         size = nir_iadd(&b, size, next_trampoline_dwords);

         nir_def *words = nir_unpack_64_2x32(&b, load_arg(dst_buffer_addr[TU_DGC_MAIN]));
         nir_def *header = nir_bcsel(&b, nir_ieq_imm(&b, remaining, 0), imm(pm4_pkt7_hdr(CP_NOP, 3)),
                                     imm(pm4_pkt7_hdr(CP_INDIRECT_BUFFER_CHAIN, 3)));
         store_global(load_arg(trampoline_addr), imm(0),
                      nir_vec4(&b, header, nir_channel(&b, words, 0), nir_channel(&b, words, 1), size));
      });
   }

   nir_def *push_constant_offset_bytes(nir_def *offset_dwords, nir_def *first_dword, nir_def *index)
   {
      nir_def *relative_dword = nir_isub(&b, index, first_dword);
      nir_def *target_dword = nir_iadd(&b, offset_dwords, relative_dword);
      return nir_ishl_imm(&b, target_dword, 2);
   }

   /* Push constant dwords [first, end) are read from the input stream at
    * src_offset_B.
    */
   struct tu_dgc_push_span {
      unsigned first, end, src_offset_B;
   };

   /* Collect the push constant tokens of the given stages sorted by
    * destination, merging the ones that are contiguous both in the push
    * constants and in the input stream. Returns the number of spans.
    */
   unsigned get_push_spans(VkShaderStageFlags stages, struct tu_dgc_push_span *spans)
   {
      unsigned count = 0;

      for (unsigned p = 0; p < layout->n_pc_layouts; p++) {
         const struct vk_indirect_command_push_constant_layout *pc = &layout->pc_layouts[p];
         if (!(pc->stages & stages))
            continue;
         assert(count < MAX_PUSH_CONSTANTS_SIZE / sizeof(uint32_t));
         unsigned first = pc->dst_offset_B / sizeof(uint32_t);
         spans[count++] = { first, first + pc->size_B / (unsigned)sizeof(uint32_t), pc->src_offset_B };
      }

      std::sort(spans, spans + count, [](const tu_dgc_push_span &a, const tu_dgc_push_span &b) {
         return a.first < b.first;
      });

      unsigned merged = 0;
      for (unsigned i = 0; i < count; i++) {
         struct tu_dgc_push_span *prev = merged ? &spans[merged - 1] : NULL;
         if (prev && prev->end == spans[i].first &&
             prev->src_offset_B + (prev->end - prev->first) * sizeof(uint32_t) == spans[i].src_offset_B)
            prev->end = spans[i].end;
         else
            spans[merged++] = spans[i];
      }

      return merged;
   }

   /* Write the token data into a push constant range of the copied constants.
    * Which part of the push constants a range covers depends on the pipeline,
    * so it is only known at runtime: loop over the dwords of the range and
    * select the source of each one.
    *
    * A loop per token would be simpler, but with many tokens RA of the
    * resulting shader takes minutes.
    */
   void emit_push_range(unsigned slot, VkShaderStageFlags stages)
   {
      unsigned base = offsetof(struct tu_dgc_pipeline_state, push_ranges) + slot * sizeof(struct tu_dgc_push_range);
      nir_def *offset_dwords = load_pipeline_at(base + offsetof(struct tu_dgc_push_range, offset_dwords));
      nir_def *first_dword = load_pipeline_at(base + offsetof(struct tu_dgc_push_range, lo_dwords));
      nir_def *end_dword = nir_iadd(&b, first_dword, load_pipeline_at(base + offsetof(struct tu_dgc_push_range, dwords)));

      struct tu_dgc_push_span spans[MAX_PUSH_CONSTANTS_SIZE / sizeof(uint32_t)];
      unsigned span_count = get_push_spans(stages, spans);

      if (span_count) {
         nir_def *first = nir_umax(&b, first_dword, imm(spans[0].first));
         nir_def *end = nir_umin(&b, end_dword, imm(spans[span_count - 1].end));
         emit_loop(first, end, 1, [&](nir_def *dword) {
            nir_def *dword_bytes = nir_ishl_imm(&b, dword, 2);
            nir_def *src_offset_bytes = imm(UINT32_MAX);
            for (unsigned i = 0; i < span_count; i++) {
               nir_def *offset = nir_iadd_imm(&b, dword_bytes,
                                              spans[i].src_offset_B - spans[i].first * sizeof(uint32_t));
               src_offset_bytes = nir_bcsel(&b, in_range(dword, imm(spans[i].first), imm(spans[i].end)),
                                            offset, src_offset_bytes);
            }

            emit_if(nir_ine_imm(&b, src_offset_bytes, UINT32_MAX), [&] {
               nir_def *value = load_global(offset_address(sequence_src_addr, src_offset_bytes), 0);
               store_global(sequence_dst_addr[TU_DGC_CONSTS],
                            push_constant_offset_bytes(offset_dwords, first_dword, dword), value);
            });
         });
      }

      if ((layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_SI)) && (layout->si_layout.stages & stages)) {
         nir_def *index = imm(layout->si_layout.dst_offset_B / sizeof(uint32_t));
         emit_if(in_range(index, first_dword, end_dword), [&] {
            nir_def *offset_bytes = push_constant_offset_bytes(offset_dwords, first_dword, index);
            store_global(sequence_dst_addr[TU_DGC_CONSTS], offset_bytes, sequence_index);
         });
      }
   }

   nir_def *load_constants_at(nir_def *offset_bytes, unsigned count)
   {
      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES))
         return load_global(offset_address(constants_src_addr, offset_bytes), 0, count);

      return nir_load_ubo(&b, count, 32, constants_ubo, offset_bytes,
                          .align_mul = count * sizeof(uint32_t), .align_offset = 0,
                          .range_base = 0, .range = TU_DGC_CONSTS_DWORDS * sizeof(uint32_t));
   }

   void copy_constants_template()
   {
      nir_def *size = load_pipeline(const_dwords);
      nir_def *vectors = nir_ushr_imm(&b, size, 2);

      emit_loop(imm(0), vectors, 1, [&](nir_def *i) {
         nir_def *offset = nir_ishl_imm(&b, i, 4);
         nir_def *data = load_constants_at(offset, 4);
         store_global(sequence_dst_addr[TU_DGC_CONSTS], offset, data);
      });

      emit_loop(nir_ishl_imm(&b, vectors, 2), size, 1, [&](nir_def *i) {
         nir_def *offset = nir_ishl_imm(&b, i, 2);
         nir_def *data = load_constants_at(offset, 1);
         store_global(sequence_dst_addr[TU_DGC_CONSTS], offset, data);
      });
   }

   /* Slot 0 is the shared range. Each other slot is the range of one stage. */
   void emit_push_constants()
   {
      if (!(layout->dgc_info & (BITFIELD_BIT(MESA_VK_DGC_PC) | BITFIELD_BIT(MESA_VK_DGC_SI))))
         return;

      emit_push_range(0, layout->stages);
      for (unsigned stage = 0; stage <= MESA_SHADER_COMPUTE; stage++) {
         VkShaderStageFlags stage_mask = mesa_to_vk_shader_stage(static_cast<mesa_shader_stage>(stage));
         if (layout->stages & stage_mask)
            emit_push_range(stage + 1, stage_mask);
      }
   }

   /* Some UBOs have their data inside the constants draw state, make them
    * point into the copy of this sequence.
    */
   void relocate_ubo_address(unsigned stage, unsigned index)
   {
      unsigned base = offsetof(struct tu_dgc_pipeline_state, ubo_addresses) + stage * sizeof(tu_dgc_pipeline_state::ubo_addresses[0]) +
                      index * sizeof(struct tu_dgc_ubo_address);
      nir_def *offset = load_pipeline_at(base + offsetof(struct tu_dgc_ubo_address, offset_bytes));

      emit_if(nir_ine_imm(&b, offset, UINT32_MAX), [&] {
         nir_def *addr = offset_address(sequence_dst_addr[TU_DGC_CONSTS],
                                        load_pipeline_at(base + offsetof(struct tu_dgc_ubo_address, source_bytes)));
         nir_def *words = nir_unpack_64_2x32(&b, addr);
         nir_def *low_word = nir_channel(&b, words, 0);
         nir_def *high_word = nir_ior(&b, nir_channel(&b, words, 1),
                                      load_pipeline_at(base + offsetof(struct tu_dgc_ubo_address, high_word_bits)));
         store_global(sequence_dst_addr[TU_DGC_CONSTS], offset, nir_vec2(&b, low_word, high_word));
      });
   }

   void relocate_constant_addresses()
   {
      bool compute = layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DISPATCH);
      unsigned first = compute ? MESA_SHADER_COMPUTE : MESA_SHADER_VERTEX;
      unsigned last = compute ? MESA_SHADER_COMPUTE : MESA_SHADER_FRAGMENT;

      for (unsigned stage = first; stage <= last; stage++) {
         for (unsigned index = 0; index < ARRAY_SIZE(tu_dgc_pipeline_state::ubo_addresses[0]); index++)
            relocate_ubo_address(stage, index);
      }
   }

   void emit_constants()
   {
      copy_constants_template();
      emit_push_constants();
      relocate_constant_addresses();
   }

   /* The VB draw state always sets all the bindings, the ones without a token
    * get the vertex buffer bound in the command buffer.
    */
   void emit_vertex_buffers()
   {
      if (!layout->n_vb_layouts)
         return;

      unsigned count = device->physical_device->info->props.vs_max_inputs_count;
      for (unsigned binding = 0; binding < count; binding++) {
         const struct vk_indirect_command_vertex_layout *vb = NULL;
         for (unsigned i = 0; i < layout->n_vb_layouts; i++) {
            if (layout->vb_layouts[i].binding == binding)
               vb = &layout->vb_layouts[i];
         }

         nir_def *data = vb ? load_global(sequence_src_addr, vb->src_offset_B, 4)
                            : load_state_at(offsetof(struct tu_dgc_state, vertex_buffers) +
                                               binding * sizeof(tu_dgc_state::vertex_buffers[0]),
                                            4);

         nir_def *lo = nir_channel(&b, data, 0);
         nir_def *hi = nir_channel(&b, data, 1);
         nir_def *size = nir_channel(&b, data, 2);
         if (vb)
            size = nir_bcsel(&b, nir_ieq_imm(&b, nir_ior(&b, lo, hi), 0), imm(0), size);

         emit_registers(TU_DGC_VB, REG_A6XX_VFD_VERTEX_BUFFER_BASE(binding), { lo, hi, size });
         emit_registers(TU_DGC_VB, REG_A6XX_VFD_VERTEX_BUFFER_STRIDE(binding), { nir_channel(&b, data, 3) });
      }
   }

   void emit_graphics_draw_state()
   {
      nir_def *size = load_pipeline(const_dwords);
      emit_if(nir_ine_imm(&b, size, 0), [&] {
         emit_pkt7(
            CP_SET_DRAW_STATE, 3,
            { nir_ior_imm(&b, size,
                          CP_SET_DRAW_STATE__0_SYSMEM | CP_SET_DRAW_STATE__0_GMEM | CP_SET_DRAW_STATE__0_BINNING |
                             CP_SET_DRAW_STATE__0_DIRTY | CP_SET_DRAW_STATE__0_GROUP_ID(TU_DRAW_STATE_CONST)) });
         emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_CONSTS]);
      });

      if (layout->n_vb_layouts) {
         unsigned size = device->physical_device->info->props.vs_max_inputs_count *
                         (tu_dgc_vertex_buffer_packet_headers + dword_sizeof(VkBindVertexBufferIndirectCommandEXT));
         emit_pkt7(CP_SET_DRAW_STATE, 3,
                   { imm(CP_SET_DRAW_STATE__0_COUNT(size) | CP_SET_DRAW_STATE__0_SYSMEM | CP_SET_DRAW_STATE__0_GMEM |
                         CP_SET_DRAW_STATE__0_BINNING | CP_SET_DRAW_STATE__0_DIRTY |
                         CP_SET_DRAW_STATE__0_GROUP_ID(TU_DRAW_STATE_VB)) });
         emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_VB]);
      }
   }

   /* log2 of the index size in bytes, which is also the INDEX_SIZE value. */
   nir_def *index_size_shift(nir_def *type)
   {
      uint32_t uint16_type = layout->index_mode_is_dx ? tu_dgc_dxgi_r16_uint : VK_INDEX_TYPE_UINT16;
      uint32_t uint32_type = layout->index_mode_is_dx ? tu_dgc_dxgi_r32_uint : VK_INDEX_TYPE_UINT32;

      nir_def *is_uint16 = nir_ieq_imm(&b, type, uint16_type);
      nir_def *is_uint32 = nir_ieq_imm(&b, type, uint32_type);
      nir_def *uint32_or_uint8 = nir_bcsel(&b, is_uint32, imm(2), imm(0));
      return nir_bcsel(&b, is_uint16, imm(1), uint32_or_uint8);
   }

   nir_def *restart_index(nir_def *shift)
   {
      nir_def *is_uint16 = nir_ieq_imm(&b, shift, 1);
      nir_def *is_uint32 = nir_ieq_imm(&b, shift, 2);
      nir_def *uint32_or_uint8 = nir_bcsel(&b, is_uint32, imm(UINT32_MAX), imm(UINT8_MAX));
      return nir_bcsel(&b, is_uint16, imm(UINT16_MAX), uint32_or_uint8);
   }

   /* The draws already have the layout CP_DRAW_INDIRECT_MULTI expects, so let
    * the CP read them and the count straight from the input stream.
    */
   void emit_draw_count_params()
   {
      nir_def *token = load_global(sequence_src_addr, layout->draw_src_offset_B,
                                   dword_sizeof(VkDrawIndirectCountIndirectCommandEXT));

      emit_dwords(TU_DGC_MAIN, { nir_channel(&b, token, 0), nir_channel(&b, token, 1) });
      emit_address(TU_DGC_MAIN, draw_count_address());
      emit_dwords(TU_DGC_MAIN, nir_channel(&b, token,
         offsetof(VkDrawIndirectCountIndirectCommandEXT, stride) / sizeof(uint32_t)));
   }

   nir_def *draw_count_address()
   {
      return nir_iadd_imm(&b, sequence_src_addr,
         layout->draw_src_offset_B + offsetof(VkDrawIndirectCountIndirectCommandEXT, commandCount));
   }

   /* On A8XX gl_DrawID is the draw ID of the packet plus draw_id_offset.
    * Write VS driver params with the draw_id_offset of the packet's first
    * draw into its part of the PARAMS slot and point the driver params UBO at
    * them. Like in tu6_emit_vs_params(), the UBO load is a draw state.
    */
   void emit_split_draw_params(unsigned packet, nir_def *first_draw)
   {
      nir_def *control = load_pipeline(vs_params_ubo_control);
      emit_if(nir_ine_imm(&b, control, 0), [&] {
         nir_def *packet_addr = nir_iadd_imm(&b, sequence_dst_addr[TU_DGC_PARAMS],
                                             packet * TU_DGC_DRAW_SPLIT_PARAMS_DWORDS * sizeof(uint32_t));
         nir_def *params_addr = nir_iadd_imm(&b, packet_addr, TU_DGC_DRAW_SPLIT_PARAMS_OFFSET * sizeof(uint32_t));
         nir_def *params_words = nir_unpack_64_2x32(&b, params_addr);

         store_global(packet_addr, imm(0),
                      nir_vec4(&b, imm(pm4_pkt7_hdr(CP_LOAD_STATE6_GEOM, TU_DGC_DRAW_SPLIT_UBO_LOAD_DWORDS - 1)),
                               control, imm(0), imm(0)));
         store_global(packet_addr, imm(4 * sizeof(uint32_t)),
                      nir_vec2(&b, nir_channel(&b, params_words, 0),
                               nir_ior(&b, nir_channel(&b, params_words, 1), load_pipeline(vs_params_ubo_size))));

         /* The first vec4 is written by CP_DRAW_INDIRECT_MULTI. There is no
          * view index since DGC doesn't support sw multiview, and Vulkan
          * shaders don't use the other params.
          */
         static_assert(IR3_DP_VS(draw_id_offset) == 6);
         store_global(params_addr, imm(0), nir_imm_zero(&b, 4, 32));
         store_global(params_addr, imm(4 * sizeof(uint32_t)), nir_vec4(&b, imm(0), imm(0), first_draw, imm(0)));

         emit_pkt7(CP_SET_DRAW_STATE, 3,
                   { imm(CP_SET_DRAW_STATE__0_COUNT(TU_DGC_DRAW_SPLIT_UBO_LOAD_DWORDS) | CP_SET_DRAW_STATE__0_SYSMEM |
                         CP_SET_DRAW_STATE__0_GMEM | CP_SET_DRAW_STATE__0_BINNING |
                         CP_SET_DRAW_STATE__0_GROUP_ID(TU_DRAW_STATE_VS_PARAMS)) });
         emit_address(TU_DGC_MAIN, packet_addr);
      });
   }

   /* On A8XX CP_DRAW_INDIRECT_MULTI faults if max draw count * stride is more
    * than it can fetch, see tu_indirect_draw_max_count(). We know the real
    * count and stride here, so give each packet exactly the draws it executes
    * instead of the application's maxDrawCount, splitting large counts into
    * up to TU_DGC_DRAW_SPLIT_PACKETS packets. Draws beyond that are dropped,
    * which beats faulting.
    */
   template <typename F>
   void emit_split_draws(nir_def *initiator, nir_def *draw_control, unsigned payload_dwords, F emit_index_buffer)
   {
      nir_def *token = load_global(sequence_src_addr, layout->draw_src_offset_B,
                                   dword_sizeof(VkDrawIndirectCountIndirectCommandEXT));
      nir_def *address = nir_pack_64_2x32(&b, nir_channels(&b, token, 0x3));
      nir_def *stride = nir_channel(&b, token, offsetof(VkDrawIndirectCountIndirectCommandEXT, stride) / 4);
      nir_def *command_count = nir_channel(&b, token, offsetof(VkDrawIndirectCountIndirectCommandEXT, commandCount) / 4);
      nir_def *count = nir_umin(&b, command_count, load_arg(max_draw_count));

      const uint32_t max_fetch_size = ((1 << 20) - 1) * 4;
      nir_def *limit = nir_bcsel(&b, nir_ieq_imm(&b, stride, 0), imm(UINT32_MAX),
                                 nir_umax(&b, nir_udiv(&b, imm(max_fetch_size), stride), imm(1)));
      nir_def *last_packet = nir_bcsel(&b, nir_ieq_imm(&b, count, 0), imm(0),
                                       nir_udiv(&b, nir_iadd_imm(&b, count, -1), limit));

      for (unsigned packet = 0; packet < TU_DGC_DRAW_SPLIT_PACKETS; packet++) {
         emit_if(nir_uge_imm(&b, last_packet, packet), [&] {
            /* The packet exists, so first_draw is less than count. */
            nir_def *first_draw = nir_imul_imm(&b, limit, packet);
            nir_def *draw_count = nir_umin(&b, nir_isub(&b, count, first_draw), limit);

            emit_split_draw_params(packet, first_draw);
            emit_pkt7(CP_DRAW_INDIRECT_MULTI, payload_dwords, { initiator, draw_control, draw_count });
            emit_index_buffer();
            nir_def *offset = nir_imul(&b, nir_u2u64(&b, first_draw), nir_u2u64(&b, stride));
            emit_address(TU_DGC_MAIN, nir_iadd(&b, address, offset));
            emit_address(TU_DGC_MAIN, draw_count_address());
            emit_dwords(TU_DGC_MAIN, stride);
         });
      }
   }

   void emit_graphics()
   {
      emit_vertex_buffers();
      emit_graphics_draw_state();

      bool indexed = layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_DRAW_INDEXED);
      nir_def *initiator = load_pipeline(draw_initiator);
      nir_def *index_data = NULL;
      nir_def *shift = NULL;

      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IB)) {
         index_data = load_global(sequence_src_addr, layout->index_src_offset_B,
                                  dword_sizeof(VkBindIndexBufferIndirectCommandEXT));
         shift = index_size_shift(nir_channel(&b, index_data, 3));
         initiator = nir_ior(&b, initiator, nir_ishl_imm(&b, shift, CP_DRAW_INDX_OFFSET_0_INDEX_SIZE__SHIFT));
         emit_registers(TU_DGC_MAIN, PC_RESTART_INDEX(CHIP, 0).reg, { restart_index(shift) });
      }

      auto emit_index_buffer = [&] {
         if (!indexed)
            return;
         if (index_data)
            emit_dwords(TU_DGC_MAIN, { nir_channel(&b, index_data, 0), nir_channel(&b, index_data, 1),
                                       nir_ushr(&b, nir_channel(&b, index_data, 2), shift) });
         else
            emit_dwords(TU_DGC_MAIN,
                        { load_state(index_address[0]), load_state(index_address[1]), load_state(max_index_count) });
      };

      nir_def *params_offset = nir_ishl_imm(&b, load_pipeline(vs_params), A6XX_CP_DRAW_INDIRECT_MULTI_1_DST_OFF__SHIFT);
      a6xx_draw_indirect_opcode opcode = layout->draw_count ?
         (indexed ? INDIRECT_OP_INDIRECT_COUNT_INDEXED : INDIRECT_OP_INDIRECT_COUNT) :
         (indexed ? INDIRECT_OP_INDEXED : INDIRECT_OP_NORMAL);
      nir_def *draw_control = nir_ior_imm(&b, params_offset, A6XX_CP_DRAW_INDIRECT_MULTI_1_OPCODE(opcode));
      unsigned payload_dwords = 3 + (indexed ? 3 : 0) + (layout->draw_count ? 5 : 3);

      if (tu_dgc_splits_draws(device->physical_device->info, layout)) {
         emit_split_draws(initiator, draw_control, payload_dwords, emit_index_buffer);
         return;
      }

      nir_def *max_draw_count = layout->draw_count ? load_arg(max_draw_count) : imm(1);
      emit_pkt7(CP_DRAW_INDIRECT_MULTI, payload_dwords, { initiator, draw_control, max_draw_count });
      emit_index_buffer();
      if (layout->draw_count) {
         emit_draw_count_params();
      } else {
         /* Single draw, the token already is a Vk*IndirectCommand. */
         emit_address(TU_DGC_MAIN, nir_iadd_imm(&b, sequence_src_addr, layout->draw_src_offset_B));
         emit_dwords(TU_DGC_MAIN, imm(0));
      }
   }

   void emit_compute_driver_params()
   {
      nir_def *groups = load_global(sequence_src_addr, layout->dispatch_src_offset_B, 3);

      for (unsigned i = 0; i < TU_DGC_PARAMS_DWORDS; i += 4) {
         nir_def *words[4];
         for (unsigned j = 0; j < 4; j++) {
            unsigned offset = i + j;
            if (offset < dword_sizeof(VkDispatchIndirectCommand))
               words[j] = nir_channel(&b, groups, offset);
            else if (offset == IR3_DP_CS(subgroup_size))
               words[j] = load_pipeline(subgroup_size);
            else if (offset == IR3_DP_CS(subgroup_id_shift))
               words[j] = load_pipeline(subgroup_id_shift);
            else
               words[j] = imm(0);
         }

         store_global(sequence_dst_addr[TU_DGC_PARAMS], imm(i * sizeof(uint32_t)), nir_vec(&b, words, 4));
      }
   }

   void emit_compute_driver_params_load()
   {
      nir_def *control = load_pipeline(driver_params_control);
      emit_if(nir_ine_imm(&b, control, 0), [&] {
         if (device->physical_device->info->props.load_shader_consts_via_preamble) {
            emit_pkt7(tu6_stage2opcode(MESA_SHADER_COMPUTE), 5, { control, imm(0), imm(0) });
            emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_PARAMS], load_pipeline(driver_params_ubo_size));
         } else {
            emit_pkt7(tu6_stage2opcode(MESA_SHADER_COMPUTE), 3, { control });
            emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_PARAMS]);
         }
      });
   }

   /* Another IB must not directly follow this one, see
    * tu_CmdExecuteGeneratedCommandsEXT().
    */
   void emit_compute_constants()
   {
      nir_def *size = load_pipeline(const_dwords);
      emit_if(nir_ine_imm(&b, size, 0), [&] {
         emit_pkt7(CP_INDIRECT_BUFFER, 3);
         emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_CONSTS]);
         emit_dwords(TU_DGC_MAIN, { size, imm(pm4_pkt7_hdr(CP_NOP, 0)) });
      });
   }

   void emit_compute()
   {
      emit_compute_constants();
      emit_compute_driver_params();
      emit_compute_driver_params_load();

      emit_registers(TU_DGC_MAIN, SP_CS_NDRANGE_0(CHIP).reg, { load_pipeline(nd_range[0]) });
      if (CHIP >= A7XX)
         emit_registers(TU_DGC_MAIN, SP_CS_NDRANGE_7(CHIP).reg, { load_pipeline(nd_range[1]) });

      emit_pkt7(CP_EXEC_CS_INDIRECT, 4, { imm(0) });
      emit_address(TU_DGC_MAIN, sequence_dst_addr[TU_DGC_PARAMS]);
      emit_dwords(TU_DGC_MAIN, load_pipeline(exec_local_size));

      if (layout->dgc_info & BITFIELD_BIT(MESA_VK_DGC_IES))
         emit_dwords(TU_DGC_MAIN, load_pipeline(compute_end_commands));
   }
};

#undef load_arg
#undef load_state
#undef load_pipeline

template <chip CHIP>
static nir_shader *
tu_dgc_build_shader(struct tu_device *device, const struct vk_indirect_command_layout *layout)
{
   tu_dgc_shader_builder<CHIP> builder(device, layout);
   return builder.build();
}
TU_GENX(tu_dgc_build_shader);

VkResult
tu_dgc_create_pipeline(struct tu_device *device, struct tu_indirect_command_layout *layout)
{
   const char key[] = "tu-dgc-generate";
   const VkPushConstantRange pc_range = {
      .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
      .size = sizeof(struct tu_dgc_args),
   };
   const VkDescriptorSetLayoutBinding bindings[] = {
      { tu_dgc_constants_binding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
      { tu_dgc_state_binding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL },
   };
   const VkDescriptorSetLayoutCreateInfo desc_info = {
      .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
      .bindingCount = ARRAY_SIZE(bindings),
      .pBindings = bindings,
   };

   VkResult result = vk_meta_get_pipeline_layout(&device->vk, &device->meta, &desc_info, &pc_range, key, sizeof(key),
                                                 &layout->pipeline_layout);
   if (result != VK_SUCCESS)
      return result;

   nir_shader *shader = TU_CALLX(device, tu_dgc_build_shader)(device, &layout->vk);
   struct vk_shader_module module = {};
   module.base.type = VK_OBJECT_TYPE_SHADER_MODULE;
   module.nir = shader;

   const VkComputePipelineCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
      .stage =
         {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = vk_shader_module_to_handle(&module),
            .pName = "main",
         },
      .layout = layout->pipeline_layout,
   };

   result = TU_CALLX(device, tu_CreateComputePipelines)(tu_device_to_handle(device), device->meta.pipeline_cache, 1,
                                                        &info, NULL, &layout->pipeline);

   ralloc_free(shader);
   return result;
}
