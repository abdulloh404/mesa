/*
 * Copyright © 2018 Rob Clark <robclark@freedesktop.org>
 * Copyright © 2018-2019 Google, Inc.
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Rob Clark <robclark@freedesktop.org>
 */

#include <stdio.h>

#include "freedreno_layout.h"

#include "fd6_hw.h"

void
fdl6_get_ubwc_blockwidth(const struct fdl_layout *layout,
                         uint32_t *blockwidth, uint32_t *blockheight)
{
   /* UBWC compression for cpp above 32 isn't supported,
    * and using zero blocksize will effectively disable it.
    */
   static const struct {
      uint8_t width;
      uint8_t height;
   } blocksize[] = {
      { 16, 4 }, /* cpp = 1 */
      { 16, 4 }, /* cpp = 2 */
      { 16, 4 }, /* cpp = 4 */
      {  8, 4 }, /* cpp = 8 */
      {  4, 4 }, /* cpp = 16 */
      {  4, 2 }, /* cpp = 32 */
      {  0, 0 }, /* cpp = 64 */
      {  0, 0 }, /* cpp = 128 */
   };

   unsigned num_planes = util_format_get_num_planes(layout->format);

   /* special case for r8g8 and UV plane (plane 1) of 2-plane YUV formats */
   if (fdl6_is_r8g8_layout(layout) || (num_planes == 2 && layout->plane == 1)) {
      *blockwidth = 16;
      *blockheight = 8;
      return;
   }

   /* special handling for y8_unorm and Y plane (plane 0) of 2-plane YUV formats */
   if ((layout->format == PIPE_FORMAT_Y8_UNORM) || (num_planes == 2 && layout->plane == 0)) {
      *blockwidth = 32;
      *blockheight = 8;
      return;
   }

   /* special case for 1bpp/2bpp + MSAA (note layout->cpp is already
    * pre-multiplied by nr_samples):
    */
   if ((layout->cpp / layout->nr_samples <= 2) && (layout->nr_samples > 1)) {
      if (layout->nr_samples == 2) {
         *blockwidth = 8;
         *blockheight = 4;
      } else if (layout->nr_samples == 4) {
         *blockwidth = 4;
         *blockheight = 4;
      } else if (layout->nr_samples == 8) {
         *blockwidth = 4;
         *blockheight = 2;
      } else {
         UNREACHABLE("bad nr_samples");
      }
      return;
   }

   uint32_t cpp = fdl_cpp_shift(layout);
   assert(cpp < ARRAY_SIZE(blocksize));
   *blockwidth = blocksize[cpp].width;
   *blockheight = blocksize[cpp].height;
}

static void
fdl6_tile_alignment(struct fdl_layout *layout, uint32_t *heightalign)
{
   layout->pitchalign = fdl_cpp_shift(layout);
   layout->has_tile_pitchalign_floor = true;
   *heightalign = 16;

   if (fdl6_is_r8g8_layout(layout) || layout->cpp == 1) {
      layout->pitchalign = 1;
      *heightalign = 32;
   } else if (layout->cpp == 2) {
      layout->pitchalign = 2;
   }

   layout->base_align = 4096;
}

/* MIN_LAYERSZ works in 4 KiB units. */
#define FDL6_MIN_LAYERSZ_ALIGN_SHIFT 12

static inline uint32_t
fdl6_slice_size(uint64_t slice_0_size, uint32_t min_layersz, uint32_t level)
{
   return align64(MAX2((uint32_t)(slice_0_size >> (2 * level)), min_layersz),
                  1 << FDL6_MIN_LAYERSZ_ALIGN_SHIFT);
}

static uint32_t
fdl6_level_rows(const struct fdl_layout *layout,
                const struct fdl_image_params *params, uint32_t level,
                uint32_t heightalign)
{
   uint32_t nblocksy = util_format_get_nblocksy(
      params->format, u_minify(params->height0, level));

   if (fdl_tile_mode(layout, level))
      nblocksy = align(nblocksy, heightalign);

   /* The blits used for mem<->gmem work at a granularity of
    * 16x4, which can cause faults due to over-fetch on the
    * last level.  The simple solution is to over-allocate a
    * bit the last level to ensure any over-fetch is harmless.
    * The pitch is already sufficiently aligned, but height
    * may not be. note this only matters if last level is linear
    */
   if (level == params->mip_levels - 1)
      nblocksy = align(nblocksy, 4);

   return nblocksy;
}

