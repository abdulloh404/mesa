/*
 * Copyright 2026 Nilton Perim Neto
 * SPDX-License-Identifier: MIT
 */

/*
 * Metal has no public polygon point mode. Lower the geometry shader (the
 * application's or a passthrough built by kk_nir_polygon_passthrough_gs()) so
 * each triangle it emits becomes three one-pixel quads at its vertices, wound
 * like the triangle so Metal natively handles culling, gl_FrontFacing, and
 * two-sided stencil.
 *
 * Clipping against near/far, user clip distances, and cull distances is left
 * to Metal's native hardware clip unit (vertices outside the X/Y clip volume
 * emit degenerate quads so they cannot bleed into edge pixels). Flat outputs
 * take the provoking corner's values, and the triangle's Vulkan depth bias is
 * applied in the shader when depth bias may be enabled. Point size is 1, as
 * polygonModePointSize is not advertised.
 */

#include "kk_private.h"
#include "kk_shader.h"

#include "util/bitset.h"
#include "util/u_dynarray.h"
#include "libkk.h"
#include "nir_builder.h"

struct gs_slot {
   nir_io_semantics sem;
   unsigned base;
   unsigned offset;
   unsigned bit_size;
   unsigned num_components;
   uint8_t mask;
   nir_alu_type types[4];
   bool flat;
   nir_variable *records[3];
};

struct gs_state {
   const struct kk_polygon_key *key;
   BITSET_DECLARE(written, NUM_TOTAL_VARYING_SLOTS);
   struct gs_slot slots[NUM_TOTAL_VARYING_SLOTS];
   nir_variable *count;
   unsigned clip_distances;
   bool unsupported;
};

static bool
gs_gather_output(nir_builder *b, nir_intrinsic_instr *intr, void *data)
{
   struct gs_state *state = data;
   if (intr->intrinsic != nir_intrinsic_store_output)
      return false;

   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);
   nir_def *value = intr->src[0].ssa;
   if (!nir_src_is_const(intr->src[1]) || sem.gs_streams ||
       value->num_components != 1 ||
       (value->bit_size != 16 && value->bit_size != 32)) {
      state->unsupported = true;
      return false;
   }

   unsigned offset = nir_src_as_uint(intr->src[1]);
   unsigned location = sem.location + offset;
   unsigned component = nir_intrinsic_component(intr);
   if (location >= NUM_TOTAL_VARYING_SLOTS || component >= 4) {
      state->unsupported = true;
      return false;
   }

   struct gs_slot *slot = &state->slots[location];
   if (!BITSET_TEST(state->written, location)) {
      BITSET_SET(state->written, location);
      slot->sem = sem;
      slot->base = nir_intrinsic_base(intr);
      slot->offset = offset;
      slot->bit_size = value->bit_size;
      slot->flat = location == VARYING_SLOT_LAYER ||
                   location == VARYING_SLOT_VIEWPORT ||
                   location == VARYING_SLOT_PRIMITIVE_ID ||
                   (location < 64 &&
                    (state->key->flat_outputs & BITFIELD64_BIT(location)));
   } else if (slot->bit_size != value->bit_size) {
      state->unsupported = true;
      return false;
   }

   slot->num_components = MAX2(slot->num_components, component + 1);
   slot->mask |= BITFIELD_BIT(component);
   slot->types[component] = nir_intrinsic_src_type(intr);
   return false;
}

static nir_def *
gs_output_value(nir_builder *b, const struct gs_state *state, unsigned location,
                const struct gs_slot *slot, unsigned c, unsigned rec,
                nir_def *provoking_last)
{
   if (slot->flat) {
      nir_def *first = nir_channel(b, nir_load_var(b, slot->records[0]), c);
      nir_def *last = nir_channel(b, nir_load_var(b, slot->records[2]), c);
      return nir_bcsel(b, provoking_last, last, first);
   }

   /* Cull distances follow clip distances in CLIP_DIST. Reduce over the
    * original triangle so Metal culls all three quads iff every corner is
    * negative. */
   if ((location == VARYING_SLOT_CLIP_DIST0 ||
        location == VARYING_SLOT_CLIP_DIST1) &&
       (location - VARYING_SLOT_CLIP_DIST0) * 4 + c >= state->clip_distances) {
      nir_def *v0 = nir_channel(b, nir_load_var(b, slot->records[0]), c);
      nir_def *v1 = nir_channel(b, nir_load_var(b, slot->records[1]), c);
      nir_def *v2 = nir_channel(b, nir_load_var(b, slot->records[2]), c);
      return nir_fmax(b, v0, nir_fmax(b, v1, v2));
   }

   return nir_channel(b, nir_load_var(b, slot->records[rec]), c);
}

