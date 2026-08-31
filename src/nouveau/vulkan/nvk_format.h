/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */
#ifndef NVK_FORMAT_H
#define NVK_FORMAT_H 1

#include "nvk_private.h"
#include "vk_format.h"

#include "util/format/u_formats.h"
#include "nv_device_info.h"

#include "cl9097.h"

struct nvk_physical_device;

#define NVK_VA_BIT_WIDTH_NONE 0

struct nvk_va_format {
   uint8_t bit_widths;
   uint8_t bit_widths_high;
   uint8_t swap_rb:1;
   uint8_t type:7;
};

bool
nvk_format_supports_atomics(const struct nvk_physical_device *pdev,
                            enum pipe_format p_format);

bool
nvk_format_supports_storage(const struct nvk_physical_device *pdev,
                            enum pipe_format p_format);

const struct nvk_va_format *
nvk_get_va_format(const struct nvk_physical_device *pdev, VkFormat format);

static inline enum pipe_format
nvk_format_to_pipe_format(VkFormat vkformat)
{
   switch (vkformat) {
   case VK_FORMAT_R10X6_UNORM_PACK16:
   case VK_FORMAT_R12X4_UNORM_PACK16:
      return PIPE_FORMAT_R16_UNORM;
   case VK_FORMAT_R10X6G10X6_UNORM_2PACK16:
   case VK_FORMAT_R12X4G12X4_UNORM_2PACK16:
      return PIPE_FORMAT_R16G16_UNORM;
   default:
      return vk_format_to_pipe_format(vkformat);
   }
}

static inline uint32_t
nvk_vk_format_to_zcull_format(VkFormat format)
{
   switch (format) {
   case VK_FORMAT_D32_SFLOAT:
   case VK_FORMAT_D32_SFLOAT_S8_UINT:
      return NV9097_SET_ZCULL_DIR_FORMAT_ZFORMAT_ZF32_1;
   case VK_FORMAT_D16_UNORM:
   case VK_FORMAT_D24_UNORM_S8_UINT:
   case VK_FORMAT_X8_D24_UNORM_PACK32:
      return NV9097_SET_ZCULL_DIR_FORMAT_ZFORMAT_FP;
   default:
      assert(!"Unknown depth format");
      return NV9097_SET_ZCULL_DIR_FORMAT_ZFORMAT_ZF32_1;
   }
}

#endif
