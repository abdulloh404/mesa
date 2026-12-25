/*
 * Copyright (c) 2026 Aleksandr Oreshkin
 * SPDX-License-Identifier: MIT
 */

#ifndef WSI_COMMON_METAL_PRESENTER_H
#define WSI_COMMON_METAL_PRESENTER_H

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan_core.h>
#include <vulkan/vulkan_metal.h>

#define WSI_METAL_MAX_IMAGES 8u

struct wsi_metal_presenter;
struct wsi_metal_present_info;

void
wsi_metal_release_present_info(struct wsi_metal_present_info *info);

void
wsi_metal_present_complete(void *present_info, uint64_t present_id);

void
wsi_metal_present_error(struct wsi_metal_present_info *info, VkResult error);

VkResult
wsi_metal_presenter_create(const CAMetalLayer *layer, void *device, void *event,
                           bool opaque_composition, bool is_srgb, uint32_t image_count,
                           void *const *textures,
                           struct wsi_metal_present_info *present_info,
                           struct wsi_metal_presenter **out);

VkResult
wsi_metal_presenter_acquire(struct wsi_metal_presenter *presenter,
                            uint64_t timeout, uint32_t *index);

void
wsi_metal_presenter_release_images(struct wsi_metal_presenter *presenter,
                                   uint32_t count, const uint32_t *indices);

/* Consumes a present_info reference for every nonzero present_id, even
 * when the swapchain has been retired. */
VkResult
wsi_metal_presenter_submit(struct wsi_metal_presenter *presenter, uint32_t index,
                           uint64_t ready_serial, uint64_t present_id);

void
wsi_metal_presenter_pause(struct wsi_metal_presenter *presenter);

void
wsi_metal_presenter_resume(struct wsi_metal_presenter *presenter);

void
wsi_metal_presenter_retire(struct wsi_metal_presenter *presenter);

void
wsi_metal_presenter_destroy(struct wsi_metal_presenter *presenter);

#endif
