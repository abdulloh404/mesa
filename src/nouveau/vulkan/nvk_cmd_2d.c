/*
 * Copyright © 2025 Valve Corporation
 * SPDX-License-Identifier: MIT
 */
#include "nvk_cmd_buffer.h"
#include "nvk_entrypoints.h"
#include "nvk_format.h"

#include "nv_push_cl902d.h"
#include "clc697.h"

VkResult
nvk_push_2d_state_init(struct nvk_queue *queue, struct nv_push *p)
{
   struct nvk_device *dev = nvk_queue_device(queue);
   const struct nvk_physical_device *pdev = nvk_device_physical(dev);

   /* 2D state */
   P_MTHD(p, NV902D, SET_OBJECT);
   P_NV902D_SET_OBJECT(p, {
      .class_id = pdev->info.cls_eng2d,
      .engine_id = 0,
   });

   P_IMMD(p, NV902D, SET_CLIP_ENABLE, V_FALSE);
   P_IMMD(p, NV902D, SET_PIXELS_FROM_MEMORY_CORRAL_SIZE,
      (pdev->info.cls_eng3d >= AMPERE_A) ? 0x3ff : 0x3f);

   return VK_SUCCESS;
}
