/*
 * Copyright (c) 2014-2024 Broadcom. All Rights Reserved.
 * The term “Broadcom” refers to Broadcom Inc.
 * and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

#include "util/u_helpers.h"
#include "util/u_inlines.h"
#include "util/u_memory.h"
#include "util/u_bitmask.h"
#include "tgsi/tgsi_point_sprite.h"
#include "tgsi/tgsi_dump.h"
#include "tgsi/tgsi_ureg.h"
#include "tgsi/tgsi_parse.h"

#include "compiler/nir/nir.h"
#include "svga_context.h"
#include "svga_shader.h"
#include "svga_tgsi.h"


/**
 * Bind a new GS.  This updates the derived current gs state, not the
 * user-specified GS state.
 */
static void
bind_gs_state(struct svga_context *svga,
              struct svga_geometry_shader *gs)
{
   svga->curr.gs = gs;
   svga->dirty |= SVGA_NEW_GS;
}


/**
 * Return true if the current fragment shader reads gl_PointCoord
 * (TGSI_SEMANTIC_PCOORD).
 */
static bool
svga_fs_reads_pcoord(const struct svga_context *svga)
{
   const struct svga_fragment_shader *fs = svga->curr.fs;
   if (!fs)
      return false;
   for (unsigned i = 0; i < fs->base.tgsi_info.num_inputs; i++) {
      if (fs->base.tgsi_info.input_semantic_name[i] == TGSI_SEMANTIC_PCOORD)
         return true;
   }
   return false;
}

/**
 * emulate_point_sprite searches the shader variants list to see it there is
 * a shader variant with a token string that matches the emulation
 * requirement. It there isn't, then it will use a tgsi utility
 * tgsi_add_point_sprite to transform the original token string to support
 * point sprite. A new geometry shader state will be created with the
 * transformed token string and added to the shader variants list of the
 * original geometry shader. The new geometry shader state will then be
 * bound as the current geometry shader.
 */
static struct svga_shader *
emulate_point_sprite(struct svga_context *svga,
                     struct svga_shader *shader,
                     const struct tgsi_token *tokens)
{
   struct svga_token_key key;
   struct tgsi_token *new_tokens;
   const struct tgsi_token *orig_tokens;
   struct svga_geometry_shader *orig_gs = (struct svga_geometry_shader *)shader;
   struct svga_geometry_shader *gs = NULL;
   struct svga_stream_output *streamout = NULL;
   int pos_out_index = -1;
   int aa_point_coord_index = -1;
   struct pipe_screen *screen = svga->pipe.screen;
   bool has_texcoord_semantic =
      screen->caps.tgsi_texcoord;

   assert(tokens != NULL);

   orig_tokens = tokens;

   /* Create a token key */
   memset(&key, 0, sizeof key);
   key.gs.writes_psize = 1;
   key.gs.sprite_coord_enable = svga->curr.rast->templ.sprite_coord_enable;
   if (has_texcoord_semantic || svga_fs_reads_pcoord(svga))
      key.gs.sprite_coord_enable |= 0x1;   /* For TGSI_SEMANTIC_PCOORD */

   key.gs.sprite_origin_upper_left =
      !(svga->curr.rast->templ.sprite_coord_mode == PIPE_SPRITE_COORD_LOWER_LEFT);

   key.gs.aa_point = svga->curr.rast->templ.point_smooth;

   if (orig_gs) {

      /* Check if the original geometry shader has stream output and
       * if position is one of the outputs.
       */
      streamout = orig_gs->base.stream_output;
      if (streamout) {
         pos_out_index = streamout->pos_out_index;
         key.gs.point_pos_stream_out = pos_out_index != -1;
      }

      /* Search the shader lists to see if there is a variant that matches
       * this token key.
       */
      gs = (struct svga_geometry_shader *)
              svga_search_shader_token_key(&orig_gs->base, &key);
   }

   /* If there isn't, then call the tgsi utility tgsi_add_point_sprite
    * to transform the original tokens to support point sprite.
    * Flip the sprite origin as SVGA3D device only supports an
    * upper-left origin.
    */
   if (!gs) {
      new_tokens = tgsi_add_point_sprite(orig_tokens,
                                         key.gs.sprite_coord_enable,
                                         key.gs.sprite_origin_upper_left,
                                         key.gs.point_pos_stream_out,
                                         has_texcoord_semantic,
                                         key.gs.aa_point ?
                                            &aa_point_coord_index : NULL);

      if (!new_tokens) {
         /* if no new tokens are generated for whatever reason, just return */
         return NULL;
      }

      if (0) {
         debug_printf("Before tgsi_add_point_sprite ---------------\n");
         tgsi_dump(orig_tokens, 0);
         debug_printf("After tgsi_add_point_sprite --------------\n");
         tgsi_dump(new_tokens, 0);
      }

      struct pipe_stream_output_info so = {0};
      if (streamout) {
         so = streamout->info;
         /* The tgsi_add_point_sprite utility adds an extra output
          * for the original point position for stream output purpose.
          * We need to replace the position output register index in the
          * stream output declaration with the new register index.
          */
         if (pos_out_index != -1) {
            assert(orig_gs != NULL);
            so.output[pos_out_index].register_index =
               orig_gs->base.tgsi_info.num_outputs;
         }
      }

      /* Create a new geometry shader state with the new tokens */
      gs = (struct svga_geometry_shader *)
         svga_create_shader_from_tgsi_tokens(svga, MESA_SHADER_GEOMETRY,
                                             new_tokens, &so,
                                             sizeof(struct svga_geometry_shader));
      if (!gs) {
         return NULL;
      }

      gs->wide_point = true;
      gs->aa_point_coord_index = aa_point_coord_index;
      gs->base.token_key = key;
      gs->base.parent = &orig_gs->base;
      gs->base.next = NULL;

      /* Add the new geometry shader to the head of the shader list
       * pointed to by the original geometry shader.
       */
      if (orig_gs) {
         gs->base.next = orig_gs->base.next;
         orig_gs->base.next = &gs->base;
      }
   }

   /* Bind the new geometry shader state */
   bind_gs_state(svga, gs);

   return &gs->base;
}

