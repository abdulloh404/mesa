/* SPDX-License-Identifier: MIT */

#include "nir_opt_varyings_test.h"

#include <utility>
#include <vector>

namespace {

class nir_opt_varyings_test_compaction : public nir_opt_varyings_test {
 protected:
   nir_opt_varyings_test_compaction()
   {
      options.io_options = (nir_io_options)(nir_io_compaction_preserves_fs_input_vectors |
                                            nir_io_compaction_aligns_texture_sources);
      create_shaders(MESA_SHADER_VERTEX, MESA_SHADER_FRAGMENT);
   }

   nir_def *input(unsigned slot, unsigned comp, unsigned interp = INTERP_PERSP_PIXEL,
                  nir_alu_type type = nir_type_float32)
   {
      /* Use distinct vertex inputs so the pass doesn't deduplicate the stores. */
      unsigned index = inputs.size();
      nir_def *value = load_input(b1, (gl_varying_slot)(index / 4), index % 4,
                                  type, 0, INTERP_FLAT);
      nir_intrinsic_instr *store = store_output(b1, (gl_varying_slot)slot, comp,
                                                type, value, 0, false);
      nir_def *load = load_input(b2, (gl_varying_slot)slot, comp,
                                 type, 0, interp);

      inputs.push_back({ load, store });
      return load;
   }

   nir_def *texture(nir_def *coord, nir_def *projector = nullptr)
   {
      nir_tex_instr *tex = nir_tex_instr_create(b2->shader, projector ? 2 : 1);
      tex->op = nir_texop_tex;
      tex->sampler_dim = GLSL_SAMPLER_DIM_2D;
      tex->dest_type = nir_type_float32;
      tex->coord_components = coord->num_components;
      tex->src[0] = nir_tex_src_for_ssa(nir_tex_src_coord, coord);
      if (projector)
         tex->src[1] = nir_tex_src_for_ssa(nir_tex_src_projector, projector);

      nir_def_init(&tex->instr, &tex->def, 4, 32);
      nir_builder_instr_insert(b2, &tex->instr);
      return &tex->def;
   }

   void output(nir_def *value)
   {
      nir_intrinsic_instr *store = nir_store_output(b2, value, nir_imm_int(b2, 0));
      nir_intrinsic_set_src_type(store, nir_type_float32);
      nir_io_semantics sem = {};
      sem.location = FRAG_RESULT_DATA0;
      sem.num_slots = 1;
      nir_intrinsic_set_io_semantics(store, sem);
   }

   unsigned location(nir_def *value)
   {
      return nir_intrinsic_io_semantics(nir_def_as_intrinsic(value)).location;
   }

   unsigned component(nir_def *value)
   {
      return nir_intrinsic_component(nir_def_as_intrinsic(value));
   }

   void check_linkage(unsigned max_fs_inputs)
   {
      opt_varyings(max_fs_inputs);

      for (auto [load, store] : inputs) {
         ASSERT_TRUE(shader_contains_def(b2, load));
         EXPECT_EQ(location(load), nir_intrinsic_io_semantics(store).location);
         EXPECT_EQ(component(load), nir_intrinsic_component(store));
      }
   }

   std::vector<std::pair<nir_def *, nir_intrinsic_instr *>> inputs;
};

TEST_F(nir_opt_varyings_test_compaction, keep_slot_count)
{
   nir_def *coords[3][2];
   nir_def *result = nir_imm_vec4(b2, 0, 0, 0, 0);
   for (unsigned i = 0; i < 3; i++) {
      for (unsigned c = 0; c < 2; c++)
         coords[i][c] = input(VARYING_SLOT_VAR0 + i, c);

      result = nir_fadd(b2, result, texture(nir_vec2(b2, coords[i][0], coords[i][1])));
   }
   output(result);

   /* Two pairs can start at x. Scalar packing puts the third pair in zw. */
   check_linkage(2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 2);

   unsigned aligned = 0;
   for (unsigned i = 0; i < 3; i++) {
      aligned += location(coords[i][0]) == location(coords[i][1]) &&
                 component(coords[i][0]) == 0 && component(coords[i][1]) == 1;
   }
   EXPECT_EQ(aligned, 2);
}

TEST_F(nir_opt_varyings_test_compaction, use_extra_slot_for_texture_coords)
{
   nir_def *coords[3][2];
   nir_def *result = nir_imm_vec4(b2, 0, 0, 0, 0);
   for (unsigned i = 0; i < 3; i++) {
      for (unsigned c = 0; c < 2; c++)
         coords[i][c] = input(VARYING_SLOT_VAR0 + i, c);

      result = nir_fadd(b2, result, texture(nir_vec2(b2, coords[i][0], coords[i][1])));
   }
   output(result);

   check_linkage(3);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 3);
   for (unsigned i = 0; i < 3; i++) {
      EXPECT_EQ(location(coords[i][0]), location(coords[i][1]));
      EXPECT_EQ(component(coords[i][0]), 0);
      EXPECT_EQ(component(coords[i][1]), 1);
   }
}

