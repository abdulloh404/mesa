/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 */

/** @file nir_exec.
 *
 * Implements interpreting of execution of a nir_shader.
 */

#include "util/ralloc.h"
#include "nir_constant_expressions.h"
#include "nir_exec.h"

#define WAVE_TOP_LEFT         0
#define WAVE_TOP_RIGHT        1
#define WAVE_BOTTOM_LEFT      2
#define WAVE_BOTTOM_RIGHT     3
#define WAVE_RIGHT_COLUMN_BIT 1u
#define WAVE_BOTTOM_ROW_BIT   2u

static inline bool
mask_has_lane(nir_exec_mask_t mask, unsigned lane)
{
   return (mask & (1u << lane)) != 0;
}

static inline nir_exec_mask_t
side_effect_mask(const nir_exec_state *state)
{
   return state->cursor.exec_mask & state->cursor.current_non_helper_mask;
}

static inline void
update_exec_mask(nir_exec_cursor *c)
{
   c->exec_mask = c->cond_mask & c->loop_mask & ~c->kill_mask;
}

static inline void
kill_lanes(nir_exec_cursor *c, nir_exec_mask_t lanes)
{
   c->kill_mask |= lanes;
   c->loop_mask &= ~lanes;

   /* Clear killed lanes from outer loop masks to prevent taking the back edge. */
   for (unsigned i = 0; i < c->loop_sp; i++)
      c->loop_stack[i] &= ~lanes;

   update_exec_mask(c);
}

static inline unsigned
word_per_comp(unsigned bit_size)
{
   return bit_size == 64 ? 2u : 1u;
}

static inline uint32_t *
def_storage(nir_exec_state *state, const nir_def *def, unsigned c)
{
   const unsigned words = word_per_comp(def->bit_size);
   /* We already baked layout to words * WAVESIZE. */
   return state->storage + state->exec->ssa[def->index] +
          c * NIR_EXEC_WAVESIZE * words;
}

static inline uint32_t *
def_u32(nir_exec_state *state, const nir_def *def, unsigned c)
{
   return def_storage(state, def, c);
}

static inline float *
def_f32(nir_exec_state *state, const nir_def *def, unsigned c)
{
   return (float *)def_u32(state, def, c);
}

static inline uint64_t *
def_u64(nir_exec_state *state, const nir_def *def, unsigned c)
{
   return (uint64_t *)def_u32(state, def, c);
}

static nir_exec_mask_t
eval_cond_mask(nir_exec_state *state, const nir_def *cond_def)
{
   const uint32_t *values = def_u32(state, cond_def, 0);
   nir_exec_mask_t mask = 0;
   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      if (values[w])
         mask |= 1u << w;
   }

   return mask;
}

static inline nir_const_value
fetch_lane(nir_exec_state *state, const nir_def *def, unsigned c, unsigned w)
{
   nir_const_value value = { 0 };
   if (def->bit_size == 64)
      value.u64 = def_u64(state, def, c)[w];
   else
      value.u32 = def_u32(state, def, c)[w];
   return value;
}

static inline void
fetch_def(nir_exec_state *state, nir_const_value *val,
          const nir_def *def, unsigned c)
{
   if (def->bit_size == 64) {
      const uint64_t *src = def_u64(state, def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
         val[w].u64 = src[w];
   } else {
      const uint32_t *src = def_u32(state, def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
         val[w].u32 = src[w];
   }
}

static void
fetch_value(nir_exec_state *state, const nir_def *def, nir_exec_vector *value)
{
   value->ncomp = def->num_components;
   value->bit_size = def->bit_size;
   for (unsigned c = 0; c < value->ncomp; c++)
      fetch_def(state, value->value[c], def, c);
}

static void
fetch_alu_src(nir_exec_state *state, const nir_alu_src *src,
              nir_const_value *val, unsigned ncomp)
{
   for (unsigned c = 0; c < ncomp; c++)
      fetch_def(state, val + c * NIR_EXEC_WAVESIZE, src->src.ssa, src->swizzle[c]);
}

static void
load_scalar(nir_exec_state *state, const nir_intrinsic_instr *instr,
            unsigned comp, uint32_t value)
{
   uint32_t *dst = def_u32(state, &instr->def, comp);
   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
      dst[w] = value;
}

static inline void
load_or_zero(void *dst, const void *src, size_t bytes)
{
   if (src)
      memcpy(dst, src, bytes);
   else
      memset(dst, 0, bytes);
}

/* Write all lanes regardless of exec_mask. SSA writes have no external side
 * effects, and helper results may be needed by non-helper invocations.
 */
static void
store_def(nir_exec_state *state, const nir_def *def, nir_const_value *val)
{
   for (unsigned c = 0; c < def->num_components; c++) {
      const nir_const_value *src = val + c * NIR_EXEC_WAVESIZE;
      if (def->bit_size == 64) {
         uint64_t *dst = def_u64(state, def, c);
         for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
            dst[w] = src[w].u64;
      } else {
         uint32_t *dst = def_u32(state, def, c);
         for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
            dst[w] = src[w].u32;
      }
   }
}

static void
store_lane(nir_exec_state *state, const nir_def *def, unsigned c, unsigned w,
           nir_const_value value)
{
   if (def->bit_size == 64)
      def_u64(state, def, c)[w] = value.u64;
   else
      def_u32(state, def, c)[w] = value.u32;
}

static nir_const_value
exec_atomic_op(nir_atomic_op op, void *mem, unsigned bit_size,
               nir_const_value data, nir_const_value compare)
{
   const unsigned bytes = bit_size / 8;

   nir_const_value old = { 0 };
   if (!mem)
      return old;

   memcpy(&old, mem, bytes);
   nir_const_value value = old;

   switch (op) {
   case nir_atomic_op_xchg:
      value = data;
      break;
   case nir_atomic_op_inc_wrap:
      value.u64 = old.u64 >= nir_const_value_as_uint(data, bit_size) ? 0 : old.u64 + 1;
      break;
   case nir_atomic_op_cmpxchg: {
      if (nir_const_value_as_uint(old, bit_size) ==
          nir_const_value_as_uint(compare, bit_size))
         value = data;
      break;
   }
   case nir_atomic_op_fcmpxchg: {
      if ((bit_size == 32 && old.f32 == compare.f32) ||
          (bit_size == 64 && old.f64 == compare.f64))
         value = data;
      break;
   }
   case nir_atomic_op_dec_wrap: {
      value.u64 = old.u64 == 0 || old.u64 > nir_const_value_as_uint(data, bit_size) ?
                  nir_const_value_as_uint(data, bit_size) : old.u64 - 1;
      break;
   }
   case nir_atomic_op_ordered_add_gfx12_amd:
      UNREACHABLE("bad atomic op");
   default: {
      const nir_op alu = nir_atomic_op_to_alu(op);
      assert(alu != nir_num_opcodes);
      nir_const_value *src[2] = { &old, &data };
      nir_eval_const_opcode(alu, &value, NULL, 1, bit_size, src, 0);
      break;
   }
   }

   memcpy(mem, &value, bytes);
   return old;
}

static unsigned
get_alu_bit_size(const nir_alu_instr *instr)
{
   const nir_op_info *info = &nir_op_infos[instr->op];
   unsigned bit_size = 0;

   if (!nir_alu_type_get_type_size(info->output_type))
      bit_size = instr->def.bit_size;

   for (unsigned i = 0; !bit_size && i < info->num_inputs; i++) {
      if (!nir_alu_type_get_type_size(info->input_types[i]))
         bit_size = instr->src[i].src.ssa->bit_size;
   }

   return bit_size ? bit_size : 32;
}

static bool
is_per_component(const nir_alu_instr *instr)
{
   const nir_op_info *info = &nir_op_infos[instr->op];
   if (info->output_size != 0)
      return false;

   /* Fixed-size inputs require per-lane vector evaluation. */
   for (unsigned i = 0; i < info->num_inputs; i++) {
      if (info->input_sizes[i] != 0)
         return false;
   }

   return true;
}

/* Evaluate all lanes regardless of exec_mask so helper values remain available
 * for derivatives used by non-helper invocations.
 */
static void
exec_scalar_alu(nir_exec_state *state, const nir_alu_instr *instr)
{
   const unsigned nsrc = nir_op_infos[instr->op].num_inputs;
   const unsigned bit_size = get_alu_bit_size(instr);
   const unsigned fp_ctrl = state->exec->s->info.float_controls_execution_mode;

   const nir_def *def = &instr->def;
   alignas(16) nir_const_value src[NIR_ALU_MAX_INPUTS][NIR_EXEC_WAVESIZE] = { 0 };
   alignas(16) nir_const_value out[NIR_MAX_VEC_COMPONENTS * NIR_EXEC_WAVESIZE];
   nir_const_value *srcp[NIR_ALU_MAX_INPUTS];

   for (unsigned i = 0; i < nsrc; i++)
      srcp[i] = src[i];

   for (unsigned c = 0; c < def->num_components; c++) {
      /* Evaluate each component across all lanes without building per-lane vectors. */
      for (unsigned i = 0; i < nsrc; i++) {
         fetch_def(state, src[i], instr->src[i].src.ssa,
                   instr->src[i].swizzle[c]);
      }

      nir_eval_const_opcode(instr->op, out + c * NIR_EXEC_WAVESIZE, NULL,
                            NIR_EXEC_WAVESIZE, bit_size, srcp,
                            fp_ctrl);
   }
   store_def(state, def, out);
}

static void
exec_vector_alu(nir_exec_state *state, const nir_alu_instr *instr)
{
   const unsigned nsrc = nir_op_infos[instr->op].num_inputs;
   const unsigned bit_size = get_alu_bit_size(instr);
   const unsigned fp_ctrl = state->exec->s->info.float_controls_execution_mode;
   assert(nsrc <= NIR_ALU_MAX_INPUTS);
   
   const nir_def *def = &instr->def;
   alignas(16) nir_const_value src[NIR_ALU_MAX_INPUTS][NIR_EXEC_WAVESIZE][NIR_MAX_VEC_COMPONENTS] = { 0 };
   alignas(16) nir_const_value out[NIR_EXEC_WAVESIZE * NIR_MAX_VEC_COMPONENTS];

   for (unsigned i = 0; i < nsrc; i++) {
      const unsigned ncomp = nir_ssa_alu_instr_src_components(instr, i);
      alignas(16) nir_const_value values[NIR_MAX_VEC_COMPONENTS * NIR_EXEC_WAVESIZE];
      fetch_alu_src(state, &instr->src[i], values, ncomp);

      /* Convert SoA inputs to AoS for per-lane vector evaluation. */
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         for (unsigned c = 0; c < ncomp; c++)
            src[i][w][c] = values[c * NIR_EXEC_WAVESIZE + w];
      }
   }

   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      nir_const_value *srcp[NIR_ALU_MAX_INPUTS];
      for (unsigned i = 0; i < nsrc; i++)
         srcp[i] = src[i][w];

      alignas(16) nir_const_value result[NIR_MAX_VEC_COMPONENTS];
      nir_eval_const_opcode(instr->op, result, NULL,
                            def->num_components, bit_size,
                            srcp, fp_ctrl);
      for (unsigned c = 0; c < def->num_components; c++)
         out[c * NIR_EXEC_WAVESIZE + w] = result[c];
   }

   store_def(state, def, out);
}

