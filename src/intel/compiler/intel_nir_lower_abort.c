/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "intel_nir.h"
#include "intel_shader.h"
#include "compiler/nir/nir_builder.h"

static nir_jump_type
abort_exit_type(const nir_shader *nir)
{
   /* Keep nir_jump_abort for RT stages until RT epilogue and combined
    * intersection/any-hit lowering have run, then lower it to btd_retire+halt.
    */
   return mesa_shader_stage_is_rt(nir->info.stage) ?
      nir_jump_abort : nir_jump_halt;
}

static void
emit_abort_exit(nir_builder *b)
{
   if (b->shader->info.stage == MESA_SHADER_FRAGMENT) {
      nir_demote(b);
      b->shader->info.fs.uses_discard = true;
   }
   nir_jump(b, abort_exit_type(b->shader));
}

static nir_deref_instr *
abort_uint_deref(nir_builder *b, nir_deref_instr *buffer, nir_def *offset)
{
   nir_deref_instr *deref =
      nir_build_deref_cast(b, &nir_build_deref_array(b, buffer, offset)->def,
                           nir_var_mem_global, glsl_uint_type(), 0);
   deref->cast.align_mul = 4;
   return deref;
}

struct lower_abort_options {
   unsigned buffer_size;
   bool by_timeout;
};

static void
emit_abort_fault(nir_builder *b, bool by_timeout)
{
   /* Keep the loop side-effecting so NIR does not remove it. */
   if (by_timeout)
      nir_push_loop(b);
   nir_barrier(b,
               .execution_scope = SCOPE_SUBGROUP,
               .memory_scope = SCOPE_DEVICE,
               .memory_semantics = NIR_MEMORY_ACQ_REL,
               .memory_modes = nir_var_mem_global);
   if (by_timeout)
      nir_pop_loop(b, NULL);
   else
      nir_store_global(b, nir_imm_int(b, 1), nir_imm_int64(b, 0),
                       .access = ACCESS_VOLATILE);
}

static nir_def *
emit_completed_record(nir_builder *b, nir_deref_instr *buffer,
                      nir_deref_instr *message, nir_def *offset,
                      unsigned slot_size)
{
   const unsigned message_size = glsl_get_explicit_size(message->type, true);
   const unsigned header_size = sizeof(struct intel_shader_abort_record);
   nir_def *base = nir_u2u64(b, offset);
   nir_deref_instr *length =
      nir_build_deref_cast(b, &nir_build_deref_array(b, buffer, base)->def,
                           nir_var_mem_global, glsl_uint64_t_type(), 0);
   length->cast.align_mul = 8;
   nir_store_deref(b, length, nir_imm_int64(b, message_size), ~0);

   nir_deref_instr *dst =
      nir_build_deref_cast(b,
         &nir_build_deref_array(b, buffer, nir_iadd_imm(b, base, header_size))->def,
         nir_var_mem_global, message->type, 0);
   dst->cast.align_mul = 8;
   nir_copy_deref(b, dst, message);

   /* Publish only a contiguous prefix of complete records.  Try once: an
    * out-of-order writer leaves a permanent gap, dropping optional messages
    * rather than waiting for another invocation to make progress.
    *
    * Flush L1 and L3 to system memory before publishing so the host never
    * observes an updated completed_offset ahead of its record payload.
    */
   nir_deref_instr *completed = abort_uint_deref(b, buffer,
      nir_imm_int64(b, offsetof(struct intel_shader_abort_header, completed_offset)));
   nir_barrier(b, .memory_scope = SCOPE_CROSS_DEVICE,
               .memory_semantics = NIR_MEMORY_ACQ_REL,
               .memory_modes = nir_var_mem_global);
   return nir_deref_atomic_swap(b, 32, &completed->def, offset,
                                nir_iadd_imm(b, offset, slot_size),
                                .atomic_op = nir_atomic_op_cmpxchg);
}