static struct svga_geometry_shader *
make_geometry_passthrough_shader(struct svga_context *svga,
                                 unsigned num_attribs,
                                 const uint8_t *semantic_names,
                                 const uint8_t *semantic_indexes)
{
   static const unsigned zero[4] = {0, 0, 0, 0};

   struct ureg_program *ureg;
   struct ureg_dst dst[PIPE_MAX_SHADER_OUTPUTS];
   struct ureg_src src[PIPE_MAX_SHADER_INPUTS];
   struct ureg_src imm;

   unsigned i;

   ureg = ureg_create(MESA_SHADER_GEOMETRY);
   if (!ureg)
      return NULL;

   ureg_property(ureg, TGSI_PROPERTY_GS_INPUT_PRIM, MESA_PRIM_POINTS);
   ureg_property(ureg, TGSI_PROPERTY_GS_OUTPUT_PRIM, MESA_PRIM_POINTS);
   ureg_property(ureg, TGSI_PROPERTY_GS_MAX_OUTPUT_VERTICES, 1);
   ureg_property(ureg, TGSI_PROPERTY_GS_INVOCATIONS, 1);
   imm = ureg_DECL_immediate_uint(ureg, zero, 4);

   /**
    * Loop over all the attribs and declare the corresponding
    * declarations in the geometry shader
    */
   for (i = 0; i < num_attribs; i++) {
      src[i] = ureg_DECL_input(ureg, semantic_names[i],
                               semantic_indexes[i], 0, 1);
      src[i] = ureg_src_dimension(src[i], 0);
      dst[i] = ureg_DECL_output(ureg, semantic_names[i], semantic_indexes[i]);
   }

   /* MOV dst[i] src[i] */
   for (i = 0; i < num_attribs; i++) {
      ureg_MOV(ureg, dst[i], src[i]);
   }

   /* EMIT IMM[0] */
   ureg_insn(ureg, TGSI_OPCODE_EMIT, NULL, 0, &imm, 1, 0);

   /* END */
   ureg_END(ureg);

   const struct tgsi_token *tokens = ureg_finalize(ureg);
   if (!tokens) {
      ureg_destroy(ureg);
      return NULL;
   }

   const struct pipe_stream_output_info so = {0};
   struct svga_shader *shader =
      svga_create_shader_from_tgsi_tokens(svga, MESA_SHADER_GEOMETRY,
                                          tgsi_dup_tokens(tokens), &so,
                                          sizeof(struct svga_geometry_shader));
   ureg_destroy(ureg);

   return (struct svga_geometry_shader *)shader;
}