static void
load_reg(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_intrinsic_instr *decl = nir_reg_get_decl(instr->src[0].ssa);
   const unsigned base = nir_intrinsic_base(instr);
   const unsigned words = word_per_comp(instr->def.bit_size);
   const unsigned ncomp = nir_intrinsic_num_components(decl);

   const nir_def *handle = instr->src[0].ssa;
   const uint32_t *storage = def_u32(state, handle, 0);

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      const uint32_t *src = storage + (base * ncomp + c) * NIR_EXEC_WAVESIZE * words;
      uint32_t *dst = def_u32(state, &instr->def, c);
      memcpy(dst, src, NIR_EXEC_WAVESIZE * words * sizeof(*dst));
   }
}

static void
store_reg(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_intrinsic_instr *decl = nir_reg_get_decl(instr->src[1].ssa);
   const unsigned base = nir_intrinsic_base(instr);
   const unsigned words = word_per_comp(instr->src[0].ssa->bit_size);
   const unsigned ncomp = nir_intrinsic_num_components(decl);
   const unsigned wmask = nir_intrinsic_write_mask(instr);

   const nir_def *value = instr->src[0].ssa;
   const nir_def *handle = instr->src[1].ssa;
   uint32_t *reg = def_u32(state, handle, 0);

   u_foreach_bit(c, wmask & BITFIELD_MASK(value->num_components)) {
      const uint32_t *src = def_u32(state, value, c);
      uint32_t *dst = reg + (base * ncomp + c) * NIR_EXEC_WAVESIZE * words;
      u_foreach_bit(w, state->cursor.exec_mask & NIR_EXEC_LANE_FULL) {
         memcpy(dst + w * words, src + w * words, words * sizeof(*dst));
      }
   }
}

/* Buffer access. */
static const void *
get_memory_ptr(const void *base, uint32_t memory_size, uint64_t offset, unsigned access_size)
{
   if (!base)
      return NULL;
   if (access_size > memory_size)
      return NULL;
   if (offset > memory_size - access_size)
      return NULL;
   return (const char *)base + offset;
}

static const nir_exec_buffer_info *
get_buffer_info(const nir_exec_buffer_info *buffers, unsigned count, uint32_t unit)
{
   if (!buffers)
      return NULL;
   if (unit >= count)
      return NULL;
   return &buffers[unit];
}

static void
load_uniform(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned words = word_per_comp(instr->def.bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const uint32_t *offset = def_u32(state, instr->src[0].ssa, 0);
   const nir_exec_buffer_info *buffer =
      get_buffer_info(state->exec->uniform_buffer_infos,
                      state->exec->num_uniform_buffers, 0);

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const uint64_t address = base + offset[w] + c * bytes;
         const void *src = buffer ?
            get_memory_ptr(buffer->ptr, buffer->size, address, bytes) : NULL;
         load_or_zero(dst + w * words, src, bytes);
      }
   }
}

static void
load_buffer(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const unsigned words = word_per_comp(instr->def.bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const unsigned shift = nir_intrinsic_has_offset_shift(instr) ? nir_intrinsic_offset_shift(instr) : 0;

   const nir_exec_buffer_info *buffers = state->exec->storage_buffer_infos;
   unsigned count = state->exec->num_storage_buffers;

   if (instr->intrinsic == nir_intrinsic_load_ubo) {
      buffers = state->exec->uniform_buffer_infos;
      count = state->exec->num_uniform_buffers;
   }
   const uint32_t *unit = def_u32(state, instr->src[0].ssa, 0);
   const uint32_t *offset = def_u32(state, instr->src[1].ssa, 0);

   assert(shift < 32);
   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const nir_exec_buffer_info *buffer = get_buffer_info(buffers, count, unit[w]);
         const uint64_t address = ((uint64_t)offset[w] << shift) + c * bytes;
         const void *src = buffer ?
            get_memory_ptr(buffer->ptr, buffer->size, address, bytes) : NULL;
         load_or_zero(dst + w * words, src, bytes);
      }
   }
}

static void
store_ssbo(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const unsigned words = word_per_comp(instr->src[0].ssa->bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const unsigned wmask = nir_intrinsic_write_mask(instr);
   const unsigned shift = nir_intrinsic_offset_shift(instr);
   const nir_exec_mask_t lanes = side_effect_mask(state);

   const nir_def *value = instr->src[0].ssa;
   const uint32_t *unit = def_u32(state, instr->src[1].ssa, 0);
   const uint32_t *offset = def_u32(state, instr->src[2].ssa, 0);

   assert(shift < 32);
   u_foreach_bit(c, wmask & BITFIELD_MASK(value->num_components)) {
      const uint32_t *src = def_u32(state, value, c);
      u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
         const nir_exec_buffer_info *buffer =
            get_buffer_info(state->exec->storage_buffer_infos,
                            state->exec->num_storage_buffers, unit[w]);
         const uint64_t address = ((uint64_t)offset[w] << shift) + c * bytes;
         void *dst = buffer ?
            (void *)get_memory_ptr(buffer->ptr, buffer->size, address, bytes) : NULL;
         if (dst)
            memcpy(dst, src + w * words, bytes);
      }
   }
}