static void
lower_completed_prefix(nir_builder *b, nir_deref_instr *buffer,
                       nir_deref_instr *message, unsigned buffer_size,
                       bool by_timeout)
{
   const unsigned first_offset = sizeof(struct intel_shader_abort_header);
   const unsigned message_size = glsl_get_explicit_size(message->type, true);
   const unsigned header_size = sizeof(struct intel_shader_abort_record);
   const unsigned slot_size = align(header_size + message_size, 8);
   assert(buffer_size >= first_offset + slot_size);

   /* Only the first abort() is guaranteed to publish its message.  Do not
    * retry reservations to keep this sequence small.  Invocations in other
    * hardware threads may still reserve space and publish more messages.
    */
   nir_deref_instr *counter = abort_uint_deref(b, buffer, nir_imm_int64(b, 0));
   nir_def *offset =
      nir_load_deref_with_access(b, counter, ACCESS_ATOMIC | ACCESS_COHERENT);
   nir_push_if(b, nir_ugt_imm(b, offset, buffer_size - slot_size));
   {
      emit_abort_exit(b);
   }
   nir_pop_if(b, NULL);

   nir_def *observed =
      nir_deref_atomic_swap(b, 32, &counter->def, offset,
                            nir_iadd_imm(b, offset, slot_size),
                            .atomic_op = nir_atomic_op_cmpxchg);
   nir_push_if(b, nir_ine(b, observed, offset));
   {
      emit_abort_exit(b);
   }
   nir_pop_if(b, NULL);

   nir_def *published = emit_completed_record(b, buffer, message, offset, slot_size);
   nir_push_if(b, nir_ine(b, published, offset));
   {
      emit_abort_exit(b);
   }
   nir_pop_if(b, NULL);

   /* Flush the updated completed_offset atomic from L3 to system memory before
    * the queue faults or times out without executing a command-stream flush.
    */
   nir_barrier(b, .memory_scope = SCOPE_CROSS_DEVICE,
               .memory_semantics = NIR_MEMORY_ACQ_REL,
               .memory_modes = nir_var_mem_global);

   /* The first reservation always extends the initially empty prefix.  Only
    * its writer may stop the queue, and only after publishing its record.
    */
   nir_push_if(b, nir_ieq_imm(b, offset, first_offset));
   {
      emit_abort_fault(b, by_timeout);
      emit_abort_exit(b);
   }
   nir_pop_if(b, NULL);
}

static nir_def *
abort_buffer_address(nir_builder *b)
{
   return nir_pack_64_2x32_split(
      b,
      nir_load_reloc_const_intel(b, BRW_SHADER_RELOC_ABORT_BUFFER_ADDR_LOW),
      nir_load_reloc_const_intel(b, BRW_SHADER_RELOC_ABORT_BUFFER_ADDR_HIGH));
}

static bool
lower_abort_intrinsics(nir_builder *b, nir_intrinsic_instr *intrin,
                       const struct lower_abort_options *options)
{
   switch (intrin->intrinsic) {
   case nir_intrinsic_abort: {
      b->cursor = nir_before_instr(&intrin->instr);
      nir_deref_instr *buffer =
         nir_build_deref_cast(b, abort_buffer_address(b), nir_var_mem_global,
                              glsl_array_type(glsl_uint8_t_type(), 0, 1), 0);
      lower_completed_prefix(b, buffer, nir_src_as_deref(intrin->src[0]),
                             options->buffer_size, options->by_timeout);
      nir_push_if(b, nir_imm_true(b));
      {
         emit_abort_exit(b);
      }
      nir_pop_if(b, NULL);
      nir_instr_remove(&intrin->instr);
      return true;
   }

   case nir_intrinsic_load_abort_buffer_address:
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def_replace(&intrin->def, abort_buffer_address(b));
      return true;

   case nir_intrinsic_load_abort_buffer_size:
      b->cursor = nir_before_instr(&intrin->instr);
      nir_def_replace(
         &intrin->def,
         nir_load_reloc_const_intel(b, BRW_SHADER_RELOC_ABORT_BUFFER_SIZE));
      return true;

   default:
      return false;
   }
}

static bool
lower_abort_instr(nir_builder *b, nir_instr *instr, void *_options)
{
   const struct lower_abort_options *options = _options;
   if (instr->type == nir_instr_type_intrinsic)
      return lower_abort_intrinsics(b, nir_instr_as_intrinsic(instr), options);

   if (instr->type != nir_instr_type_jump)
      return false;

   nir_jump_instr *jump = nir_instr_as_jump(instr);
   if (jump->type != nir_jump_abort)
      return false;

   b->cursor = nir_before_instr(instr);
   emit_abort_fault(b, options->by_timeout);
   if (b->shader->info.stage == MESA_SHADER_FRAGMENT) {
      nir_demote(b);
      b->shader->info.fs.uses_discard = true;
   }
   jump->type = abort_exit_type(b->shader);

   return true;
}

bool
intel_nir_lower_abort(nir_shader *nir, unsigned buffer_size, bool by_timeout)
{
   struct lower_abort_options options = { buffer_size, by_timeout };
   return nir_shader_instructions_pass(nir, lower_abort_instr,
                                       nir_metadata_none, &options);
}