/**
 * Generate a geometry shader that emits a wide point by drawing a quad.
 * This function first creates a passthrough geometry shader and then
 * calls emulate_point_sprite() to transform the geometry shader to
 * support point sprite.
 */
static struct svga_shader *
add_point_sprite_shader(struct svga_context *svga)
{
   struct svga_vertex_shader *vs = svga->curr.vs;
   struct svga_geometry_shader *orig_gs = vs->gs;
   struct svga_geometry_shader *new_gs;
   const struct tgsi_token *tokens;

   if (orig_gs == NULL) {

      /* If this is the first time adding a geometry shader to this
       * vertex shader to support point sprite, then create
       * a passthrough geometry shader first.
       */
      orig_gs = make_geometry_passthrough_shader(
                      svga, vs->base.tgsi_info.num_outputs,
                      vs->base.tgsi_info.output_semantic_name,
                      vs->base.tgsi_info.output_semantic_index);

      if (!orig_gs)
         return NULL;
   }
   else {
      if (orig_gs->base.parent)
         orig_gs = (struct svga_geometry_shader *)orig_gs->base.parent;
   }
   tokens = orig_gs->base.tokens;

   /* Call emulate_point_sprite to find or create a transformed
    * geometry shader for supporting point sprite.
    */
   new_gs = (struct svga_geometry_shader *)
               emulate_point_sprite(svga, &orig_gs->base, tokens);

   /* If this is the first time creating a geometry shader to
    * support vertex point size, then add the new geometry shader
    * to the vertex shader.
    */
   if (vs->gs == NULL) {
      vs->gs = new_gs;
   }

   return &new_gs->base;
}


/**
 * The NIR counterpart of add_point_sprite_shader(): with no geometry
 * shader bound, wide points need one to turn each point into a quad.
 * Create a passthrough geometry shader from the vertex shader's outputs,
 * flagged as drawing wide points so that svga_nir_lower_psize() expands
 * it when it is compiled. It is kept on the vertex shader, like the
 * TGSI one, and freed with it.
 */
static struct svga_geometry_shader *
add_nir_point_sprite_shader(struct svga_context *svga)
{
   struct svga_vertex_shader *vs = svga->curr.vs;

   if (vs->gs == NULL) {
      const nir_shader *vs_nir = vs->base.nir;
      struct pipe_shader_state templ = {0};

      templ.type = PIPE_SHADER_IR_NIR;
      templ.ir.nir = nir_create_passthrough_gs(vs_nir->options, vs_nir,
                                               MESA_PRIM_POINTS,
                                               MESA_PRIM_POINTS,
                                               false, false, false);
      if (templ.ir.nir == NULL)
         return NULL;

      /* svga_nir_lower_psize() fills in point coordinates only in the
       * texcoord outputs the geometry shader already has, and the
       * fragment shader reads gl_PointCoord as texcoord 0. As with
       * add_point_sprite_shader(), always have one: the shader info the
       * linkage with the fragment shader is built from comes from here.
       */
      nir_shader *gs_nir = templ.ir.nir;
      bool has_tex0 = false;

      nir_foreach_shader_out_variable(var, gs_nir) {
         if (var->data.location == VARYING_SLOT_TEX0)
            has_tex0 = true;
      }

      if (!has_tex0) {
         unsigned slot = 0;

         nir_foreach_shader_out_variable(var, gs_nir) {
            slot = MAX2(slot, var->data.driver_location +
                              glsl_count_attribute_slots(var->type, false));
         }

         nir_variable *var =
            nir_variable_create(gs_nir, nir_var_shader_out,
                                glsl_vec4_type(), "point_coord");
         var->data.location = VARYING_SLOT_TEX0;
         var->data.driver_location = slot;
         gs_nir->num_outputs = MAX2(gs_nir->num_outputs, slot + 1);
         gs_nir->info.outputs_written |= VARYING_BIT_TEX0;
      }

      vs->gs = (struct svga_geometry_shader *)
         svga->pipe.create_gs_state(&svga->pipe, &templ);
      if (vs->gs == NULL)
         return NULL;

      vs->gs->wide_point = true;
      vs->gs->aa_point_coord_index = 0;   /* texcoord 0, like TGSI */
   }

   return vs->gs;
}


