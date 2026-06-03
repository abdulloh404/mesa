/*
 * Copyright 2016 Red Hat
 * SPDX-License-Identifier: MIT
 */

#include "sp_context.h"
#include "sp_nir_image.h"
#include "sp_quad.h"
#include "sp_texture.h"

#include "util/format/u_format.h"


/*
 * nir_exec image backend.
 * Each callback resolves the NIR image intrinsic into an image_rw and runs the
 * operation on it directly; softpipe comes from the exec private_data and the
 * binding stage from the shader info.
 */

/* Per-lane integer texel coordinate. */
struct coord {
   int s;
   int t;
   int r;
};

/* Per-image addressing context resolved once from a binding; read / write /
 * atomic run on it directly with no further per-op dispatch. */
struct image_rw {
   struct softpipe_resource *spr;
   const struct pipe_image_view *iview;
   enum pipe_format format;
   enum glsl_sampler_dim dim;
   bool is_array;
   unsigned width, height, depth, stride;
   unsigned exec_mask;
   struct coord coord[SP_QUAD_SIZE];   /* per-lane raw coords */
};

/* Report whether only s is a real coordinate (1D / 1D-array pack layer into t). */
static inline bool
has_1coord(enum glsl_sampler_dim dim)
{
   return dim == GLSL_SAMPLER_DIM_BUF || dim == GLSL_SAMPLER_DIM_1D;
}

static inline bool
has_layer_or_depth(enum glsl_sampler_dim dim, bool is_array)
{
   return dim == GLSL_SAMPLER_DIM_3D ||
          dim == GLSL_SAMPLER_DIM_CUBE ||
          is_array;
}

/* Report whether the bound resource's pipe target matches the image (dim, array). */
static bool
compat_target(enum pipe_texture_target pipe_target,
              enum glsl_sampler_dim dim, bool is_array)
{
   switch (pipe_target) {
   case PIPE_TEXTURE_1D:
      return dim == GLSL_SAMPLER_DIM_1D && !is_array;
   case PIPE_TEXTURE_2D:
      return dim == GLSL_SAMPLER_DIM_2D && !is_array;
   case PIPE_TEXTURE_RECT:
      return dim == GLSL_SAMPLER_DIM_RECT;
   case PIPE_TEXTURE_3D:
      return dim == GLSL_SAMPLER_DIM_3D ||
             (dim == GLSL_SAMPLER_DIM_2D && !is_array);
   case PIPE_TEXTURE_CUBE:
      return (dim == GLSL_SAMPLER_DIM_CUBE && !is_array) ||
             (dim == GLSL_SAMPLER_DIM_2D && !is_array);
   case PIPE_TEXTURE_1D_ARRAY:
      return dim == GLSL_SAMPLER_DIM_1D;
   case PIPE_TEXTURE_2D_ARRAY:
      return dim == GLSL_SAMPLER_DIM_2D;
   case PIPE_TEXTURE_CUBE_ARRAY:
      return dim == GLSL_SAMPLER_DIM_CUBE ||
             (dim == GLSL_SAMPLER_DIM_2D && !is_array);
   case PIPE_BUFFER:
      return dim == GLSL_SAMPLER_DIM_BUF;
   default:
      return false;
   }
}

/* Compute the offset to the image's base: buffer element, or texture layer/level. */
static uint32_t
image_offset(const struct image_rw *rw, int r_coord)
{
   const struct softpipe_resource *spr = rw->spr;
   const struct pipe_image_view *iview = rw->iview;
   int base_layer = 0;

   if (spr->base.target == PIPE_BUFFER)
      return iview->u.buf.offset;

   if (spr->base.target == PIPE_TEXTURE_1D_ARRAY ||
       spr->base.target == PIPE_TEXTURE_2D_ARRAY ||
       spr->base.target == PIPE_TEXTURE_CUBE_ARRAY ||
       spr->base.target == PIPE_TEXTURE_CUBE ||
       spr->base.target == PIPE_TEXTURE_3D)
      base_layer = r_coord + iview->u.tex.first_layer;
   return softpipe_get_tex_image_offset(spr, iview->u.tex.level, base_layer);
}

/* Test a texel coord against the image extents. */
static inline bool
bounds_check(const struct image_rw *rw, struct coord c)
{
   return c.s >= 0 && c.s < (int)rw->width &&
          c.t >= 0 && c.t < (int)rw->height &&
          c.r >= 0 && c.r < (int)rw->depth;
}

/* Map lane j's raw coord to its texel coord, honoring 1D/array packing. */
static inline struct coord
map_coord(const struct image_rw *rw, unsigned j)
{
   struct coord in = rw->coord[j];
   struct coord out;
   out.s = in.s;
   out.t = has_1coord(rw->dim) ? 0 : in.t;
   out.r = has_layer_or_depth(rw->dim, rw->is_array) ?
      ((rw->dim == GLSL_SAMPLER_DIM_1D && rw->is_array) ? in.t : in.r) : 0;
   return out;
}