static inline uint32_t
fdl6_min_pitch0(struct fdl_layout *layout, uint32_t row_bytes,
                uint32_t pitchalign)
{
   layout->pitchalign = pitchalign;
   return align(row_bytes, 1u << fdl_pitch_align(layout, 0));
}

static void
fdl6_level_min_slice_sizes(
   const struct fdl_layout *layout, const struct fdl_image_params *params,
   uint32_t heightalign,
   uint32_t per_level_slice_need[static FDL_MAX_MIP_LEVELS])
{
   for (uint32_t l = 0; l < params->mip_levels; l++)
      per_level_slice_need[l] = align(
         fdl6_level_rows(layout, params, l, heightalign) * fdl_pitch(layout, l),
         4096);
}

/* The pitch must be derivable starting from any level of the chain to
 * accommodate views with non zero baseMipLevel.
 */
static void
fdl6_pitch_repair(uint32_t *pitch_0, const struct fdl_layout *layout,
                  uint32_t mip_levels)
{
   for (uint32_t l = 0; l + 1 < mip_levels; l++) {
      const uint32_t pitch_l = u_minify(*pitch_0, l);

      const uint32_t align_a = 1u << fdl_pitch_align(layout, l);
      const uint32_t align_b = 1u << fdl_pitch_align(layout, l + 1);

      /* The view programs level l at align(pitch_l, align_a) and derives level
       * l+1 from that; the image packs level l+1 straight from pitch_l.
       */
      const uint32_t view_b =
         align(u_minify(align(pitch_l, align_a), 1), align_b);
      const uint32_t image_b = align(u_minify(pitch_l, 1), align_b);

      if (view_b != image_b) {
         uint32_t step;
         if (align_a == align_b) {
            /* Alignment is the same, so both levels are either tiled or linear.
             * +1 and the alignments will make things compatible.
             */
            step = 1;
         } else {
            /* Transitioning from tiled to linear. */
            assert(align_a >= 2 * align_b);

            /* last_bad is the position at which view and image will last
             * mismatch.
             *
             * E.g. align_a = 8, align_b = 4
             * This is a simple example. In the real world align_{a,b} will
             * always be in 256, 128, or 64.
             *
             * pitch_l = 9 = 1*8 + 1
             * view = align(align(9, 8) >> 1, 4)
             *      = align(16 >> 1, 4)
             *      = align(8, 4)
             *      = 8
             * image = align(9 >> 1, 4)
             *       = align(4, 4)
             *       = 4
             *
             * pitch_l = 10 = 1*8 + 2
             * view = align(align(10, 8) >> 1, 4)
             *      = align(16 >> 1, 4)
             *      = align(8, 4)
             *      = 8
             * image = align(10 >> 1, 4)
             *       = align(5, 4)
             *       = 8
             *
             * position:  0   1  | 2    3    4    5    6    7
             * status:    ok  bad| good good good good good good
             *
             * To fix the mismatch we must bump up pitch_l so that after
             * halving and being aligned up, it falls at a valid position.
             *
             * last_bad = 8 - (4 << 1) + 1 = 1
             * So we must fall on position 2 (last_bad + 1)
             */
            const uint32_t last_bad = align_a - (align_b << 1) + 1;
            step = last_bad + 1 - (pitch_l % align_a);
         }

         *pitch_0 = (pitch_l + step) << l;
      }
   }
}

/* Finds the optimal ARRAY_PITCH (i.e. slice 0 size), and MIN_LAYERSZ (i.e.
 * clamp).
 */
