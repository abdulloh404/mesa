/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_DEVICE_H
#define THAMES_DEVICE_H

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/log.h"
#include "util/ralloc.h"
#include "util/simple_mtx.h"
#include "util/vma.h"

#include "drm-uapi/thames_accel.h"

enum thames_dbg {
   THAMES_DBG_MSGS = BITFIELD_BIT(0),
   THAMES_DBG_DUMP_BOS = BITFIELD_BIT(1),
};

#define THAMES_VECTOR_SIZE 32u

#define THAMES_RESOURCE_FLAG_EXECUTABLE (PIPE_RESOURCE_FLAG_DRV_PRIV << 0)
#define THAMES_RESOURCE_FLAG_READ_ONLY  (PIPE_RESOURCE_FLAG_DRV_PRIV << 1)
#define THAMES_RESOURCE_FLAG_CONTIGUOUS (PIPE_RESOURCE_FLAG_DRV_PRIV << 2)

extern int thames_debug;

#define DBG_ENABLED(flag) unlikely(thames_debug &(flag))

#define DBG(fmt, ...)                                 \
   do {                                               \
      if (DBG_ENABLED(THAMES_DBG_MSGS))               \
         mesa_logd("%s:%d: " fmt, __func__, __LINE__, \
                   ##__VA_ARGS__);                    \
   } while (0)

struct renderonly;

struct thames_core_info {
   enum drm_thames_hardware_id hardware_id;
   const char *device_id;

   unsigned l2_size;
   uint64_t l2_main_dsp_va;
   uint64_t l2_aux_dsp_va;
   unsigned l2_aux_size;

   uint64_t dru_realtime_dsp_va;
   unsigned dru_channel_count;
   unsigned dru_queue_depth;
   unsigned dru_channel_stride;
   unsigned dru_trigger_offset;
   unsigned dru_status_offset;

   unsigned conv_tile_budget;
   unsigned dw_tile_budget;

   unsigned clock_mhz;

   unsigned max_shift;
};

struct thames_ml_device {
   struct pipe_ml_device base;

   struct drm_thames_caps caps;
   const struct thames_core_info *core_info;

   unsigned subgraph_count;
};

static inline struct thames_ml_device *
thames_ml_device(struct pipe_ml_device *pdevice)
{
   return (struct thames_ml_device *)pdevice;
}

struct thames_screen {
   struct pipe_screen pscreen;
   struct thames_ml_device ml_device;

   int fd;

   simple_mtx_t va_lock;
   struct util_vma_heap va_heap;
};

static inline struct thames_screen *
thames_screen(struct pipe_screen *pscreen)
{
   return (struct thames_screen *)pscreen;
}

struct thames_context {
   struct pipe_context base;
};

static inline struct thames_context *
thames_context(struct pipe_context *pctx)
{
   return (struct thames_context *)pctx;
}

struct thames_resource {
   struct pipe_resource base;

   uint32_t handle;
   uint64_t bo_size;

   uint64_t iova;

   /* Mapped lazily on first CPU access and kept until the BO is destroyed. */
   void *map;
};

static inline struct thames_resource *
thames_resource(struct pipe_resource *presource)
{
   return (struct thames_resource *)presource;
}

struct pipe_screen *thames_screen_create(int fd,
                                         const struct pipe_screen_config *config,
                                         struct renderonly *ro);

#endif /* THAMES_DEVICE_H */