/* Fill an out-of-bounds / inactive texel with zero (alpha forced to 1 for
 * formats with fewer than four components). */
static void
fill_zero_texel(enum pipe_format format,
                float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE], int j)
{
   int nc = util_format_get_nr_components(format);
   bool ival = util_format_is_pure_integer(format);
   for (int c = 0; c < 4; c++) {
      rgba[c][j] = 0;
      if (c == 3 && nc < 4) {
         if (ival)
            ((int32_t *)rgba[c])[j] = 1;
         else
            rgba[c][j] = 1.0;
      }
   }
}

static void
zero_rgba(float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE])
{
   for (int j = 0; j < SP_QUAD_SIZE; j++)
      for (int c = 0; c < 4; c++)
         rgba[c][j] = 0;
}

/* Resolve a binding into rw (image fields only; coords are filled separately).
 * Returns false if the unit is unbound or incompatible. */
static bool
resolve_binding(const struct pipe_image_view *images, unsigned unit,
                enum pipe_format format, enum glsl_sampler_dim dim,
                bool is_array, unsigned exec_mask, struct image_rw *rw)
{
   if (unit >= PIPE_MAX_SHADER_IMAGES)
      return false;

   const struct pipe_image_view *iview = &images[unit];
   struct softpipe_resource *spr = (struct softpipe_resource *)iview->resource;
   if (!spr || !compat_target(spr->base.target, dim, is_array))
      return false;

   if (format == PIPE_FORMAT_NONE)
      format = spr->base.format;

   unsigned width, height, depth;
   if (dim == GLSL_SAMPLER_DIM_BUF) {
      width = iview->u.buf.size / util_format_get_blocksize(format);
      height = 1;
      depth = 1;
      /* View size must fit the underlying buffer. */
      if (util_format_get_stride(format, width) >
          util_format_get_stride(spr->base.format, spr->base.width0))
         return false;
   } else {
      unsigned level = spr->base.target == PIPE_BUFFER ? 0 : iview->u.tex.level;
      width = u_minify(spr->base.width0, level);
      height = u_minify(spr->base.height0, level);
      depth = spr->base.target == PIPE_TEXTURE_3D ?
         u_minify(spr->base.depth0, level) : spr->base.array_size;

      /* Resource and view formats must have compatible block sizes. */
      if (util_format_get_blocksize(format) >
          util_format_get_blocksize(spr->base.format))
         return false;
   }

   rw->spr = spr;
   rw->iview = iview;
   rw->format = format;
   rw->dim = dim;
   rw->is_array = is_array;
   rw->width = width;
   rw->height = height;
   rw->depth = depth;
   rw->stride = util_format_get_stride(format, width);
   rw->exec_mask = exec_mask;
   return true;
}

/* Read one quad of texels into rgba; out-of-bounds / inactive lanes read zero. */
static void
read_texels(const struct image_rw *rw, float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE])
{
   for (int j = 0; j < SP_QUAD_SIZE; j++) {
      struct coord tc = map_coord(rw, j);

      if (!bounds_check(rw, tc) || !(rw->exec_mask & (1 << j))) {
         fill_zero_texel(rw->format, rgba, j);
         continue;
      }

      unsigned offset = image_offset(rw, tc.r);
      char *data_ptr = (char *)rw->spr->data + offset;
      uint32_t sdata[4];
      util_format_read_4(rw->format, sdata, 0, data_ptr, rw->stride, tc.s, tc.t, 1, 1);
      for (int c = 0; c < 4; c++)
         ((uint32_t *)rgba[c])[j] = sdata[c];
   }
}

/* Write one quad of texels from rgba; active, in-bounds lanes only. */
static void
write_texels(const struct image_rw *rw, float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE])
{
   for (int j = 0; j < SP_QUAD_SIZE; j++) {
      if (!(rw->exec_mask & (1 << j)))
         continue;

      struct coord tc = map_coord(rw, j);
      if (!bounds_check(rw, tc))
         continue;

      unsigned offset = image_offset(rw, tc.r);
      char *data_ptr = (char *)rw->spr->data + offset;
      uint32_t sdata[4];
      for (int c = 0; c < 4; c++)
         sdata[c] = ((uint32_t *)rgba[c])[j];
      util_format_write_4(rw->format, sdata, 0, data_ptr, rw->stride, tc.s, tc.t, 1, 1);
   }
}