static void
gs_emit_vertex(nir_builder *b, const struct gs_state *state, unsigned rec,
               nir_def *provoking_last, nir_def *pos)
{
   unsigned location;
   BITSET_FOREACH_SET(location, state->written, NUM_TOTAL_VARYING_SLOTS) {
      if (location == VARYING_SLOT_PSIZ)
         continue;
      const struct gs_slot *slot = &state->slots[location];
      u_foreach_bit(c, slot->mask) {
         nir_def *value = location == VARYING_SLOT_POS
                             ? nir_channel(b, pos, c)
                             : gs_output_value(b, state, location, slot, c, rec,
                                               provoking_last);
         nir_store_output(b, value, nir_imm_int(b, slot->offset),
                          .base = slot->base, .component = c,
                          .src_type = slot->types[c],
                          .io_semantics = slot->sem);
      }
   }
   nir_emit_vertex(b, 0);
}

static void
gs_process_triangle(nir_builder *b, struct gs_state *state)
{
   const struct gs_slot *pos_slot = &state->slots[VARYING_SLOT_POS];
   nir_def *count = nir_load_var(b, state->count);
   nir_def *odd = nir_i2b(b, nir_iand_imm(b, count, 1));
   nir_def *provoking_last = nir_i2b(b, nir_load_provoking_last(b));

   nir_def *pos[3];
   for (unsigned i = 0; i < 3; ++i)
      pos[i] = nir_load_var(b, pos_slot->records[i]);

   nir_def *det = kk_polygon_det(b, pos[0], pos[1], pos[2]);
   /* Odd strip triangles swap vertices 1 and 2, negating the determinant */
   nir_def *ccw =
      nir_fgt_imm(b, nir_bcsel(b, odd, nir_fneg(b, det), det), 0.0f);

   nir_def *viewport = nir_imm_int(b, 0);
   if (BITSET_TEST(state->written, VARYING_SLOT_VIEWPORT)) {
      const struct gs_slot *vp_slot = &state->slots[VARYING_SLOT_VIEWPORT];
      nir_def *v0 = nir_channel(b, nir_load_var(b, vp_slot->records[0]), 0);
      nir_def *v2 = nir_channel(b, nir_load_var(b, vp_slot->records[2]), 0);
      viewport = nir_umin(b, nir_bcsel(b, provoking_last, v2, v0),
                          nir_imm_int(b, KK_MAX_VIEWPORTS - 1));
   }

   nir_def *params = nir_load_polygon_params_kk(b);
   nir_def *depths = NULL;
   if (state->key->may_depth_bias) {
      bool lowered = state->key->z_lowered;
      nir_def *emulated = lowered
                             ? nir_load_is_viewport_z_transform_emulated_kk(b)
                             : nir_imm_false(b);
      nir_def *coeff =
         lowered ? nir_imm_float(b, 0.0f) : nir_load_clip_z_coeff(b);
      depths = kk_polygon_biased_z(b, params, viewport, pos[0], pos[1], pos[2],
                                   det, nir_b2i32(b, emulated), coeff);
   }

   for (unsigned i = 0; i < 3; ++i) {
      nir_def *bounds = kk_polygon_quad_bounds(b, params, viewport, pos[i]);
      nir_def *x0 = nir_channel(b, bounds, 0), *y0 = nir_channel(b, bounds, 1);
      nir_def *x1 = nir_channel(b, bounds, 2), *y1 = nir_channel(b, bounds, 3);
      nir_def *z =
         depths ? nir_channel(b, depths, i) : nir_channel(b, pos[i], 2);
      nir_def *w = nir_channel(b, pos[i], 3);

      /* A one-pixel quad as a strip: (-,-) (+,-) (-,+) (+,+) is
       * counter-clockwise; swap the middle two for clockwise */
      nir_def *c0 = nir_vec4(b, x0, y0, z, w);
      nir_def *c1 = nir_vec4(b, x1, y0, z, w);
      nir_def *c2 = nir_vec4(b, x0, y1, z, w);
      nir_def *c3 = nir_vec4(b, x1, y1, z, w);
      gs_emit_vertex(b, state, i, provoking_last, c0);
      gs_emit_vertex(b, state, i, provoking_last, nir_bcsel(b, ccw, c1, c2));
      gs_emit_vertex(b, state, i, provoking_last, nir_bcsel(b, ccw, c2, c1));
      gs_emit_vertex(b, state, i, provoking_last, c3);
      nir_end_primitive(b, 0);
   }
}