TEST_F(nir_opt_varyings_test_compaction, projector_in_w)
{
   nir_def *a = input(VARYING_SLOT_VAR0, 0);
   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *v = input(VARYING_SLOT_VAR1, 1);
   nir_def *q = input(VARYING_SLOT_VAR2, 0);
   output(nir_fmul(b2, texture(nir_vec2(b2, u, v), q), a));

   check_linkage(1);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_EQ(component(u), 0);
   EXPECT_EQ(component(v), 1);
   EXPECT_EQ(component(q), 3);
   EXPECT_EQ(component(a), 2);
}

TEST_F(nir_opt_varyings_test_compaction, coords_with_flat_projector)
{
   nir_def *u = input(VARYING_SLOT_VAR0, 0);
   nir_def *a = input(VARYING_SLOT_VAR0, 1);
   nir_def *v = input(VARYING_SLOT_VAR0, 2);
   nir_def *q = input(VARYING_SLOT_VAR1, 0, INTERP_FLAT);
   output(nir_fmul(b2, texture(nir_vec2(b2, u, v), q), a));

   check_linkage(2);
   EXPECT_EQ(location(u), location(v));
   EXPECT_NE(location(u), location(q));
   EXPECT_EQ(component(u), 0);
   EXPECT_EQ(component(v), 1);
}

TEST_F(nir_opt_varyings_test_compaction, vec3_before_texture_pairs)
{
   nir_def *u = input(VARYING_SLOT_VAR0, 0);
   nir_def *v = input(VARYING_SLOT_VAR0, 1);
   nir_def *s = input(VARYING_SLOT_VAR1, 0);
   nir_def *t = input(VARYING_SLOT_VAR1, 1);
   nir_def *r = input(VARYING_SLOT_VAR2, 0);
   nir_def *g = input(VARYING_SLOT_VAR2, 1);
   nir_def *b = input(VARYING_SLOT_VAR2, 2);

   nir_def *samples = nir_fadd(b2, texture(nir_vec2(b2, u, v)),
                               texture(nir_vec2(b2, s, t)));
   output(nir_fmul(b2, nir_channels(b2, samples, 0x7), nir_vec3(b2, r, g, b)));

   check_linkage(2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 2);
   EXPECT_EQ(location(r), location(g));
   EXPECT_EQ(location(r), location(b));
   EXPECT_EQ(component(r), 0);
   EXPECT_EQ(component(g), 1);
   EXPECT_EQ(component(b), 2);
}

TEST_F(nir_opt_varyings_test_compaction, texture_pairs_in_one_slot)
{
   options.io_options = nir_io_compaction_preserves_fs_input_vectors;
   nir_def *u = input(VARYING_SLOT_VAR0, 0);
   nir_def *v = input(VARYING_SLOT_VAR1, 0);
   nir_def *s = input(VARYING_SLOT_VAR2, 0);
   nir_def *t = input(VARYING_SLOT_VAR3, 0);
   output(nir_fadd(b2, texture(nir_vec2(b2, u, v)),
                   texture(nir_vec2(b2, s, t))));

   check_linkage(2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_EQ(component(u), 0);
   EXPECT_EQ(component(v), 1);
   EXPECT_EQ(component(s), 2);
   EXPECT_EQ(component(t), 3);
}

TEST_F(nir_opt_varyings_test_compaction, separate_interpolation)
{
   nir_def *u = input(VARYING_SLOT_VAR0, 0);
   nir_def *v = input(VARYING_SLOT_VAR1, 0, INTERP_LINEAR_PIXEL);
   output(texture(nir_vec2(b2, u, v)));

   check_linkage(2);
   EXPECT_NE(location(u), location(v));
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 2);
}