static uint64_t
fdl6_optimize_slices(const struct fdl_layout *layout,
                     const struct fdl_image_params *params,
                     uint32_t heightalign, uint64_t *out_array_pitch,
                     uint32_t *out_clamp)
{
   const uint32_t KiB_4 = 1 << FDL6_MIN_LAYERSZ_ALIGN_SHIFT;
   uint32_t per_level_slice_need[FDL_MAX_MIP_LEVELS];

   fdl6_level_min_slice_sizes(layout, params, heightalign,
                              per_level_slice_need);

   /* At first sight a smaller ARRAY_PITCH (i.e. slice size at mip-level 0)
    * would seem the best, and we would want to set it closest to the
    * actually need size, however this might required a bigger MIN_LAYERSZ
    * which would end up wasting more memory in the miptail.
    * So we need to optimize for both. For any given MIN_LAYERSZ a smaller
    * ARRAY_PITCH will use less memory so we can find the optimal ARRAY_PITCH
    * for all MIN_LAYERSZ (of which we have just 15 values, 0 is the same as
    * 1) and pick the combination which uses the least memory.
    */
   uint64_t min_total = UINT64_MAX;
   uint64_t best_pitch = 0;
   uint32_t best_clamp = 0;

   for (uint32_t i = 1; i < 16; i++) {
      uint32_t clamp = i << FDL6_MIN_LAYERSZ_ALIGN_SHIFT;
      uint64_t slice_0_size = 0;

      /* Find the lower bound for slice_0_size (ARRAY_PITCH) which covers the
       * required memory.  need[l] might not always quarter per level and the
       * per level alignment increases at each level.  We can't just use
       * level 0 or the aligned need of the last unclamped level, we have to
       * loop through all of them.
       */
      for (uint32_t l = 0; l < params->mip_levels; l++) {
         if (per_level_slice_need[l] > clamp) {
            const uint64_t need = per_level_slice_need[l];
            const uint64_t slice_l_size = (need - (KiB_4 - 1)) << (2 * l);

            /* The hw rounds slice_size[l] up to 4 KiB, so a derived size just
             * below it, after alignment can actually cover the need.
             */
            slice_0_size = MAX2(slice_0_size, slice_l_size);
         }
      }
      slice_0_size = align64(slice_0_size, KiB_4);

      uint64_t total = 0;
      for (uint32_t l = 0; l < params->mip_levels; l++) {
         const uint64_t slice_size = fdl6_slice_size(slice_0_size, clamp, l);
         const uint64_t slice_count = u_minify(params->depth0, l);
         total += slice_size * slice_count;
      }

      if (total < min_total) {
         min_total = total;
         best_pitch = slice_0_size;
         best_clamp = clamp;
      }
   }

   *out_array_pitch = best_pitch;
   *out_clamp = best_clamp;

   return min_total;
}

static void
fdl6_optimize_3d_mip(struct fdl_layout *layout,
                     const struct fdl_image_params *params,
                     uint32_t heightalign, uint64_t *out_array_pitch,
                     uint32_t *out_min_layersz)
{
   const uint32_t tile_align = fdl_tile_pitch_align(layout);
   const uint32_t row_bytes =
      util_format_get_nblocksx(params->format, params->width0) * layout->cpp;

   uint64_t min_total = UINT64_MAX;
   uint32_t best_pa = FDL_PITCHALIGN_MIN, best_p0 = 0, best_clamp = 0;
   uint64_t best_ap = 0;

   /* A smaller pitch alignment might not necessarily be better as it can
    * increase pitch0. We have to try each one to see which is best.
    */
   /* TODO: We can prune the `pa`s here and saves one clamp sweep per dropped
    * `pa`, roughly 300-500 ns for 3 candidates, and about half that for 2
    * R8/R8G8 candidate case.
    * A dominates B when A's needs are smaller or equal at every level and
    * either A is smaller somewhere or has the finer floor.
    */
   for (uint32_t pa = FDL_PITCHALIGN_MIN; pa <= tile_align; pa++) {
      uint64_t array_pitch;
      uint32_t min_layersz;

      layout->pitch0 = fdl6_min_pitch0(layout, row_bytes, pa);
      fdl6_pitch_repair(&layout->pitch0, layout, params->mip_levels);

      const uint64_t total = fdl6_optimize_slices(layout, params, heightalign,
                                                  &array_pitch, &min_layersz);

      if (total < min_total || (total == min_total && pa < best_pa)) {
         min_total = total;
         best_pa = pa;
         best_p0 = layout->pitch0;
         best_ap = array_pitch;
         best_clamp = min_layersz;
      }
   }

   layout->pitchalign = best_pa;
   layout->pitch0 = best_p0;

   *out_array_pitch = best_ap;
   *out_min_layersz = best_clamp;
}