static void
gs_lower_store(nir_builder *b, struct gs_state *state,
               nir_intrinsic_instr *intr)
{
   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);
   unsigned location = sem.location + nir_src_as_uint(intr->src[1]);
   unsigned component = nir_intrinsic_component(intr);
   const struct gs_slot *slot = &state->slots[location];
   nir_def *value = nir_vector_insert_imm(
      b, nir_undef(b, slot->num_components, slot->bit_size), intr->src[0].ssa,
      component);
   nir_store_var(b, slot->records[2], value, BITFIELD_BIT(component));
}

static void
gs_lower_emit(nir_builder *b, struct gs_state *state)
{
   nir_def *count = nir_load_var(b, state->count);
   nir_push_if(b, nir_uge_imm(b, count, 2));
   gs_process_triangle(b, state);
   nir_pop_if(b, NULL);

   unsigned location;
   BITSET_FOREACH_SET(location, state->written, NUM_TOTAL_VARYING_SLOTS) {
      const struct gs_slot *slot = &state->slots[location];
      for (unsigned i = 0; i < 2; ++i)
         nir_store_var(b, slot->records[i],
                       nir_load_var(b, slot->records[i + 1]),
                       nir_component_mask(slot->num_components));
   }
   nir_store_var(b, state->count, nir_iadd_imm(b, count, 1), 0x1);
}

bool
kk_nir_lower_gs_polygon(nir_shader *gs, const struct kk_polygon_key *key)
{
   assert(gs->info.stage == MESA_SHADER_GEOMETRY && gs->info.io_lowered);
   if (gs->info.gs.output_primitive != MESA_PRIM_TRIANGLE_STRIP ||
       gs->info.gs.active_stream_mask > 0x1 || gs->info.gs.vertices_out < 3)
      return false;

   NIR_PASS(_, gs, nir_lower_io_to_scalar, nir_var_shader_out, NULL, NULL);
   NIR_PASS(_, gs, nir_opt_constant_folding);

   struct gs_state *state = calloc(1, sizeof(*state));
   if (!state)
      return false;
   state->key = key;
   nir_shader_intrinsics_pass(gs, gs_gather_output, nir_metadata_all, state);
   if (state->unsupported || !BITSET_TEST(state->written, VARYING_SLOT_POS) ||
       state->slots[VARYING_SLOT_POS].bit_size != 32 ||
       state->slots[VARYING_SLOT_POS].num_components != 4) {
      free(state);
      return false;
   }

   nir_function_impl *impl = nir_shader_get_entrypoint(gs);
   unsigned location;
   BITSET_FOREACH_SET(location, state->written, NUM_TOTAL_VARYING_SLOTS) {
      struct gs_slot *slot = &state->slots[location];
      const struct glsl_type *type = glsl_vector_type(
         slot->bit_size == 16 ? GLSL_TYPE_UINT16 : GLSL_TYPE_UINT,
         slot->num_components);
      for (unsigned i = 0; i < 3; ++i)
         slot->records[i] = nir_local_variable_create(impl, type, "record");
   }
   state->count = nir_local_variable_create(impl, glsl_uint_type(), "count");
   state->clip_distances = gs->info.clip_distance_array_size;

   struct util_dynarray intrinsics;
   util_dynarray_init(&intrinsics, NULL);
   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
         if (intr->intrinsic == nir_intrinsic_store_output ||
             intr->intrinsic == nir_intrinsic_emit_vertex ||
             intr->intrinsic == nir_intrinsic_end_primitive)
            util_dynarray_append(&intrinsics, intr);
      }
   }

   nir_builder bld = nir_builder_at(nir_before_impl(impl));
   nir_builder *b = &bld;
   nir_store_var(b, state->count, nir_imm_int(b, 0), 0x1);

   util_dynarray_foreach(&intrinsics, nir_intrinsic_instr *, it) {
      nir_intrinsic_instr *intr = *it;
      b->cursor = nir_before_instr(&intr->instr);
      switch (intr->intrinsic) {
      case nir_intrinsic_store_output:
         gs_lower_store(b, state, intr);
         break;
      case nir_intrinsic_emit_vertex:
         gs_lower_emit(b, state);
         break;
      case nir_intrinsic_end_primitive:
         nir_store_var(b, state->count, nir_imm_int(b, 0), 0x1);
         break;
      default:
         UNREACHABLE("collected above");
      }
      nir_instr_remove(&intr->instr);
   }
   util_dynarray_fini(&intrinsics);

   gs->info.gs.vertices_out = 12u * (gs->info.gs.vertices_out - 2u);
   free(state);

   nir_progress(true, impl, nir_metadata_none);
   NIR_PASS(_, gs, nir_lower_vars_to_ssa);
   bool progress;
   do {
      progress = false;
      NIR_PASS(progress, gs, nir_opt_constant_folding);
      NIR_PASS(progress, gs, nir_opt_dead_cf);
      NIR_PASS(progress, gs, nir_opt_cse);
      NIR_PASS(progress, gs, nir_opt_dce);
   } while (progress);
   nir_shader_gather_info(gs, impl);
   return true;
}

