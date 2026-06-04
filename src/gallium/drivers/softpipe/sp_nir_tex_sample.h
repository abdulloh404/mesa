/**************************************************************************
 * 
 * Copyright 2007 VMware, Inc.
 * All Rights Reserved.
 * Copyright 2010 VMware, Inc.  All rights reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 * 
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 * 
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL VMWARE AND/OR ITS SUPPLIERS BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 * 
 **************************************************************************/

#ifndef SP_NIR_TEX_SAMPLE_H
#define SP_NIR_TEX_SAMPLE_H


#include "pipe/p_state.h"
#include "nir_exec.h"


struct sp_sampler_view;
struct sp_sampler;

typedef void (*wrap_nearest_func)(float s,
                                  unsigned size,
                                  int offset,
                                  int *icoord);

typedef void (*wrap_linear_func)(float s, 
                                 unsigned size,
                                 int offset,
                                 int *icoord0,
                                 int *icoord1,
                                 float *w);

typedef float (*compute_lambda_func)(const struct sp_sampler_view *sp_sview,
                                     const float s[NIR_EXEC_WAVESIZE],
                                     const float t[NIR_EXEC_WAVESIZE],
                                     const float p[NIR_EXEC_WAVESIZE]);

typedef float (*compute_lambda_from_grad_func)(const struct sp_sampler_view *sp_sview,
                                               const float derivs[3][2][NIR_EXEC_WAVESIZE],
                                               uint quad);

struct img_filter_args {
   float s;
   float t;
   float p;
   unsigned level;
   unsigned face_id;
   const int8_t *offset;
   bool gather_only;
   int gather_comp;
};

typedef void (*img_filter_func)(const struct sp_sampler_view *sp_sview,
                                const struct sp_sampler *sp_samp,
                                const struct img_filter_args *args,
                                float *rgba);

/* How a texture op derives its LOD.  softpipe-native: the nir_exec backend
 * dispatches per texop and selects the mode directly, so the sampler core does
 * not re-group on TGSI's sampler-control enum.  The TGSI image/GS adapter maps
 * tgsi_sampler_control onto this. */
enum sp_lod_mode {
   SP_LOD_NONE,       /* implicit lambda from coordinate derivatives */
   SP_LOD_ZERO,       /* lambda forced to 0 */
   SP_LOD_BIAS,       /* implicit lambda + bias */
   SP_LOD_EXPLICIT,   /* explicit lod */
   SP_LOD_DERIVS,     /* lambda from explicit ddx/ddy */
   SP_LOD_GATHER,     /* textureGather (tg4) */
};

struct filter_args {
   enum sp_lod_mode control;
   const int8_t (*offset)[3];
   const uint *faces;
};

typedef void (*mip_filter_func)(const struct sp_sampler_view *sp_sview,
                                const struct sp_sampler *sp_samp,
                                img_filter_func min_filter,
                                img_filter_func mag_filter,
                                const float s[NIR_EXEC_WAVESIZE],
                                const float t[NIR_EXEC_WAVESIZE],
                                const float p[NIR_EXEC_WAVESIZE],
                                int gather_comp,
                                const float lod[NIR_EXEC_WAVESIZE],
                                const struct filter_args *args,
                                float rgba[NIR_EXEC_NUM_CHANNELS][NIR_EXEC_WAVESIZE]);


typedef void (*mip_level_func)(const struct sp_sampler_view *sp_sview,
                               const struct sp_sampler *sp_samp,
                               const float lod[NIR_EXEC_WAVESIZE],
                               float level[NIR_EXEC_WAVESIZE]);

typedef void (*fetch_func)(struct sp_sampler_view *sp_sview,
                           const int i[NIR_EXEC_WAVESIZE],
                           const int j[NIR_EXEC_WAVESIZE], const int k[NIR_EXEC_WAVESIZE],
                           const int lod[NIR_EXEC_WAVESIZE], const int8_t offset[3],
                           float rgba[NIR_EXEC_NUM_CHANNELS][NIR_EXEC_WAVESIZE]);


struct sp_sampler_view
{
   struct pipe_sampler_view base;

   /* For sp_get_samples_2d_linear_POT:
    */
   unsigned xpot;
   unsigned ypot;

   bool need_swizzle;
   bool pot2d;
   bool need_cube_convert;

   /* these are different per shader type */
   struct softpipe_tex_tile_cache *cache;
   compute_lambda_func compute_lambda;
   compute_lambda_from_grad_func compute_lambda_from_grad;
   union pipe_color_union border_color;
   /* Value to use for PIPE_SWIZZLE_1 (integer vs float) */
   float oneval;
};

struct sp_filter_funcs {
   mip_level_func relative_level;
   mip_filter_func filter;
};

struct sp_sampler {
   struct pipe_sampler_state base;

   bool min_mag_equal_repeat_linear;
   bool min_mag_equal;
   unsigned min_img_filter;

   wrap_nearest_func nearest_texcoord_s;
   wrap_nearest_func nearest_texcoord_t;
   wrap_nearest_func nearest_texcoord_p;

   wrap_linear_func linear_texcoord_s;
   wrap_linear_func linear_texcoord_t;
   wrap_linear_func linear_texcoord_p;

   const struct sp_filter_funcs *filter_funcs;
};


compute_lambda_func
softpipe_get_lambda_func(const struct pipe_sampler_view *view,
                         mesa_shader_stage shader);

compute_lambda_from_grad_func
softpipe_get_lambda_from_grad_func(const struct pipe_sampler_view *view,
                                   mesa_shader_stage shader);

void *
softpipe_create_sampler_state(struct pipe_context *pipe,
                              const struct pipe_sampler_state *sampler);


struct pipe_sampler_view *
softpipe_create_sampler_view(struct pipe_context *pipe,
                             struct pipe_resource *resource,
                             const struct pipe_sampler_view *templ);


void
sp_nir_init_sampler_funcs(struct softpipe_context *softpipe);


#endif /* SP_NIR_TEX_SAMPLE_H */