/* Vertex shader I/O. */
static void
load_vs_input(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned comp = nir_intrinsic_component(instr);
   const unsigned words = word_per_comp(instr->def.bit_size);
   const unsigned bytes = words * sizeof(uint32_t);

   const uint32_t *offset = def_u32(state, instr->src[0].ssa, 0);

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const uint64_t slot = base + offset[w];
         const uint64_t address = (slot * NIR_EXEC_NUM_CHANNELS + comp + c * words) *
                                  sizeof(uint32_t);
         const void *vertex = NULL;
         if (state->stage.vs.inputs && w < state->stage.vs.num_lanes)
            vertex = (const char *)state->stage.vs.inputs + w * state->stage.vs.input_stride;
         const void *src = get_memory_ptr(vertex, state->stage.vs.input_stride, address, bytes);
         load_or_zero(dst + w * words, src, bytes);
      }
   }
}

static void
store_vs_output(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned comp = nir_intrinsic_component(instr);
   const unsigned words = word_per_comp(instr->src[0].ssa->bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const unsigned wmask = nir_intrinsic_write_mask(instr);
   const nir_exec_mask_t lanes = side_effect_mask(state);

   const nir_def *value = instr->src[0].ssa;
   const uint32_t *offset = def_u32(state, instr->src[1].ssa, 0);

   u_foreach_bit(c, wmask & BITFIELD_MASK(value->num_components)) {
      const uint32_t *src = def_u32(state, value, c);
      u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
         const uint64_t slot = base + offset[w];
         const uint64_t address = (slot * NIR_EXEC_NUM_CHANNELS + comp + c * words) *
                                  sizeof(uint32_t);
         void *vertex = NULL;
         if (state->stage.vs.outputs)
            vertex = (char *)state->stage.vs.outputs + w * state->stage.vs.output_stride;
         void *dst = (void *)get_memory_ptr(vertex, state->stage.vs.output_stride, address, bytes);
         if (dst)
            memcpy(dst, src + w * words, bytes);
      }
   }
}

/* Fragment shader inputs and interpolation. */
static float
interp_coef(const nir_exec_interp_coef *coef, unsigned c, float x, float y)
{
   return coef->a0[c] + coef->dadx[c] * x + coef->dady[c] * y;
}

static void
sample_pos(const nir_exec_state *state, unsigned sample, float *x, float *y)
{
   *x = 0.5f;
   *y = 0.5f;
   if (state->stage.fs.num_samples > 1 &&
       sample < state->stage.fs.num_samples) {
      *x = state->stage.fs.sample_positions[sample][0];
      *y = state->stage.fs.sample_positions[sample][1];
   }
}

static void
load_frag_coord(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const struct shader_info *info = &state->exec->s->info;
   float value[4][NIR_EXEC_WAVESIZE];
   unsigned comp = 0;

   if (instr->intrinsic == nir_intrinsic_load_input ||
       instr->intrinsic == nir_intrinsic_load_interpolated_input)
      comp = nir_intrinsic_component(instr);
   else if (instr->intrinsic == nir_intrinsic_load_frag_coord_z)
      comp = 2;
   else if (instr->intrinsic == nir_intrinsic_load_frag_coord_w)
      comp = 3;

   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      float sx = 0.5f, sy = 0.5f;

      /* Evaluate FragCoord at sample_id instead of the pixel center. */
      if (info->fs.uses_sample_shading)
         sample_pos(state, state->stage.fs.sample_id[w], &sx, &sy);

      /* Interpolate z and w before adjusting the coordinate origin. */
      float x = (float)state->stage.fs.x0 + (w & 1) + sx;
      float y = (float)state->stage.fs.y0 + (w >> 1) + sy;

      value[2][w] = interp_coef(&state->stage.fs.position_coef, 2, x, y);
      value[3][w] = interp_coef(&state->stage.fs.position_coef, 3, x, y);

      /* Follow gl spec 15.2.2 equation. */
      if (!info->fs.origin_upper_left)
         y = state->stage.fs.height - y;

      if (info->fs.pixel_center_integer) {
         x -= 0.5f;
         y -= 0.5f;
      }
      value[0][w] = x;
      value[1][w] = y;
   }
   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      memcpy(dst, value[comp + c], NIR_EXEC_WAVESIZE * sizeof(*dst));
   }
}

static void
load_barycentric(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const unsigned mode = nir_intrinsic_interp_mode(instr);
   const bool model = instr->intrinsic == nir_intrinsic_load_barycentric_model;
   float value[3][NIR_EXEC_WAVESIZE];

   /* Barycentric coordinates use smooth or noperspective interpolation.
    * INTERP_MODE_NONE is also allowed for the pull model, where interpolation
    * is computed in the shader.
    */ 
   assert(mode == INTERP_MODE_SMOOTH ||
          mode == INTERP_MODE_NOPERSPECTIVE ||
          (model && mode == INTERP_MODE_NONE));
   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
      float sx = 0.5f, sy = 0.5f;
      switch (instr->intrinsic) {
      case nir_intrinsic_load_barycentric_centroid:
      case nir_intrinsic_load_barycentric_coord_centroid: {
         const unsigned samples = MAX2(state->stage.fs.num_samples, 1u);
         const uint32_t full = samples == 32 ? UINT32_MAX : (1u << samples) - 1;
         const uint32_t mask = state->stage.fs.sample_mask_in[w] & full;
         /* gl spec 15.2.1 and 15.2.2 that shader input use the first covered sample for
          * centroid interpolation.
          */
         if (mask && mask != full) {
            unsigned sample = ffs(mask) -1;
            sample_pos(state, sample, &sx, &sy);
         }
         break;
      }
      case nir_intrinsic_load_barycentric_sample:
      case nir_intrinsic_load_barycentric_coord_sample:
         sample_pos(state, state->stage.fs.sample_id[w], &sx, &sy);
         break;
      case nir_intrinsic_load_barycentric_at_sample:
      case nir_intrinsic_load_barycentric_coord_at_sample: {
         const uint32_t *sample = def_u32(state, instr->src[0].ssa, 0);
         sample_pos(state, sample[w], &sx, &sy);
         break;
      }
      case nir_intrinsic_load_barycentric_at_offset:
      case nir_intrinsic_load_barycentric_coord_at_offset: {
         const float *x = def_f32(state, instr->src[0].ssa, 0);
         const float *y = def_f32(state, instr->src[0].ssa, 1);
         sx += x[w];
         sy += y[w];
         break;
      }
      /* Use the pixel center. */
      case nir_intrinsic_load_barycentric_pixel:
      case nir_intrinsic_load_barycentric_coord_pixel:
      case nir_intrinsic_load_barycentric_model:
         break;
      default:
         UNREACHABLE("bad barycentric intrinsic");
      }

      float x = (float)state->stage.fs.x0 + (w & 1) + sx;
      float y = (float)state->stage.fs.y0 + (w >> 1) + sy;
      float b1 = interp_coef(&state->stage.fs.barycentric_coef, 0, x, y);
      float b2 = interp_coef(&state->stage.fs.barycentric_coef, 1, x, y);
      float b0 = 1.0f - b1 - b2;

      /* Provide the shader with two perspective-weighted numerators
       * and their common denominator for pull-model interpolation.
       */
      if (model) {
         b0 *= state->stage.fs.vertex_inv_w[0];
         b1 *= state->stage.fs.vertex_inv_w[1];
         b2 *= state->stage.fs.vertex_inv_w[2];
         const float inv_w = b0 + b1 + b2;
         value[0][w] = b1;
         value[1][w] = b2;
         value[2][w] = inv_w;
         continue;
      }
      if (mode == INTERP_MODE_SMOOTH) {
         b0 *= state->stage.fs.vertex_inv_w[0];
         b1 *= state->stage.fs.vertex_inv_w[1];
         b2 *= state->stage.fs.vertex_inv_w[2];
         const float inv_w = b0 + b1 + b2;
         b0 /= inv_w;
         b1 /= inv_w;
         b2 /= inv_w;
      }
      /* Coordinate require3, sample only 2 require.*/
      if (instr->def.num_components == 3) {
         value[0][w] = b0;
         value[1][w] = b1;
         value[2][w] = b2;
      } else {
         value[0][w] = b1;
         value[1][w] = b2;
      }
   }

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      memcpy(dst, value[c], NIR_EXEC_WAVESIZE * sizeof(*dst));
   }
}