static bool
gather_passthrough_output(nir_builder *b, nir_intrinsic_instr *intr, void *data)
{
   struct poly_passthrough_gs_key *key = data;
   if (intr->intrinsic != nir_intrinsic_store_output ||
       !nir_src_is_const(intr->src[1]))
      return false;

   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);
   unsigned location = sem.location + nir_src_as_uint(intr->src[1]);
   if (location >= 64)
      return false;

   unsigned components =
      nir_intrinsic_component(intr) + intr->src[0].ssa->num_components;
   key->outputs |= BITFIELD64_BIT(location);
   key->output_types[location] = nir_intrinsic_src_type(intr);
   key->output_components[location] =
      MAX2(key->output_components[location], components);
   return false;
}

static bool
store_passthrough_primitive_id(nir_builder *b, nir_intrinsic_instr *intr,
                               UNUSED void *data)
{
   if (intr->intrinsic != nir_intrinsic_emit_vertex)
      return false;

   b->cursor = nir_before_instr(&intr->instr);
   nir_store_output(b, nir_load_primitive_id(b), nir_imm_int(b, 0),
                    .src_type = nir_type_uint32,
                    .io_semantics.location = VARYING_SLOT_PRIMITIVE_ID,
                    .io_semantics.num_slots = 1);
   return true;
}

nir_shader *
kk_nir_polygon_passthrough_gs(const nir_shader *src,
                              const nir_shader_compiler_options *options)
{
   size_t key_size = poly_passthrough_gs_key_size(0);
   struct poly_passthrough_gs_key *key = calloc(1, key_size);
   if (!key)
      return NULL;

   key->prim = MESA_PRIM_TRIANGLES;
   key->clip_distance_array_size = src->info.clip_distance_array_size;
   key->cull_distance_array_size = src->info.cull_distance_array_size;
   nir_shader_intrinsics_pass((nir_shader *)src, gather_passthrough_output,
                              nir_metadata_all, key);

   nir_builder b = nir_builder_init_simple_shader(MESA_SHADER_GEOMETRY, options,
                                                  "kk_polygon");
   poly_nir_passthrough_gs(&b, key);
   free(key);

   nir_shader *gs = b.shader;
   gs->info.io_lowered = true;
   if (!(gs->info.outputs_written & VARYING_BIT_PRIMITIVE_ID))
      nir_shader_intrinsics_pass(gs, store_passthrough_primitive_id,
                                 nir_metadata_control_flow, NULL);
   nir_shader_gather_info(gs, nir_shader_get_entrypoint(gs));
   return gs;
}