/* NOTE: good way to test this is:  (for example)
 *  piglit/bin/texelFetch fs sampler3D 100x100x8
 */
bool
fdl6_layout_image(struct fdl_layout *layout, const struct fd_dev_info *info,
                  const struct fdl_image_params *params,
                  const struct fdl_explicit_layout *explicit_layout)
{
   uint32_t offset = 0, heightalign;
   uint32_t ubwc_blockwidth, ubwc_blockheight;
   uint32_t sparse_blockwidth, sparse_blockheight;

   memset(layout, 0, sizeof(*layout));

   assert(params->nr_samples > 0);

   layout->width0 = params->width0;
   layout->height0 = params->height0;
   layout->depth0 = params->depth0;
   layout->mip_levels = params->mip_levels;

   layout->cpp = util_format_get_blocksize(params->format);
   layout->cpp *= params->nr_samples;
   layout->cpp_shift = ffs(layout->cpp) - 1;

   layout->format = params->format;
   layout->nr_samples = params->nr_samples;
   layout->layer_first = !params->is_3d;
   layout->is_mutable = params->is_mutable;

   layout->ubwc = params->ubwc;
   layout->tile_mode = params->tile_mode;
   layout->plane = params->plane;
   uint32_t sparse_blocksize = 65536;

   if (!util_is_power_of_two_or_zero(layout->cpp)) {
      /* R8G8B8 and other 3 component formats don't get UBWC: */
      ubwc_blockwidth = ubwc_blockheight = 0;
      layout->ubwc = false;
   } else {
      fdl6_get_ubwc_blockwidth(layout, &ubwc_blockwidth, &ubwc_blockheight);

      fdl_get_sparse_block_size(params->format, params->nr_samples,
                                &sparse_blockwidth, &sparse_blockheight);
      assert(sparse_blocksize == sparse_blockwidth * sparse_blockheight * layout->cpp);

      /* For simplicity support UBWC only for 3D images without mipmaps,
       * most d3d11 games don't use mipmaps for 3D images.
       */
      if (params->depth0 > 1 && params->mip_levels > 1)
         layout->ubwc = false;

      if (ubwc_blockwidth == 0)
         layout->ubwc = false;
   }

   assert(!params->force_ubwc || layout->ubwc);

   layout->linear_fallback_threshold_texels =
      fdl_linear_fallback_threshold_texels(layout, info);

   if (!params->force_ubwc &&
       layout->width0 < layout->linear_fallback_threshold_texels) {
      layout->ubwc = false;
      /* Linear D/S is not supported by HW. */
      if (!util_format_is_depth_or_stencil(params->format))
         layout->tile_mode = TILE6_LINEAR;
   }

   /* Linear D/S is not supported by HW. */
   if (util_format_is_depth_or_stencil(params->format))
      layout->tile_all = true;

   if (layout->ubwc && !info->props.has_ubwc_linear_mipmap_fallback)
      layout->tile_all = true;

   if (layout->tile_mode != TILE6_LINEAR &&
       params->force_disable_linear_fallback) {
      layout->tile_all = true;
   }

   /* in layer_first layout, the level (slice) contains just one
    * layer (since in fact the layer contains the slices)
    */
   uint32_t layers_in_level = layout->layer_first ? 1 : params->array_size;

   /* note: for tiled+noubwc layouts, we can use a lower pitchalign
    * which will affect the linear levels only, (the hardware will still
    * expect the tiled alignment on the tiled levels)
    */
   if (layout->tile_mode) {
      fdl6_tile_alignment(layout, &heightalign);
   } else {
      layout->base_align = 64;
      layout->pitchalign = 0;

      if (util_is_power_of_two_or_zero(layout->cpp)) {
         /* align pitch to at least 16 pixels:
          * both turnip and galium assume there is enough alignment for 16x4
          * aligned gmem store. turnip can use CP_BLIT to work without this
          * extra alignment, but gallium driver doesn't implement it yet
          */
         if (layout->cpp > 4)
            layout->pitchalign = fdl_cpp_shift(layout) - 2;

         /* when possible, use a bit more alignment than necessary
          * presumably this is better for performance?
          */
         if (!explicit_layout)
            layout->pitchalign = fdl_cpp_shift(layout);
      } else {
         /* 3 component formats have pitch aligned as their counterpart
          * 4 component formats
          */
         layout->cpp_shift = ffs(util_next_power_of_two(layout->cpp)) - 1;
         layout->pitchalign = layout->cpp_shift;
      }

      /* not used, avoid "may be used uninitialized" warning */
      heightalign = 1;
   }

   fdl_set_pitchalign(layout, layout->pitchalign + 6);

   if (params->is_3d && params->mip_levels > 1)
      fdl_set_pitchalign(layout, FDL_PITCHALIGN_MIN);

   if (explicit_layout) {
      offset = explicit_layout->offset;
      layout->pitch0 = explicit_layout->pitch;
      if (align(layout->pitch0, 1 << layout->pitchalign) != layout->pitch0)
         return false;
   }

   uint32_t ubwc_width0 = params->width0;
   uint32_t ubwc_height0 = params->height0;
   uint32_t ubwc_tile_height_alignment = RGB_TILE_HEIGHT_ALIGNMENT;
   if (layout->ubwc) {
      if (params->mip_levels > 1) {
         /* With mipmapping enabled, UBWC layout is power-of-two sized,
          * specified in log2 width/height in the descriptors.  The height
          * alignment is 64 for mipmapping, but for buffer sharing (always
          * single level) other participants expect 16.
          */
         ubwc_width0 = util_next_power_of_two(params->width0);
         ubwc_height0 = util_next_power_of_two(params->height0);
         ubwc_tile_height_alignment = 64;
      }

      layout->ubwc_width0 = align(DIV_ROUND_UP(ubwc_width0, ubwc_blockwidth),
                                  RGB_TILE_WIDTH_ALIGNMENT);
      ubwc_height0 = align(DIV_ROUND_UP(ubwc_height0, ubwc_blockheight),
                           ubwc_tile_height_alignment);
   } else {
      layout->ubwc_width0 = 0;
      ubwc_height0 = 0;
      layout->ubwc_layer_size = 0;
   }

   bool in_sparse_miptail = false;

   uint64_t array_pitch = 0;
   uint32_t min_layersz = 0;

   if (params->is_3d) {
      if (params->mip_levels > 1 && !explicit_layout) {
         fdl6_optimize_3d_mip(layout, params, heightalign, &array_pitch,
                              &min_layersz);
      } else {
         fdl6_optimize_slices(layout, params, heightalign, &array_pitch,
                              &min_layersz);
      }
   }

   for (uint32_t level = 0; level < params->mip_levels; level++) {
      uint32_t depth = u_minify(params->depth0, level);
      struct fdl_slice *slice = &layout->slices[level];
      struct fdl_slice *ubwc_slice = &layout->ubwc_slices[level];
      enum a6xx_tile_mode tile_mode = fdl_tile_mode(layout, level);
      uint32_t pitch = fdl_pitch(layout, level);
      uint32_t width = u_minify(params->width0, level);
      uint32_t height = u_minify(params->height0, level);

      uint32_t nblocksx = util_format_get_nblocksx(params->format, width);
      uint32_t nblocksy = util_format_get_nblocksy(params->format, height);

      /* Follow the Vulkan requirements for when the miptail begins. */
      if (params->sparse &&
          (nblocksx < sparse_blockwidth || nblocksy < sparse_blockheight) &&
          !in_sparse_miptail) {
         in_sparse_miptail = true;
         layout->mip_tail_first_lod = level;
         /* The algorithm here follows the HW, which should ensure that the
          * miptail is page aligned. If not we're in big trouble.
          */
         assert(layout->size % 4096 == 0);
      }

      slice->offset = offset + layout->size;

      /* 1d array and 2d array textures must all have the same layer size for
       * each miplevel on a6xx.  For 3D, the layer size automatically reduces
       * until the value we specify in TEX_CONST_3_MIN_LAYERSZ, which is used to
       * make sure that we follow alignment requirements after minification.
       */
      if (params->is_3d)
         slice->size0 = fdl6_slice_size(array_pitch, min_layersz, level);
      else
         slice->size0 =
            fdl6_level_rows(layout, params, level, heightalign) * pitch;

      layout->size += slice->size0 * depth * layers_in_level;

      if (layout->ubwc && tile_mode != TILE6_LINEAR) {
         /* with UBWC every level is aligned to 4K */
         layout->size = align64(layout->size, 4096);

         uint32_t meta_pitch = fdl_ubwc_pitch(layout, level);
         uint32_t meta_height =
            align(u_minify(ubwc_height0, level), ubwc_tile_height_alignment);

         ubwc_slice->size0 =
            align(meta_pitch * meta_height, UBWC_PLANE_SIZE_ALIGNMENT);
         ubwc_slice->offset = offset + layout->ubwc_layer_size;
         layout->ubwc_layer_size += ubwc_slice->size0;
      }
   }

   if (layout->layer_first)
      layout->layer_size = align64(layout->size, 4096);

   if (layout->layer_first && !explicit_layout) {
      if (params->sparse) {
         if (!in_sparse_miptail) {
            layout->mip_tail_first_lod = layout->mip_levels;
            assert(layout->layer_size % 4096 == 0);
         }

         /* Honor the Vulkan requirement that the mip tail region is a
          * multiple of the sparse block size (i.e. 64k). Note that the mip
          * tail offset is *not* required to be a multiple of the sparse
          * block size, and we can't guarantee that anyway as the miplevel
          * offset is controlled by the HW. The partial block before the
          * miptail will only be partially mapped.
          */
         uint32_t mip_tail_size = fdl_sparse_miptail_size(layout);

         /* Vulkan CTS requires that as the image size decreases, the
          * memory requirements always decrease or stay the same. If there
          * is no sparse miptail, apply the same padding to the last layer
          * so that if the image becomes small enough to have a sparse
          * miptail then the padding still applies.
          */
         if (mip_tail_size == 0) {
            mip_tail_size = layout->slices[params->mip_levels - 1].size0;
         }

         assert(mip_tail_size % 4096 == 0);

         layout->layer_size +=
            (sparse_blocksize - mip_tail_size) % sparse_blocksize;
      }

      layout->size = layout->layer_size * params->array_size;
   }

   /* Place the UBWC slices before the uncompressed slices, because the
    * kernel expects UBWC to be at the start of the buffer.  In the HW, we
    * get to program the UBWC and non-UBWC offset/strides
    * independently.
    */
   if (layout->ubwc) {
      assert(!(params->depth0 > 1 && params->mip_levels > 1));
      for (uint32_t level = 0; level < params->mip_levels; level++) {
         layout->slices[level].offset +=
            layout->ubwc_layer_size * params->array_size * params->depth0;
      }
      layout->size += layout->ubwc_layer_size * params->array_size * params->depth0;
   }

   /* include explicit offset in size */
   layout->size += offset;

   return true;
}