static void
load_non_interpolated_input(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_io_semantics sem = nir_intrinsic_io_semantics(instr);

   /* Early return when system value. */
   switch (sem.location) {
   case VARYING_SLOT_POS:
      load_frag_coord(state, instr);
      return;
   case VARYING_SLOT_FACE:
      load_scalar(state, instr, 0, state->stage.fs.front_face ? ~0u : 0u);
      return;
   case VARYING_SLOT_LAYER:
      load_scalar(state, instr, 0, state->stage.fs.layer);
      return;
   case VARYING_SLOT_VIEWPORT:
      load_scalar(state, instr, 0, state->stage.fs.viewport_index);
      return;
   case VARYING_SLOT_PRIMITIVE_ID:
      load_scalar(state, instr, 0, state->stage.fs.primitive_id);
      return;
   default:
      break;
   }

   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned comp = nir_intrinsic_component(instr);
   const uint32_t *offset = def_u32(state, instr->src[0].ssa, 0);
   
   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const uint64_t slot = base + offset[w];
         const nir_exec_input_delta *input = &state->stage.fs.input_deltas[slot];
         memcpy(dst + w, &input->value[comp + c], sizeof(*dst));
      }
   }
}

static void
load_interpolated_input(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_io_semantics sem = nir_intrinsic_io_semantics(instr);
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned comp = nir_intrinsic_component(instr);

   if (sem.location == VARYING_SLOT_POS) {
      load_frag_coord(state, instr);
      return;
   }

   const uint32_t *offset = def_u32(state, instr->src[1].ssa, 0);
   float *b1 = def_f32(state, instr->src[0].ssa, 0);
   float *b2 = def_f32(state, instr->src[0].ssa, 1);

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const uint64_t slot = base + offset[w];
         const nir_exec_input_delta *input = &state->stage.fs.input_deltas[slot];
         float value = input->value[comp + c];
         value += input->delta[0][comp + c] * b1[w] +
                  input->delta[1][comp + c] * b2[w];
         memcpy(dst + w, &value, sizeof(*dst));
      }
   }
}

static void
store_fs_output(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_io_semantics sem = nir_intrinsic_io_semantics(instr);
   const unsigned comp = nir_intrinsic_component(instr);
   const unsigned wmask = nir_intrinsic_write_mask(instr);
   const nir_exec_mask_t lanes = side_effect_mask(state);

   const nir_def *value = instr->src[0].ssa;
   const uint32_t *offset = def_u32(state, instr->src[1].ssa, 0);

   u_foreach_bit(c, wmask & BITFIELD_MASK(value->num_components)) {
      const uint32_t *src = def_u32(state, value, c);
      u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
         const unsigned channel = comp + c;
         switch (sem.location) {
         case FRAG_RESULT_DEPTH:
            memcpy(&state->stage.fs.depth[w], src + w, sizeof(*src));
            break;
         case FRAG_RESULT_STENCIL:
            state->stage.fs.stencil[w] = src[w];
            break;
         case FRAG_RESULT_SAMPLE_MASK:
            state->stage.fs.sample_mask[w] = src[w];
            break;
         case FRAG_RESULT_COLOR: {
            for (unsigned cb = 0; cb < NIR_EXEC_MAX_RT; cb++)
               memcpy(&state->stage.fs.color[cb][channel][w], src + w, sizeof(*src));
            break;
         }
         default: {
            /*Default case, add dual_source_blend index for it's not zero case.*/
            uint64_t cb = (uint64_t)(sem.location - FRAG_RESULT_DATA0) + offset[w] +
                          sem.dual_source_blend_index;
            memcpy(&state->stage.fs.color[cb][channel][w], src + w, sizeof(*src));
            break;
         }
         }
      }
   }
}

static void
load_vec3(nir_exec_state *state, const nir_intrinsic_instr *instr, const unsigned value[3])
{
   for (unsigned c = 0; c < MIN2(instr->def.num_components, 3u); c++)
      load_scalar(state, instr, c, value[c]);
}

static void *
shared_ptr(nir_exec_state *state, uint64_t offset, unsigned bytes)
{
   return (void *)get_memory_ptr(state->stage.cs.local_mem,
                                 state->stage.cs.local_mem_size,
                                 offset, bytes);
}

static void
load_shared(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned words = word_per_comp(instr->def.bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const uint32_t *offset = def_u32(state, instr->src[0].ssa, 0);

   for (unsigned c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = def_u32(state, &instr->def, c);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const void *src = shared_ptr(state, base + offset[w] + c * bytes, bytes);
         load_or_zero(dst + w * words, src, bytes);
      }
   }
}

static void
store_shared(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const uint64_t base = nir_intrinsic_base(instr);
   const unsigned words = word_per_comp(instr->src[0].ssa->bit_size);
   const unsigned bytes = words * sizeof(uint32_t);
   const unsigned wmask = nir_intrinsic_write_mask(instr);
   const nir_exec_mask_t lanes = side_effect_mask(state);

   const nir_def *value = instr->src[0].ssa;
   const uint32_t *offset = def_u32(state, instr->src[1].ssa, 0);

   u_foreach_bit(c, wmask & BITFIELD_MASK(value->num_components)) {
      const uint32_t *src = def_u32(state, value, c);
      u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
         void *dst = shared_ptr(state, base + offset[w] + c * bytes, bytes);
         if (dst)
            memcpy(dst, src + w * words, bytes);
      }
   }
}

static void
exec_shared_atomic(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_atomic_op op = nir_intrinsic_atomic_op(instr);
   const uint64_t base = nir_intrinsic_base(instr);
   const nir_exec_mask_t lanes = side_effect_mask(state);

   const uint32_t *offset = def_u32(state, instr->src[0].ssa, 0);
   const uint32_t *operand = def_u32(state, instr->src[1].ssa, 0);
   const uint32_t *swap = NULL;
   if (instr->intrinsic == nir_intrinsic_shared_atomic_swap)
      swap = def_u32(state, instr->src[2].ssa, 0);

   uint32_t *dst = def_u32(state, &instr->def, 0);

   u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
      uint32_t *mem = shared_ptr(state, base + offset[w], sizeof(uint32_t));
      if (!mem) {
         dst[w] = 0;
         continue;
      }

      uint32_t data = operand[w];
      uint32_t compare = 0;
      if (swap) {
         data = swap[w];
         compare = operand[w];
      }
      nir_const_value value = { .u32 = data };
      nir_const_value cmp = { .u32 = compare };
      dst[w] = exec_atomic_op(op, mem, 32, value, cmp).u32;
   }
}

static void
load_input(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   switch (state->exec->s->info.stage) {
   case MESA_SHADER_VERTEX:
      load_vs_input(state, instr);
      break;
   case MESA_SHADER_GEOMETRY:
      /* Add gs input*/
      break;
   case MESA_SHADER_FRAGMENT:
      load_non_interpolated_input(state, instr);
      break;
   default:
      UNREACHABLE("bad input stage");
   }
}

static void
store_output(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   switch (state->exec->s->info.stage) {
   case MESA_SHADER_VERTEX:
      store_vs_output(state, instr);
      break;
   case MESA_SHADER_GEOMETRY:
      /* Add gs output*/
      break;
   case MESA_SHADER_FRAGMENT:
      store_fs_output(state, instr);
      break;
   default:
      UNREACHABLE("bad output stage");
   }
}

