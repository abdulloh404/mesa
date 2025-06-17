/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */
#ifndef NVK_SAMPLER_H
#define NVK_SAMPLER_H 1

#include "nvk_private.h"
#include "nvk_physical_device.h"

#include "vk_sampler.h"
#include "vk_ycbcr_conversion.h"

#include "vk_format.h"

struct nvk_device;
struct nvk_embedded_sampler;

struct nvk_sampler {
   struct vk_sampler vk;

   uint8_t plane_count;

   struct {
      uint32_t desc_index;
   } planes[NVK_MAX_SAMPLER_PLANES];
};

VK_DEFINE_NONDISP_HANDLE_CASTS(nvk_sampler, vk.base, VkSampler,
                               VK_OBJECT_TYPE_SAMPLER)

struct nvk_sampler_capture {
   struct {
      uint32_t desc_index;
   } planes[NVK_MAX_SAMPLER_PLANES];
};

struct nvk_sampler_descriptor
nvk_txf_sampler_descriptor(const struct nvk_physical_device *pdev);

VkResult
nvk_get_embedded_samplers(struct nvk_device *dev,
                          const struct vk_sampler_state *state,
                          bool internal,
                          struct nvk_embedded_sampler **samp_out,
                          struct nvk_embedded_sampler **chroma_samp_out);

#endif
