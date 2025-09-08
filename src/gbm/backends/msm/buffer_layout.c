/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: BSD-3-Clause-Clear
 */

#include <stdio.h>
#include "buffer_layout.h"
#include "drm_fourcc.h"
#include "freedreno/fdl/freedreno_layout.h"
#include "util/format/u_format.h"

static bool
compute_fdl_layout(struct gbm_bufdesc *descriptor, struct fdl_layout *layout)
{
   enum pipe_format format = util_format_from_fourcc(descriptor->format);
   if (format == PIPE_FORMAT_NONE) {
      fprintf(stderr, "Unsupported GBM format: 0x%x\n", descriptor->format);
      return false;
   }

   bool ubwc = (descriptor->modifiers & DRM_FORMAT_MOD_QCOM_COMPRESSED) != 0;

   struct fdl_image_params params = {
      .format = format,
      .nr_samples = 1,
      .width0 = descriptor->width,
      .height0 = descriptor->height,
      .depth0 = 1,
      .mip_levels = 1,
      .array_size = 1,
      .tile_mode = ubwc ? TILE6_3 : TILE6_LINEAR,
      .ubwc = ubwc,
   };

   /* Use a zeroed fd_dev_info; for single-level GBM buffers the only
    * field consulted is has_ubwc_linear_mipmap_fallback which only
    * matters for mip_levels > 1. */
   struct fd_dev_info info = {};
   return fdl6_layout_image(layout, &info, &params, NULL);
}

int
get_num_planes(struct gbm_bufdesc *descriptor, uint32_t *num_planes)
{
   if (!descriptor || !num_planes)
      return -1;

   enum pipe_format format = util_format_from_fourcc(descriptor->format);
   if (format == PIPE_FORMAT_NONE) {
      fprintf(stderr, "Unsupported GBM format: 0x%x\n", descriptor->format);
      return -1;
   }

   *num_planes = util_format_get_num_planes(format);
   return 0;
}

bool
ubwc_enabled(struct gbm_bufdesc *descriptor)
{
   if (!descriptor)
      return false;
   return (descriptor->modifiers & DRM_FORMAT_MOD_QCOM_COMPRESSED) != 0;
}

int
get_aligned_width_and_height(struct gbm_bufdesc *descriptor, int plane,
                              uint32_t *alignedw, uint32_t *alignedh)
{
   if (!descriptor || !alignedw || !alignedh)
      return -1;

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   uint32_t pitch = fdl_pitch(&layout, 0);
   if (pitch == 0 || layout.cpp == 0)
      return -1;

   *alignedw = pitch / layout.cpp;
   *alignedh = (layout.slices[0].size0 > 0 && pitch > 0)
               ? layout.slices[0].size0 / pitch
               : descriptor->height;

   return 0;
}

int
get_stride(struct gbm_bufdesc *descriptor, int plane, uint32_t *stride)
{
   if (!descriptor || !stride)
      return -1;

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   *stride = fdl_pitch(&layout, 0);
   return 0;
}

int
get_data_plane_size(struct gbm_bufdesc *descriptor, int plane,
                    uint32_t *plane_size)
{
   if (!descriptor || !plane_size)
      return -1;

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   *plane_size = layout.slices[0].size0;
   return 0;
}

int
get_meta_buffer_size(struct gbm_bufdesc *descriptor, int plane,
                     uint32_t *metabuffer_size)
{
   if (!descriptor || !metabuffer_size)
      return -1;

   if (!ubwc_enabled(descriptor)) {
      *metabuffer_size = 0;
      return 0;
   }

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   *metabuffer_size = layout.ubwc_slices[0].size0;
   return 0;
}

int
get_size(struct gbm_bufdesc *descriptor, uint32_t *buffer_size)
{
   if (!descriptor || !buffer_size)
      return -1;

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   *buffer_size = layout.size;
   return 0;
}

int
get_plane_offset(struct gbm_bufdesc *descriptor, int plane,
                 uint32_t *plane_offset)
{
   if (!descriptor || !plane_offset)
      return -1;

   struct fdl_layout layout;
   if (!compute_fdl_layout(descriptor, &layout))
      return -1;

   /* For GBM single-level buffers, layer=0, level=0 */
   *plane_offset = fdl_surface_offset(&layout, 0, plane);
   return 0;
}

int
get_best_layout(const unsigned int count, const uint64_t *modifiers,
                struct gbm_bufdesc *descriptor)
{
   /* If no modifiers are specified, default to linear */
   if (count == 0) {
      descriptor->modifiers = DRM_FORMAT_MOD_LINEAR;
      return 0;
   }

   /* Prefer UBWC compressed layout if supported */
   for (unsigned int m = 0; m < count; m++) {
      if (modifiers[m] == DRM_FORMAT_MOD_QCOM_COMPRESSED) {
         /* Verify fdl can compute a valid UBWC layout for this format */
         descriptor->modifiers = modifiers[m];
         struct fdl_layout layout;
         if (compute_fdl_layout(descriptor, &layout) && layout.ubwc)
            return 0;
      }
   }

   /* Fall back to linear */
   for (unsigned int m = 0; m < count; m++) {
      if (modifiers[m] == DRM_FORMAT_MOD_LINEAR) {
         descriptor->modifiers = modifiers[m];
         return 0;
      }
   }

   /* Accept DRM_FORMAT_MOD_INVALID as linear */
   for (unsigned int m = 0; m < count; m++) {
      if (modifiers[m] == DRM_FORMAT_MOD_INVALID) {
         descriptor->modifiers = DRM_FORMAT_MOD_LINEAR;
         return 0;
      }
   }

   return -1;
}
