/*
 * Copyright © 2014 Valentine Burley
 * SPDX-License-Identifier: MIT
 */

#ifndef TU_SAMPLER_H
#define TU_SAMPLER_H

#include "tu_common.h"

#include "vk_sampler.h"
#include "vk_ycbcr_conversion.h"

struct tu_sampler {
   struct vk_sampler vk;

   uint32_t descriptor[A6XX_TEX_SAMP_DWORDS];

   bool custom_border_color;
   uint32_t border_color_index;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(tu_sampler, vk.base, VkSampler,
                               VK_OBJECT_TYPE_SAMPLER)

template <chip CHIP>
void
tu_get_sampler_descriptor(struct tu_device *device,
                          const struct vk_sampler_state *sampler,
                          uint32_t custom_border_color_index,
                          uint32_t *descriptor);

#endif /* TU_SAMPLER_H */