/* Apply an atomic read-modify-write per texel; helper lanes read back only. */
static void
atomic_texels(const struct image_rw *rw, nir_atomic_op aop,
              float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE],
              float rgba2[SP_NUM_CHANNELS][SP_QUAD_SIZE])
{
   int nc = util_format_get_nr_components(rw->format);

   for (int j = 0; j < SP_QUAD_SIZE; j++) {
      struct coord tc = map_coord(rw, j);
      if (!bounds_check(rw, tc)) {
         fill_zero_texel(rw->format, rgba, j);
         continue;
      }

      unsigned offset = image_offset(rw, tc.r);
      char *data_ptr = (char *)rw->spr->data + offset;
      uint32_t sdata[4];
      util_format_read_4(rw->format, sdata, 0, data_ptr, rw->stride, tc.s, tc.t, 1, 1);

      if (!(rw->exec_mask & (1 << j))) {
         for (int c = 0; c < nc; c++)   /* helper lane: read back only */
            ((uint32_t *)rgba[c])[j] = sdata[c];
         continue;
      }

      for (int c = 0; c < nc; c++) {
         uint32_t data = ((uint32_t *)rgba[c])[j];
         uint32_t cmp = rgba2 ? ((uint32_t *)rgba2[c])[j] : 0;
         ((uint32_t *)rgba[c])[j] = nir_exec_atomic_rmw(aop, &sdata[c], data, cmp);
      }
      util_format_write_4(rw->format, sdata, 0, data_ptr, rw->stride, tc.s, tc.t, 1, 1);
   }
}

/* Query image dimensions (imageSize), independent of a load/store. */
static void
query_dims(const struct pipe_image_view *images, unsigned unit,
           enum glsl_sampler_dim dim, bool is_array, int dims[4])
{
   if (unit >= PIPE_MAX_SHADER_IMAGES)
      return;
   const struct pipe_image_view *iview = &images[unit];
   struct softpipe_resource *spr = (struct softpipe_resource *)iview->resource;
   if (!spr)
      return;

   if (dim == GLSL_SAMPLER_DIM_BUF) {
      dims[0] = iview->u.buf.size / util_format_get_blocksize(iview->format);
      dims[1] = dims[2] = dims[3] = 0;
      return;
   }

   unsigned level = iview->u.tex.level;
   unsigned layers = iview->u.tex.last_layer - iview->u.tex.first_layer + 1;
   dims[0] = u_minify(spr->base.width0, level);

   switch (dim) {
   case GLSL_SAMPLER_DIM_1D:
      if (is_array)
         dims[1] = layers;
      return;
   case GLSL_SAMPLER_DIM_3D:
      dims[1] = u_minify(spr->base.height0, level);
      dims[2] = u_minify(spr->base.depth0, level);
      return;
   case GLSL_SAMPLER_DIM_CUBE:
      dims[1] = u_minify(spr->base.height0, level);
      if (is_array)
         dims[2] = layers / 6;
      return;
   case GLSL_SAMPLER_DIM_2D:
   case GLSL_SAMPLER_DIM_RECT:
   case GLSL_SAMPLER_DIM_MS:
   default:
      dims[1] = u_minify(spr->base.height0, level);
      if (is_array)
         dims[2] = layers;
      return;
   }
}

/* Extract the image dim and array flag from the intrinsic. */
static enum glsl_sampler_dim
image_dim(nir_intrinsic_instr *instr, bool *is_array)
{
   *is_array = nir_intrinsic_image_array(instr);
   return nir_intrinsic_image_dim(instr);
}

/* Mask of lanes that should actually touch memory (active, non-helper). */
static unsigned
active_mask(nir_exec_state *state)
{
   return state->cursor.exec_mask & state->cursor.current_non_helper_mask;
}

/* Read per-lane integer coords from src[1] (xyz) into rw. */
static void
read_coords(nir_exec_state *state, nir_intrinsic_instr *instr, struct image_rw *rw)
{
   uint32_t *cx = nir_exec_def_storage(state, instr->src[1].ssa, 0);
   uint32_t *cy = nir_exec_def_storage(state, instr->src[1].ssa, 1);
   uint32_t *cz = nir_exec_def_storage(state, instr->src[1].ssa, 2);
   for (int j = 0; j < SP_QUAD_SIZE; j++) {
      rw->coord[j].s = cx[j];
      rw->coord[j].t = cy[j];
      rw->coord[j].r = cz[j];
   }
}

/* Return the per-stage image-view array bound for this shader. */
static struct pipe_image_view *
image_binding(nir_exec_state *state)
{
   struct softpipe_context *sp = state->exec->private_data;
   return sp->images[state->exec->s->info.stage];
}

/* Load from a bound image; an unbound or incompatible unit reads zero. */
static void
exec_image_load(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   uint32_t unit = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   bool is_array;
   enum glsl_sampler_dim dim = image_dim(instr, &is_array);
   float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE];
   struct image_rw rw;

   if (resolve_binding(image_binding(state), unit,
                       nir_intrinsic_format(instr), dim, is_array,
                       active_mask(state), &rw)) {
      read_coords(state, instr, &rw);
      read_texels(&rw, rgba);
   } else {
      zero_rgba(rgba);
   }

   for (int c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
      nir_exec_foreach_wave(w)
         dst[w] = ((uint32_t *)rgba[c])[w];
   }
}