/* update_tgsi_transform provides a hook to transform a shader if needed.
 */
static enum pipe_error
update_tgsi_transform(struct svga_context *svga, uint64_t dirty)
{
   struct svga_geometry_shader *gs = svga->curr.user_gs;   /* current gs */
   struct svga_vertex_shader *vs = svga->curr.vs;     /* currently bound vs */
   struct svga_fragment_shader *fs = svga->curr.fs;   /* currently bound fs */
   struct svga_shader *orig_gs;                       /* original gs */
   struct svga_shader *new_gs;                        /* new gs */

   assert(svga_have_vgpu10(svga));

   if (svga_screen(svga->pipe.screen)->debug.nir) {
      /* Every transform below rewrites TGSI tokens, which a shader
       * compiled from NIR does not carry. The geometry shader still has
       * to be bound, though: bind_gs_state() is the only thing that ever
       * writes svga->curr.gs, so skipping it outright leaves the derived
       * shader null and emit_hw_gs() asserts as soon as an application
       * binds one.
       *
       * The user's own shader is the right one to bind here. Wide points
       * in an existing geometry shader are handled by
       * svga_nir_lower_psize() during compilation instead of by
       * emulate_point_sprite() here; the case with no geometry shader at
       * all is covered by a NIR passthrough geometry shader, see
       * add_nir_point_sprite_shader().
       */
      struct svga_geometry_shader *bind = svga->curr.user_gs;

      if (svga->curr.reduced_prim == MESA_PRIM_POINTS && gs == NULL &&
          vs && vs->base.nir && !vs->base.stream_output &&
          (svga->curr.rast->pointsize > 1.0 ||
           vs->base.info.writes_psize ||
           (fs && fs->base.info.uses_pcoord))) {
         struct svga_geometry_shader *point_gs =
            add_nir_point_sprite_shader(svga);

         if (point_gs)
            bind = point_gs;
      }

      if (svga->curr.gs != bind)
         bind_gs_state(svga, bind);

      return PIPE_OK;
   }

   if (svga->curr.reduced_prim == MESA_PRIM_POINTS) {
      /* If the current prim type is POINTS and the current geometry shader
       * emits wide points, transform the shader to emulate wide points using
       * quads. NOTE: we don't do emulation of wide points in GS when
       * transform feedback is enabled.
       */
      if (gs != NULL && !gs->base.stream_output &&
          (gs->base.tgsi_info.writes_psize || gs->wide_point)) {
         orig_gs = gs->base.parent ? gs->base.parent : &gs->base;
         new_gs = emulate_point_sprite(svga, orig_gs, orig_gs->tokens);
      }

      /* If there is not an active geometry shader and the current vertex
       * shader emits wide point then create a new geometry shader to emulate
       * wide point.
       */
      else if (gs == NULL && !vs->base.stream_output &&
               (svga->curr.rast->pointsize > 1.0 ||
                vs->base.tgsi_info.writes_psize ||
                svga_fs_reads_pcoord(svga))) {
         new_gs = add_point_sprite_shader(svga);
      }
      else {
         /* use the user's GS */
         bind_gs_state(svga, svga->curr.user_gs);
      }
   }
   else if (svga->curr.gs != svga->curr.user_gs) {
      /* If current primitive type is not POINTS, then make sure
       * we don't bind to any of the generated geometry shader
       */
      bind_gs_state(svga, svga->curr.user_gs);
   }
   (void) new_gs;    /* silence the unused var warning */

   return PIPE_OK;
}

struct svga_tracked_state svga_need_tgsi_transform =
{
   "transform shader for optimization",
   (SVGA_NEW_VS |
    SVGA_NEW_FS |
    SVGA_NEW_GS |
    SVGA_NEW_REDUCED_PRIMITIVE |
    SVGA_NEW_RAST),
   update_tgsi_transform
};
