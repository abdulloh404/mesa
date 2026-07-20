/*
 * Copyright © 2026 NVIDIA Corporation.
 * SPDX-License-Identifier: MIT
 */
#ifndef NVKMD_NOVA_H
#define NVKMD_NOVA_H 1

#include "nvkmd/nvkmd.h"
#include "vk_drm_syncobj.h"

#include "drm-uapi/nova_drm.h"

#include <sys/types.h>

struct nvkmd_nova_pdev {
   struct nvkmd_pdev base;

   int primary_fd;
   int gpu_fd;

   struct vk_sync_type syncobj_sync_type;
   const struct vk_sync_type *sync_types[2];
};

NVKMD_DECL_SUBCLASS(pdev, nova);

VkResult nvkmd_nova_try_create_pdev(struct _drmDevice *drm_device,
                                    struct vk_object_base *log_obj,
                                    enum nvk_debug debug_flags,
                                    struct nvkmd_pdev **pdev_out);

#endif /* NVKMD_NOVA_H */