/* Store to a bound image; a missing binding is a no-op. */
static void
exec_image_store(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   uint32_t unit = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   bool is_array;
   enum glsl_sampler_dim dim = image_dim(instr, &is_array);
   nir_def *data = instr->src[3].ssa;
   float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE];
   struct image_rw rw;

   if (!resolve_binding(image_binding(state), unit,
                        nir_intrinsic_format(instr), dim, is_array,
                        active_mask(state), &rw))
      return;

   read_coords(state, instr, &rw);
   for (int c = 0; c < 4; c++) {
      uint32_t *src = c < data->num_components
         ? nir_exec_def_storage(state, data, c) : NULL;
      nir_exec_foreach_wave(w)
         ((uint32_t *)rgba[c])[w] = src ? src[w] : 0;
   }
   write_texels(&rw, rgba);
}

/* image_atomic_swap operands are { index, coord, sample, compare(src[3]),
 * data(src[4]) }; nir_exec_atomic_rmw(cmpxchg) writes data when old==cmp, so a
 * swap takes data=src[4], cmp=src[3] (a plain atomic uses src[3] as data). */
static void
exec_image_atomic(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   uint32_t unit = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   bool is_array;
   enum glsl_sampler_dim dim = image_dim(instr, &is_array);
   bool swap = instr->intrinsic == nir_intrinsic_image_atomic_swap;
   float rgba[SP_NUM_CHANNELS][SP_QUAD_SIZE];
   float rgba2[SP_NUM_CHANNELS][SP_QUAD_SIZE];
   struct image_rw rw;

   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);

   if (!resolve_binding(image_binding(state), unit,
                        nir_intrinsic_format(instr), dim, is_array,
                        active_mask(state), &rw)) {
      zero_rgba(rgba);
      nir_exec_foreach_wave(w)
         dst[w] = ((uint32_t *)rgba[0])[w];
      return;
   }

   read_coords(state, instr, &rw);

   uint32_t *data = nir_exec_def_storage(state, swap ? instr->src[4].ssa
                                                     : instr->src[3].ssa, 0);
   nir_exec_foreach_wave(w)
      ((uint32_t *)rgba[0])[w] = data[w];
   if (swap) {
      uint32_t *cmp = nir_exec_def_storage(state, instr->src[3].ssa, 0);
      nir_exec_foreach_wave(w)
         ((uint32_t *)rgba2[0])[w] = cmp[w];
   }

   atomic_texels(&rw, nir_intrinsic_atomic_op(instr), rgba, swap ? rgba2 : NULL);

   nir_exec_foreach_wave(w)
      dst[w] = ((uint32_t *)rgba[0])[w];
}

/* Query imageSize() into the def components. */
static void
exec_image_size(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   uint32_t unit = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   bool is_array;
   enum glsl_sampler_dim dim = image_dim(instr, &is_array);
   int dims[4] = {0, 0, 0, 0};

   query_dims(image_binding(state), unit, dim, is_array, dims);

   for (int c = 0; c < instr->def.num_components; c++) {
      uint32_t *dst = nir_exec_def_storage(state, &instr->def, c);
      nir_exec_foreach_wave(w)
         dst[w] = dims[c];
   }
}

/* Query imageSamples() (>1 only for multisample resources). */
static void
exec_image_samples(nir_exec_state *state, const struct nir_exec_instr_binding *b)
{
   nir_intrinsic_instr *instr = nir_instr_as_intrinsic(b->instr);
   struct pipe_image_view *img = image_binding(state);
   uint32_t unit = *(uint32_t *)nir_exec_def_storage(state, instr->src[0].ssa, 0);
   uint32_t samples = 1;

   if (unit < PIPE_MAX_SHADER_IMAGES) {
      struct pipe_resource *res = img[unit].resource;
      if (res && res->nr_samples > 1)
         samples = res->nr_samples;
   }
   uint32_t *dst = nir_exec_def_storage(state, &instr->def, 0);
   nir_exec_foreach_wave(w)
      dst[w] = samples;
}

/* Register the image callbacks on the shared nir_cb at context create. */
void
sp_nir_init_image_funcs(struct softpipe_context *softpipe)
{
   softpipe->nir_cb.image_load = exec_image_load;
   softpipe->nir_cb.image_store = exec_image_store;
   softpipe->nir_cb.image_atomic = exec_image_atomic;
   softpipe->nir_cb.image_atomic_swap = exec_image_atomic;
   softpipe->nir_cb.image_size = exec_image_size;
   softpipe->nir_cb.image_samples = exec_image_samples;
}