TEST_F(nir_opt_varyings_test_compaction, reserve_flat_slot)
{
   nir_def *coords[4][2];
   nir_def *flat = input(VARYING_SLOT_VAR2, 0, INTERP_FLAT);
   nir_def *result = flat;
   for (unsigned i = 0; i < 4; i++) {
      for (unsigned c = 0; c < 2; c++)
         coords[i][c] = input(VARYING_SLOT_VAR0 + i / 2, i % 2 * 2 + c);

      result = nir_fadd(b2, result, texture(nir_vec2(b2, coords[i][0], coords[i][1])));
   }
   output(result);

   /* Three pairs can start at x while leaving a slot for the flat input. */
   check_linkage(4);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 4);

   unsigned aligned = 0;
   for (auto &pair : coords) {
      EXPECT_NE(location(pair[0]), location(flat));
      EXPECT_EQ(location(pair[0]), location(pair[1]));
      EXPECT_EQ(component(pair[1]), component(pair[0]) + 1);
      aligned += component(pair[0]) == 0;
   }
   EXPECT_EQ(aligned, 3);
}

TEST_F(nir_opt_varyings_test_compaction, overlapping_groups)
{
   nir_def *x = input(VARYING_SLOT_VAR0, 0);
   nir_def *y = input(VARYING_SLOT_VAR1, 0);
   nir_def *z = input(VARYING_SLOT_VAR2, 0);
   output(nir_fadd(b2, texture(nir_vec2(b2, x, y)),
                   texture(nir_vec2(b2, y, z))));

   check_linkage(2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_NE(component(x), component(y));
   EXPECT_NE(component(x), component(z));
   EXPECT_NE(component(y), component(z));
}

TEST_F(nir_opt_varyings_test_compaction, repeated_coordinate)
{
   nir_def *x = input(VARYING_SLOT_VAR0, 0);
   nir_def *y = input(VARYING_SLOT_VAR1, 0);
   output(nir_fmul(b2, texture(nir_vec2(b2, y, y)), x));

   check_linkage(1);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_NE(component(x), component(y));
}

TEST_F(nir_opt_varyings_test_compaction, deduplicated_input)
{
   nir_def *a = input(VARYING_SLOT_VAR0, 0);
   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *v = input(VARYING_SLOT_VAR2, 0);

   nir_intrinsic_instr *duplicate_store =
      store_output(b1, VARYING_SLOT_VAR3, 0, nir_type_float32,
                   nir_get_io_data_src(inputs[1].second)->ssa, 0, false);
   nir_def *duplicate = load_input(b2, VARYING_SLOT_VAR3, 0,
                                   nir_type_float32, 0, INTERP_PERSP_PIXEL);
   output(nir_fmul(b2, texture(nir_vec2(b2, duplicate, v)), nir_fmul(b2, a, u)));

   check_linkage(1);
   EXPECT_FALSE(shader_contains_instr(b1, &duplicate_store->instr));
   EXPECT_FALSE(shader_contains_def(b2, duplicate));

   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_EQ(location(u), location(v));
   EXPECT_EQ(component(u), 0);
   EXPECT_EQ(component(v), 1);
   EXPECT_EQ(component(a), 2);
}

TEST_F(nir_opt_varyings_test_compaction, input_from_code_motion)
{
   nir_def *a = input(VARYING_SLOT_VAR0, 0);
   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *b = input(VARYING_SLOT_VAR2, 0);
   nir_def *f = input(VARYING_SLOT_VAR3, 0);
   nir_def *sample = texture(nir_vec2(b2, nir_fadd(b2, a, b), u));
   output(nir_fmul(b2, sample, f));

   opt_varyings(1);
   EXPECT_TRUE(shader_contains_alu_op(b1, nir_op_fadd, 32));
   EXPECT_FALSE(shader_contains_alu_op(b2, nir_op_fadd, 32));

   /* The sum from the VS should be packed next to u. */
   ASSERT_TRUE(shader_contains_def(b2, sample));
   nir_tex_instr *tex = nir_instr_as_tex(nir_def_instr(sample));
   nir_scalar sum = nir_scalar_chase_movs(nir_get_scalar(tex->src[0].src.ssa, 0));
   ASSERT_EQ(nir_def_instr(sum.def)->type, nir_instr_type_intrinsic);
   EXPECT_EQ(location(sum.def), nir_intrinsic_io_semantics(inputs[0].second).location);
   EXPECT_EQ(component(sum.def), nir_intrinsic_component(inputs[0].second));
   EXPECT_EQ(location(sum.def), location(u));
   EXPECT_EQ(component(sum.def), 0);
   EXPECT_EQ(component(u), 1);
   EXPECT_EQ(component(f), 2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
}

TEST_F(nir_opt_varyings_test_compaction, convergent_input_fills_hole)
{
   options.varying_expression_max_cost = NULL; /* don't propagate uniforms */
   nir_def *uniform = load_uniform(b1, 32, 0);
   nir_def *a = input(VARYING_SLOT_VAR0, 0);
   nir_src_rewrite(nir_get_io_data_src(inputs[0].second), uniform);

   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *v = input(VARYING_SLOT_VAR2, 0);
   output(nir_fadd(b2, texture(nir_vec2(b2, u, v)), a));

   check_linkage(1);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 1);
   EXPECT_EQ(location(a), location(u));
   EXPECT_EQ(location(u), location(v));
   EXPECT_EQ(component(u), 0);
   EXPECT_EQ(component(v), 1);
   EXPECT_EQ(component(a), 2);
}

TEST_F(nir_opt_varyings_test_compaction, keep_color_slots)
{
   nir_def *u = input(VARYING_SLOT_VAR0, 0);
   nir_def *v = input(VARYING_SLOT_VAR1, 0);
   nir_def *color = input(VARYING_SLOT_COL0, 0, INTERP_COLOR_PIXEL);
   output(nir_fmul(b2, texture(nir_vec2(b2, u, v)), color));

   check_linkage(1);
   EXPECT_EQ(location(color), VARYING_SLOT_COL0);
   EXPECT_EQ(location(u), location(v));
   EXPECT_NE(location(u), location(color));
}

TEST_F(nir_opt_varyings_test_compaction, mixed_bit_sizes)
{
   options.io_options = (nir_io_options)(options.io_options | nir_io_16bit_input_output_support);
   nir_def *v = input(VARYING_SLOT_VAR0, 0);
   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *sample = texture(nir_vec2(b2, u, v));
   nir_def *s = input(VARYING_SLOT_VAR2, 0, INTERP_PERSP_PIXEL, nir_type_float16);
   nir_def *t = input(VARYING_SLOT_VAR3, 0, INTERP_PERSP_PIXEL, nir_type_float16);
   output(nir_fadd(b2, sample, texture(nir_vec2(b2, s, t))));

   check_linkage(2);

   /* Scalar packing keeps v before u despite the texture coordinate order. */
   EXPECT_EQ(component(v), 0);
   EXPECT_EQ(component(u), 1);
   EXPECT_EQ(location(u), location(v));
   EXPECT_EQ(location(s), location(t));
   EXPECT_NE(location(u), location(s));
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 2);
}