static void
exec_derivative(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_def *source = instr->src[0].ssa;
   const nir_def *dest = &instr->def;
   const nir_exec_mask_t lanes = state->cursor.exec_mask;

   /* NIR derivatives allow 16/32 bits; */
   assert(source->bit_size == 32 && dest->bit_size == 32);
   switch (instr->intrinsic) {
   case nir_intrinsic_ddx_fine:
      for (unsigned c = 0; c < dest->num_components; c++) {
         const float *src = def_f32(state, source, c);
         float *dst = def_f32(state, dest, c);
         const float top_dx = src[WAVE_TOP_RIGHT] - src[WAVE_TOP_LEFT];
         const float bottom_dx = src[WAVE_BOTTOM_RIGHT] - src[WAVE_BOTTOM_LEFT];
         u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
            dst[w] = (w & WAVE_BOTTOM_ROW_BIT) ? bottom_dx : top_dx;
         }
      }
      break;
   case nir_intrinsic_ddy_fine:
      for (unsigned c = 0; c < dest->num_components; c++) {
         const float *src = def_f32(state, source, c);
         float *dst = def_f32(state, dest, c);
         const float left_dy = src[WAVE_BOTTOM_LEFT] - src[WAVE_TOP_LEFT];
         const float right_dy = src[WAVE_BOTTOM_RIGHT] - src[WAVE_TOP_RIGHT];
         u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL) {
            dst[w] = (w & WAVE_RIGHT_COLUMN_BIT) ? right_dy : left_dy;
         }
      }
      break;
   case nir_intrinsic_ddx:
   case nir_intrinsic_ddx_coarse:
      for (unsigned c = 0; c < dest->num_components; c++) {
         const float *src = def_f32(state, source, c);
         float *dst = def_f32(state, dest, c);
         const float bottom_dx = src[WAVE_BOTTOM_RIGHT] - src[WAVE_BOTTOM_LEFT];
         u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL)
            dst[w] = bottom_dx;
      }
      break;
   case nir_intrinsic_ddy:
   case nir_intrinsic_ddy_coarse:
      for (unsigned c = 0; c < dest->num_components; c++) {
         const float *src = def_f32(state, source, c);
         float *dst = def_f32(state, dest, c);
         const float left_dy = src[WAVE_BOTTOM_LEFT] - src[WAVE_TOP_LEFT];
         u_foreach_bit(w, lanes & NIR_EXEC_LANE_FULL)
            dst[w] = left_dy;
      }
      break;
   default:
      UNREACHABLE("bad derivative intrinsic");
   }
}

static void
exec_ssbo_atomic(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const unsigned shift = nir_intrinsic_offset_shift(instr);
   const nir_atomic_op op = nir_intrinsic_atomic_op(instr);
   const unsigned bit_size = instr->def.bit_size;
   const unsigned bytes = bit_size / 8;

   assert(shift < 32);
   u_foreach_bit(w, side_effect_mask(state) & NIR_EXEC_LANE_FULL) {
      const unsigned unit = fetch_lane(state, instr->src[0].ssa, 0, w).u32;
      const uint64_t offset = (uint64_t)fetch_lane(state, instr->src[1].ssa, 0, w).u32 << shift;
      const nir_exec_buffer_info *buffer =
         get_buffer_info(state->exec->storage_buffer_infos,
                         state->exec->num_storage_buffers, unit);
      void *mem = buffer ?
         (void *)get_memory_ptr(buffer->ptr, buffer->size, offset, bytes) : NULL;
      nir_const_value value = fetch_lane(state, instr->src[2].ssa, 0, w);
      nir_const_value compare = { 0 };
      if (instr->intrinsic == nir_intrinsic_ssbo_atomic_swap) {
         compare = value;
         value = fetch_lane(state, instr->src[3].ssa, 0, w);
      }
      nir_const_value result = exec_atomic_op(op, mem, bit_size, value, compare);
      store_lane(state, &instr->def, 0, w, result);
   }
}

static unsigned
image_unit(nir_exec_state *state, nir_src src, unsigned w)
{
   if (!nir_def_is_deref(src.ssa))
      return fetch_lane(state, src.ssa, 0, w).u32;

   const nir_deref_instr *deref = nir_src_as_deref(src);
   unsigned offset = 0;
   while (deref->deref_type != nir_deref_type_var) {
      assert(deref->deref_type == nir_deref_type_array);
      const unsigned stride = MAX2(glsl_get_aoa_size(deref->type), 1);
      offset += fetch_lane(state, deref->arr.index.ssa, 0, w).u32 * stride;
      deref = nir_src_as_deref(deref->parent);
   }
   return deref->var->data.binding + offset;
}

static void
exec_image(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_intrinsic_info *info = &nir_intrinsic_infos[instr->intrinsic];
   const bool side_effect = !info->has_dest || nir_intrinsic_has_atomic_op(instr);
   const nir_exec_mask_t mask =
      (side_effect ? side_effect_mask(state) : state->cursor.exec_mask) & NIR_EXEC_LANE_FULL;

   nir_exec_vector src[NIR_INTRINSIC_MAX_INPUTS];
   src[0].ncomp = 1;
   src[0].bit_size = 32;

   for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
      src[0].value[0][w] = nir_const_value_for_uint(image_unit(state, instr->src[0], w), 32);
   for (unsigned i = 1; i < info->num_srcs; i++)
      fetch_value(state, instr->src[i].ssa, &src[i]);

   nir_exec_vector result = { 0 };
   if (info->has_dest) {
      result.ncomp = instr->def.num_components;
      result.bit_size = instr->def.bit_size;
   }
   state->exec->callbacks->image(state->exec->private_data, instr, src, mask,
                                 info->has_dest ? &result : NULL);
   if (info->has_dest) {
      for (unsigned c = 0; c < instr->def.num_components; c++) {
         u_foreach_bit(w, mask)
            store_lane(state, &instr->def, c, w, result.value[c][w]);
      }
   }
}

static void
exec_test(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   const nir_exec_mask_t mask = state->cursor.exec_mask & NIR_EXEC_LANE_FULL;
   const nir_exec_callbacks *callbacks = state->exec->callbacks;

   void *data = state->exec->private_data;

   switch (instr->intrinsic) {
   case nir_intrinsic_unit_test_uniform_input:
   case nir_intrinsic_unit_test_divergent_input: {
      const unsigned base = nir_intrinsic_base(instr);
      nir_exec_vector result = {
         .ncomp = instr->def.num_components,
         .bit_size = instr->def.bit_size,
      };
      if (instr->intrinsic == nir_intrinsic_unit_test_uniform_input) {
         callbacks->unit_test_uniform_input(data, base, &result);
      } else {
         callbacks->unit_test_divergent_input(data, base, &result);
      }
      store_def(state, &instr->def, &result.value[0][0]);
      break;
   }
   case nir_intrinsic_unit_test_assert_eq: {
      nir_exec_vector actual, expected;
      fetch_value(state, instr->src[0].ssa, &actual);
      fetch_value(state, instr->src[1].ssa, &expected);
      assert(callbacks->unit_test_assert_eq);
      callbacks->unit_test_assert_eq(data, &actual, &expected, mask);
      break;
   }
   case nir_intrinsic_unit_test_output: {
      const unsigned base = nir_intrinsic_base(instr);
      nir_exec_vector value;
      fetch_value(state, instr->src[0].ssa, &value);
      assert(callbacks->unit_test_store_outputs);
      callbacks->unit_test_store_outputs(data, base, &value, mask);
      break;
   }
   default:
      UNREACHABLE("bad test intrinsic");
   }
}