/**
 * Stitch together the Y and UV plane layouts for a 2-plane YUV (NV12-family)
 * resource into a single contiguous BO, adjusting UV plane offsets in-place.
 * Returns the combined BO size needed for both planes.
 */
uint64_t
fdl6_layout_multiplanar_image(struct fdl_layout *y_layout,
                               struct fdl_layout *uv_layout,
                               uint32_t mip_levels)
{
   if (y_layout->ubwc) {
      uint64_t y_ubwc_size  = y_layout->ubwc_layer_size;
      uint64_t y_pixel_size = y_layout->size - y_ubwc_size;
      uint64_t uv_offset    = y_ubwc_size + y_pixel_size;

      /* Place UV UBWC metadata after Y pixels; UV pixels follow UV meta */
      for (uint32_t i = 0; i < mip_levels; i++) {
         uv_layout->ubwc_slices[i].offset += uv_offset;
         uv_layout->slices[i].offset      += uv_offset;
      }
      return uv_offset + uv_layout->size;
   } else {
      /* Linear/tiled: concatenate Y plane (page-aligned) then UV plane */
      uint64_t y_aligned = align64(y_layout->size, 4096);
      for (uint32_t i = 0; i < mip_levels; i++) {
         uv_layout->slices[i].offset += y_aligned;
      }
      return y_aligned + uv_layout->size;
   }
}