TEST_F(nir_opt_varyings_test_compaction, disabled)
{
   options.io_options = (nir_io_options)0;
   nir_def *a = input(VARYING_SLOT_VAR0, 0);
   nir_def *u = input(VARYING_SLOT_VAR1, 0);
   nir_def *v = input(VARYING_SLOT_VAR1, 1);
   output(nir_fmul(b2, texture(nir_vec2(b2, u, v)), a));

   check_linkage(1);
   EXPECT_EQ(component(a), 0);
   EXPECT_EQ(component(u), 1);
   EXPECT_EQ(component(v), 2);
}

TEST_F(nir_opt_varyings_test_compaction, indirect_inputs)
{
   for (unsigned i = 0; i < 2; i++) {
      nir_def *value = load_input(b1, (gl_varying_slot)(8 + i), 0,
                                  nir_type_float32, 0, INTERP_FLAT);
      store_output(b1, (gl_varying_slot)(VARYING_SLOT_VAR0 + i), 0,
                   nir_type_float32, value, 0, false);
   }

   nir_def *index = nir_iand_imm(b2, nir_f2i32(b2, nir_channel(b2, nir_load_frag_coord(b2), 0)), 1);
   nir_def *array = load_input(b2, VARYING_SLOT_VAR0, 0,
                               nir_type_float32, 0, INTERP_PERSP_PIXEL);
   nir_intrinsic_instr *load = nir_def_as_intrinsic(array);
   nir_io_semantics sem = nir_intrinsic_io_semantics(load);
   sem.num_slots = 2;
   nir_intrinsic_set_io_semantics(load, sem);
   nir_src_rewrite(nir_get_io_offset_src(load), index);

   nir_def *u = input(VARYING_SLOT_VAR2, 0);
   nir_def *v = input(VARYING_SLOT_VAR3, 0);
   output(nir_fmul(b2, texture(nir_vec2(b2, u, v)), array));

   /* The indirect array occupies x in both slots. Pack u and v around it. */
   check_linkage(2);
   EXPECT_EQ(location(array), VARYING_SLOT_VAR0);
   EXPECT_EQ(component(array), 0);
   EXPECT_EQ(nir_intrinsic_io_semantics(load).num_slots, 2);
   EXPECT_EQ(location(u), VARYING_SLOT_VAR0);
   EXPECT_EQ(location(v), VARYING_SLOT_VAR0);
   EXPECT_EQ(component(u), 1);
   EXPECT_EQ(component(v), 2);
   EXPECT_EQ(util_bitcount64(b2->shader->info.inputs_read), 2);
}

} /* namespace */