static void
exec_intrinsic(nir_exec_state *state, const nir_intrinsic_instr *instr)
{
   switch (instr->intrinsic) {
   /* Registers. */
   case nir_intrinsic_decl_reg:
      /* Storage is allocated when the executor is created. */
      break;
   case nir_intrinsic_load_reg:
      load_reg(state, instr);
      break;
   case nir_intrinsic_store_reg:
      store_reg(state, instr);
      break;

   /* Shader I/O. */
   case nir_intrinsic_load_input:
      load_input(state, instr);
      break;
   case nir_intrinsic_store_output:
      store_output(state, instr);
      break;
   case nir_intrinsic_load_primitive_id: {
      uint32_t primitive_id;
      if (state->exec->s->info.stage == MESA_SHADER_FRAGMENT)
         primitive_id = state->stage.fs.primitive_id;
      else
         primitive_id = state->stage.gs.primitive_id;
      load_scalar(state, instr, 0, primitive_id);
      break;
   }

   /* Vertex shader. */
   case nir_intrinsic_load_vertex_id:
   case nir_intrinsic_load_vertex_id_zero_base: {
      const int *value = state->stage.vs.vertex_id_zero_base;
      if (instr->intrinsic == nir_intrinsic_load_vertex_id)
         value = state->stage.vs.vertex_id;
      uint32_t *dst = def_u32(state, &instr->def, 0);
      memcpy(dst, value, NIR_EXEC_WAVESIZE * sizeof(*dst));
      break;
   }
   case nir_intrinsic_load_first_vertex:
      load_scalar(state, instr, 0, state->stage.vs.first_vertex);
      break;
   case nir_intrinsic_load_base_vertex:
      load_scalar(state, instr, 0, state->stage.vs.base_vertex);
      break;
   case nir_intrinsic_load_instance_id:
      load_scalar(state, instr, 0, state->stage.vs.instance_id);
      break;
   case nir_intrinsic_load_base_instance:
      load_scalar(state, instr, 0, state->stage.vs.base_instance);
      break;
   case nir_intrinsic_load_draw_id:
      load_scalar(state, instr, 0, state->stage.vs.draw_id);
      break;

   /* Geometry shader. */
   case nir_intrinsic_load_invocation_id:
      load_scalar(state, instr, 0, state->stage.gs.invocation_id);
      break;
   case nir_intrinsic_load_per_vertex_input:
      /* Add gs inpupt*/
      break;
   case nir_intrinsic_emit_vertex_with_counter:
      /* Add gs output. */
      break;
   case nir_intrinsic_end_primitive_with_counter:
   case nir_intrinsic_set_vertex_and_primitive_count:
      break;

   /* Fragment shader. */
   case nir_intrinsic_load_frag_coord:
   case nir_intrinsic_load_frag_coord_z:
   case nir_intrinsic_load_frag_coord_w:
      load_frag_coord(state, instr);
      break;
   case nir_intrinsic_load_point_coord: {
      for (unsigned c = 0; c < instr->def.num_components; c++) {
         float value[NIR_EXEC_WAVESIZE];
         for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
            const float x = state->stage.fs.x0 + (w & 1) + 0.5f;
            const float y = state->stage.fs.y0 + (w >> 1) + 0.5f;
            value[w] = interp_coef(&state->stage.fs.point_coord_coef, c, x, y);
         }
         memcpy(def_u32(state, &instr->def, c), value, sizeof(value));
      }
      break;
   }
   case nir_intrinsic_load_front_face:
      load_scalar(state, instr, 0, state->stage.fs.front_face ? ~0u : 0u);
      break;
   case nir_intrinsic_load_layer_id:
      load_scalar(state, instr, 0, state->stage.fs.layer);
      break;
   case nir_intrinsic_load_sample_id: {
      uint32_t *dst = def_u32(state, &instr->def, 0);
      memcpy(dst, state->stage.fs.sample_id, NIR_EXEC_WAVESIZE * sizeof(*dst));
      break;
   }
   case nir_intrinsic_load_sample_pos:
   case nir_intrinsic_load_sample_pos_from_id: {
      const uint32_t *sample = state->stage.fs.sample_id;
      if (instr->intrinsic == nir_intrinsic_load_sample_pos_from_id)
         sample = def_u32(state, instr->src[0].ssa, 0);

      float value[2][NIR_EXEC_WAVESIZE];
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
         sample_pos(state, sample[w], &value[0][w], &value[1][w]);

      for (unsigned c = 0; c < instr->def.num_components; c++) {
         uint32_t *dst = def_u32(state, &instr->def, c);
         memcpy(dst, value[c], NIR_EXEC_WAVESIZE * sizeof(*dst));
      }
      break;
   }
   case nir_intrinsic_load_barycentric_pixel:
   case nir_intrinsic_load_barycentric_centroid:
   case nir_intrinsic_load_barycentric_sample:
   case nir_intrinsic_load_barycentric_at_sample:
   case nir_intrinsic_load_barycentric_at_offset:
   case nir_intrinsic_load_barycentric_coord_pixel:
   case nir_intrinsic_load_barycentric_coord_centroid:
   case nir_intrinsic_load_barycentric_coord_sample:
   case nir_intrinsic_load_barycentric_coord_at_sample:
   case nir_intrinsic_load_barycentric_coord_at_offset:
   case nir_intrinsic_load_barycentric_model:
      load_barycentric(state, instr);
      break;
   case nir_intrinsic_load_interpolated_input:
      load_interpolated_input(state, instr);
      break;
   case nir_intrinsic_ddx:
   case nir_intrinsic_ddy:
   case nir_intrinsic_ddx_fine:
   case nir_intrinsic_ddx_coarse:
   case nir_intrinsic_ddy_fine:
   case nir_intrinsic_ddy_coarse:
      exec_derivative(state, instr);
      break;
   case nir_intrinsic_terminate:
   case nir_intrinsic_terminate_if: {
      nir_exec_mask_t mask = state->cursor.exec_mask;
      if (instr->intrinsic == nir_intrinsic_terminate_if)
         mask &= eval_cond_mask(state, instr->src[0].ssa);
      kill_lanes(&state->cursor, mask);
      break;
   }
   case nir_intrinsic_demote:
   case nir_intrinsic_demote_if: {
      nir_exec_mask_t mask = state->cursor.exec_mask;
      if (instr->intrinsic == nir_intrinsic_demote_if)
         mask &= eval_cond_mask(state, instr->src[0].ssa);
      state->cursor.current_non_helper_mask &= ~mask;
      break;
   }
   case nir_intrinsic_load_helper_invocation: {
      uint32_t *dst = def_u32(state, &instr->def, 0);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
         dst[w] = mask_has_lane(state->cursor.current_non_helper_mask, w) ? 0 : ~0u;
      break;
   }

   /* Compute shader. */
   case nir_intrinsic_load_num_workgroups:
      load_vec3(state, instr, state->stage.cs.num_workgroups);
      break;
   case nir_intrinsic_load_workgroup_id:
      load_vec3(state, instr, state->stage.cs.workgroup_id);
      break;
   case nir_intrinsic_load_workgroup_size:
      load_vec3(state, instr, state->stage.cs.workgroup_size);
      break;
   case nir_intrinsic_load_local_invocation_id: {
      for (unsigned c = 0; c < MIN2(instr->def.num_components, 3u); c++) {
         uint32_t *dst = def_u32(state, &instr->def, c);
         memcpy(dst, state->stage.cs.local_invocation_id[c], NIR_EXEC_WAVESIZE * sizeof(*dst));
      }
      break;
   }
   case nir_intrinsic_load_local_invocation_index: {
      const unsigned size_x = state->stage.cs.workgroup_size[0];
      const unsigned size_y = state->stage.cs.workgroup_size[1];
      uint32_t *dst = def_u32(state, &instr->def, 0);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const unsigned x = state->stage.cs.local_invocation_id[0][w];
         const unsigned y = state->stage.cs.local_invocation_id[1][w];
         const unsigned z = state->stage.cs.local_invocation_id[2][w];
         dst[w] = (z * size_y + y) * size_x + x;
      }
      break;
   }
   case nir_intrinsic_load_global_invocation_id: {
      for (unsigned c = 0; c < MIN2(instr->def.num_components, 3u); c++) {
         const unsigned base = state->stage.cs.workgroup_id[c] *
                               state->stage.cs.workgroup_size[c];
         const unsigned *local_id = state->stage.cs.local_invocation_id[c];
         uint32_t *dst = def_u32(state, &instr->def, c);
         for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
            dst[w] = base + local_id[w];
      }
      break;
   }

   /* Buffers. */
   case nir_intrinsic_load_uniform:
      load_uniform(state, instr);
      break;
   case nir_intrinsic_load_ubo:
   case nir_intrinsic_load_ssbo:
      load_buffer(state, instr);
      break;
   case nir_intrinsic_store_ssbo:
      store_ssbo(state, instr);
      break;
   case nir_intrinsic_get_ssbo_size: {
      const uint32_t *unit = def_u32(state, instr->src[0].ssa, 0);
      uint32_t *dst = def_u32(state, &instr->def, 0);
      for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++) {
         const nir_exec_buffer_info *buffer =
            get_buffer_info(state->exec->storage_buffer_infos,
                            state->exec->num_storage_buffers, unit[w]);
         dst[w] = buffer ? buffer->size : 0;
      }
      break;
   }
   case nir_intrinsic_ssbo_atomic:
   case nir_intrinsic_ssbo_atomic_swap:
      exec_ssbo_atomic(state, instr);
      break;

   /* Images. */
   case nir_intrinsic_image_load:
   case nir_intrinsic_image_deref_load:
   case nir_intrinsic_image_store:
   case nir_intrinsic_image_deref_store:
   case nir_intrinsic_image_size:
   case nir_intrinsic_image_deref_size:
   case nir_intrinsic_image_samples:
   case nir_intrinsic_image_deref_samples:
   case nir_intrinsic_image_atomic:
   case nir_intrinsic_image_deref_atomic:
   case nir_intrinsic_image_atomic_swap:
   case nir_intrinsic_image_deref_atomic_swap:
      exec_image(state, instr);
      break;

   /* Shared memory and synchronization. */
   case nir_intrinsic_load_shared:
      load_shared(state, instr);
      break;
   case nir_intrinsic_store_shared:
      store_shared(state, instr);
      break;
   case nir_intrinsic_shared_atomic:
   case nir_intrinsic_shared_atomic_swap:
      exec_shared_atomic(state, instr);
      break;
   case nir_intrinsic_barrier: {
      if (nir_intrinsic_execution_scope(instr) != SCOPE_NONE &&
          nir_intrinsic_execution_scope(instr) != SCOPE_INVOCATION)
         state->status = NIR_EXEC_STATUS_WAIT_BARRIER;
      break;
   }

   /* Unit tests. */
   case nir_intrinsic_unit_test_uniform_input:
   case nir_intrinsic_unit_test_divergent_input:
   case nir_intrinsic_unit_test_assert_eq:
   case nir_intrinsic_unit_test_output:
      exec_test(state, instr);
      break;

   default:
      mesa_loge("Unhandled intrinsic: %s", nir_intrinsic_infos[instr->intrinsic].name);
      UNREACHABLE("bad intrinsic");
   }
}

static void
exec_tex(nir_exec_state *state, const nir_tex_instr *instr)
{
   assert(state->exec->callbacks && state->exec->callbacks->tex);
   nir_exec_vector src[nir_num_tex_src_types];
   for (unsigned i = 0; i < instr->num_srcs; i++) {
      fetch_value(state, instr->src[i].src.ssa, &src[i]);
      src[i].ncomp = nir_tex_instr_src_size(instr, i);
   }

   nir_exec_vector result = {
      .ncomp = instr->def.num_components,
      .bit_size = instr->def.bit_size,
   };
   nir_exec_mask_t mask = state->cursor.exec_mask;
   if (instr->skip_helpers)
      mask = side_effect_mask(state);

   mask &= NIR_EXEC_LANE_FULL;
   state->exec->callbacks->tex(state->exec->private_data, instr, src, mask, &result);
   for (unsigned c = 0; c < instr->def.num_components; c++) {
      u_foreach_bit(w, mask)
         store_lane(state, &instr->def, c, w, result.value[c][w]);
   }
}

static void
exec_jump(nir_exec_state *state, const nir_jump_instr *instr)
{
   assert(nir_block_ends_in_jump(state->cursor.block));
   nir_exec_cursor *c = &state->cursor;
   switch (instr->type) {
   case nir_jump_break: {
      c->loop_mask &= ~c->exec_mask;
      update_exec_mask(c);
      break;
   }
   case nir_jump_continue: {
      c->cont_mask |= c->exec_mask;
      c->loop_mask &= ~c->exec_mask;
      update_exec_mask(c);
      break;
   }
   default:
      UNREACHABLE("bad jump instr");
   }
}

static void
exec_instr(nir_exec_state *state)
{
   nir_exec_cursor *c = &state->cursor;
   nir_instr *instr = c->instr;

   switch (instr->type) {
   case nir_instr_type_alu: {
      const nir_alu_instr *alu = nir_instr_as_alu(instr);
      if (is_per_component(alu))
         exec_scalar_alu(state, alu);
      else
         exec_vector_alu(state, alu);
      break;
   }
   case nir_instr_type_intrinsic:
      exec_intrinsic(state, nir_instr_as_intrinsic(instr));
      break;
   case nir_instr_type_tex:
      exec_tex(state, nir_instr_as_tex(instr));
      break;
   case nir_instr_type_jump:
      exec_jump(state, nir_instr_as_jump(instr));
      break;
   case nir_instr_type_undef: {
      /* Initialize undef values to zero. */
      const nir_def *def = &nir_instr_as_undef(instr)->def;
      for (unsigned c = 0; c < def->num_components; c++) {
         uint32_t *dst = def_u32(state, def, c);
         memset(dst, 0, NIR_EXEC_WAVESIZE * word_per_comp(def->bit_size) * sizeof(*dst));
      }
      break;
   }
   case nir_instr_type_load_const: {
      const nir_load_const_instr *load = nir_instr_as_load_const(instr);
      nir_const_value values[NIR_EXEC_WAVESIZE * NIR_MAX_VEC_COMPONENTS];
      for (unsigned c = 0; c < load->def.num_components; c++) {
         for (unsigned w = 0; w < NIR_EXEC_WAVESIZE; w++)
            values[c * NIR_EXEC_WAVESIZE + w] = load->value[c];
      }
      store_def(state, &load->def, values);
      break;
   }
   case nir_instr_type_deref:
      /* Lowered accesses may leave unused derefs when optimization is skipped. */
      break;
   default:
      UNREACHABLE("bad instr type");
   }

   c->instr = nir_instr_next(instr);
}

static void enter_cf_node(nir_exec_state *state, nir_cf_node *cf_node);
static void advance_parent(nir_exec_state *state, nir_cf_node *cf_node);

/* Advance past a cf node; enter the next sibling, or unwind to the parents. */
static void
advance_cf_cursor(nir_exec_state *state, nir_cf_node *node)
{
   nir_cf_node *next = nir_cf_node_next(node);
   if (next != NULL)
      enter_cf_node(state, next);
   else
      advance_parent(state, node->parent);
}

static void
enter_block(nir_exec_state *state, nir_block *block)
{
   nir_exec_cursor *c = &state->cursor;
   c->cf_node = &block->cf_node;
   c->block = block;
   c->instr = nir_block_first_instr(block);
}

static inline void
push_cond(nir_exec_cursor *c, nir_exec_mask_t m)
{
   assert(c->cond_sp < NIR_EXEC_MAX_NESTING);
   c->cond_stack[c->cond_sp++] = m;
}

static inline nir_exec_mask_t
pop_cond(nir_exec_cursor *c)
{
   assert(c->cond_sp > 0);
   assert(c->cond_sp <= NIR_EXEC_MAX_NESTING);
   return c->cond_stack[--c->cond_sp];
}

static inline nir_exec_mask_t
top_cond(const nir_exec_cursor *c)
{
   assert(c->cond_sp > 0);
   return c->cond_stack[c->cond_sp - 1];
}

static void
enter_if(nir_exec_state *state, nir_if *nif)
{
   nir_exec_cursor *c = &state->cursor;
   push_cond(c, c->cond_mask);
   const nir_exec_mask_t cond_true = eval_cond_mask(state, nif->condition.ssa);
   c->cond_mask = c->cond_mask & cond_true;
   update_exec_mask(c);
   enter_block(state, nir_if_first_then_block(nif));
}

static void
enter_else(nir_exec_state *state, nir_if *nif)
{
   nir_exec_cursor *c = &state->cursor;
   const nir_exec_mask_t parent = top_cond(c);
   const nir_exec_mask_t then_mask = c->cond_mask;
   c->cond_mask = parent & ~then_mask;
   update_exec_mask(c);
   enter_block(state, nir_if_first_else_block(nif));
}

static inline void
push_loop(nir_exec_cursor *c,
          nir_exec_mask_t loop_mask,
          nir_exec_mask_t cont_mask)
{
   assert(c->loop_sp < NIR_EXEC_MAX_NESTING);
   c->loop_stack[c->loop_sp] = loop_mask;
   c->cont_stack[c->loop_sp] = cont_mask;
   c->loop_sp++;
}

static inline void
pop_loop(nir_exec_cursor *c,
         nir_exec_mask_t *loop_mask,
         nir_exec_mask_t *cont_mask)
{
   assert(c->loop_sp > 0);
   assert(c->loop_sp <= NIR_EXEC_MAX_NESTING);
   c->loop_sp--;
   *loop_mask = c->loop_stack[c->loop_sp];
   *cont_mask = c->cont_stack[c->loop_sp];
}

static void
enter_loop(nir_exec_state *state, nir_loop *loop)
{
   nir_exec_cursor *c = &state->cursor;
   push_loop(c, c->loop_mask, c->cont_mask);

   c->loop_mask = c->exec_mask;
   c->cont_mask = 0;
   update_exec_mask(c);
   enter_block(state, nir_loop_first_block(loop));
}

static void
exit_loop(nir_exec_state *state, nir_loop *loop)
{
   nir_exec_cursor *c = &state->cursor;
   pop_loop(c, &c->loop_mask, &c->cont_mask);
   update_exec_mask(c);
   advance_cf_cursor(state, &loop->cf_node);
}

static void
enter_cf_node(nir_exec_state *state, nir_cf_node *node)
{
   switch (node->type) {
   case nir_cf_node_block:
      enter_block(state, nir_cf_node_as_block(node));
      return;
   case nir_cf_node_if:
      enter_if(state, nir_cf_node_as_if(node));
      return;
   case nir_cf_node_loop:
      enter_loop(state, nir_cf_node_as_loop(node));
      return;
   case nir_cf_node_function:
      UNREACHABLE("function nested in function?");
   }
}

static void
advance_parent(nir_exec_state *state, nir_cf_node *node)
{
   nir_exec_cursor *c = &state->cursor;

   switch (node->type) {
   /* The then list is visited before the else list. */
   case nir_cf_node_if: {
      nir_if *nif = nir_cf_node_as_if(node);
      if (c->block == nir_if_last_then_block(nif)) {
         enter_else(state, nif);
      } else {
         c->cond_mask = pop_cond(c);
         update_exec_mask(c);
         advance_cf_cursor(state, node);
      }
      return;
   }
   /* Back edge. */
   case nir_cf_node_loop: {
      nir_loop *loop = nir_cf_node_as_loop(node);
      c->loop_mask |= c->cont_mask & ~c->kill_mask;
      c->cont_mask = 0;
      update_exec_mask(c);
      if (c->loop_mask == 0) {
         exit_loop(state, loop);
         return;
      }
      enter_block(state, nir_loop_first_block(loop));
      return;
   }
   /* The function is the outermost CF parent; leaving it ends execution. */
   case nir_cf_node_function: {
      c->cf_node = node;
      c->block = NULL;
      c->instr = NULL;
      state->status = NIR_EXEC_STATUS_HALT;
      return;
   }
   case nir_cf_node_block:
      UNREACHABLE("block cannot be a parent");
   }
}

static void
exec_block(nir_exec_state *state)
{
   state->status = NIR_EXEC_STATUS_RUN;

   /* Continue walking control flow even when no lanes are active. */
   while (state->status == NIR_EXEC_STATUS_RUN) {
      if (state->cursor.exec_mask && state->cursor.instr != NULL)
         exec_instr(state);
      else
         /* End of the current block. */
         advance_cf_cursor(state, &state->cursor.block->cf_node);
   }
}

nir_exec_status
nir_exec_run(nir_exec_state *state,
             nir_exec_mask_t active_mask,
             nir_exec_mask_t non_helper_mask)
{
   nir_exec_cursor *c = &state->cursor;

   c->cond_mask = active_mask;
   c->loop_mask = NIR_EXEC_LANE_FULL;
   c->current_non_helper_mask = non_helper_mask;
   c->cont_mask = 0;
   c->kill_mask = 0;
   c->cond_sp = 0;
   c->loop_sp = 0;

   update_exec_mask(c);
   enter_block(state, nir_start_block(state->exec->impl));
   exec_block(state);
   return state->status;
}

nir_exec_status
nir_exec_resume(nir_exec_state *state)
{
   assert(state->status == NIR_EXEC_STATUS_WAIT_BARRIER);
   exec_block(state);
   return state->status;
}

struct storage_mapping_state {
   nir_exec *exec;
   uint32_t next;
};

static bool
storage_count_cb(nir_def *def, void *data)
{
   struct storage_mapping_state *state = data;
   nir_exec *exec = state->exec;

   /* Register declarations have already been counted. */
   if (nir_def_is_intrinsic(def) &&
       nir_def_as_intrinsic(def)->intrinsic == nir_intrinsic_decl_reg)
      return true;

   assert(def->bit_size == 32 || def->bit_size == 64);
   exec->ssa[def->index] = state->next;
   state->next += NIR_EXEC_WAVESIZE * def->num_components *
                  word_per_comp(def->bit_size);

   return true;
}

static void
create_storage(nir_exec *exec)
{
   nir_function_impl *impl = exec->impl;
   nir_index_ssa_defs(impl);
   exec->ssa = rzalloc_array(exec, uint32_t, impl->ssa_alloc);

   struct storage_mapping_state state = {
      .exec = exec,
      .next = 0,
   };

   /* Registers use their declared component and array sizes. */
   nir_foreach_reg_decl(decl, exec->impl) {
      const unsigned bit_size = nir_intrinsic_bit_size(decl);
      const unsigned words = word_per_comp(bit_size);
      const unsigned ncomp = nir_intrinsic_num_components(decl);
      const unsigned nelem = MAX2(nir_intrinsic_num_array_elems(decl), 1);

      assert(bit_size == 32 || bit_size == 64);
      exec->ssa[decl->def.index] = state.next;
      state.next += NIR_EXEC_WAVESIZE * ncomp * nelem * words;
   }

   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         nir_foreach_def(instr, storage_count_cb, &state);
      }
   }

   exec->storage_size = state.next;
}

static int
type_size(const struct glsl_type *type, bool bindless)
{
   return glsl_count_attribute_slots(type, bindless);
}

static void
optimize_nir(nir_shader *s)
{
   const nir_opt_peephole_select_options peephole_options = {
      .limit = 8,
      .indirect_load_ok = true,
      .expensive_alu_ok = true,
   };

   bool progress;
   do {
      progress = false;
      NIR_PASS(progress, s, nir_opt_copy_prop);
      NIR_PASS(progress, s, nir_opt_remove_phis);
      NIR_PASS(progress, s, nir_opt_dce);
      NIR_PASS(progress, s, nir_opt_dead_cf);
      NIR_PASS(progress, s, nir_opt_cse);
      NIR_PASS(progress, s, nir_opt_peephole_select, &peephole_options);
      NIR_PASS(progress, s, nir_opt_if, nir_opt_if_optimize_phi_true_false);
      NIR_PASS(progress, s, nir_opt_algebraic);
      NIR_PASS(progress, s, nir_opt_constant_folding);
      NIR_PASS(progress, s, nir_opt_loop);
      NIR_PASS(progress, s, nir_opt_dce);
   } while (progress);
}

static void
lower_nir(nir_shader *s, const nir_exec_options *options)
{
   const nir_lower_tex_options tex_options = {
      .lower_txp = ~0u,
   };

   NIR_PASS(_, s, nir_lower_is_helper_invocation);
   NIR_PASS(_, s, nir_lower_continue_constructs);
   NIR_PASS(_, s, nir_lower_halt_to_return);
   NIR_PASS(_, s, nir_lower_returns);

   NIR_PASS(_, s, nir_lower_indirect_derefs_to_if_else_trees,
            nir_var_function_temp | nir_var_shader_temp, UINT_MAX);
   NIR_PASS(_, s, nir_lower_vars_to_ssa);
   NIR_PASS(_, s, nir_lower_system_values);

   NIR_PASS(_, s, nir_lower_samplers);

   NIR_PASS(_, s, nir_lower_tex, &tex_options);
   NIR_PASS(_, s, nir_lower_io,
            nir_var_shader_in | nir_var_shader_out,
            type_size,
            nir_lower_io_use_interpolated_input_intrinsics |
               nir_lower_io_lower_64bit_to_32_new);

   NIR_PASS(_, s, nir_lower_pack);
   if (!options->skip_vec_to_scalar)
      NIR_PASS(_, s, nir_lower_alu_to_scalar, NULL, NULL);

   if (!options->skip_opt)
      optimize_nir(s);

   NIR_PASS(_, s, nir_lower_bool_to_int32);
   NIR_PASS(_, s, nir_convert_to_lcssa, true, true);
   NIR_PASS(_, s, nir_convert_from_ssa, true, false);
}

nir_exec *
nir_exec_create(nir_shader *s,
                nir_exec_callbacks *callbacks,
                void *private_data,
                const nir_exec_options *options)
{
   const nir_exec_options default_options = { 0 };

   if (!options)
      options = &default_options;

   lower_nir(s, options);

   nir_exec *exec = rzalloc(NULL, nir_exec);
   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;

   create_storage(exec);
   return exec;
}

void
nir_exec_destroy(nir_exec *exec)
{
   ralloc_free(exec);
}

nir_exec_state *
nir_exec_create_state(nir_exec *exec)
{
   nir_exec_state *state = rzalloc(NULL, nir_exec_state);
   state->exec = exec;
   state->storage = rzalloc_array(state, uint32_t, exec->storage_size);
   return state;
}

void
nir_exec_destroy_state(nir_exec_state *state)
{
   ralloc_free(state);
}
