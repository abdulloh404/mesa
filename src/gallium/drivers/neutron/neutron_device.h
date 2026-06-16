/*
 * Copyright 2026 NXP
 * SPDX-License-Identifier: MIT
 */

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "renderonly/renderonly.h"
#include "util/log.h"
#include "util/macros.h"

#ifndef NEUTRON_DEVICE_H
#define NEUTRON_DEVICE_H

enum neutron_dbg {
   NEUTRON_DBG_MSGS = BITFIELD_BIT(0),
   NEUTRON_DBG_DUMP_BOS = BITFIELD_BIT(1),
   NEUTRON_DBG_ZERO = BITFIELD_BIT(2),
};

#define DBG_ENABLED(flag) unlikely(neutron_debug &(flag))
extern int neutron_debug;

#define DBG(fmt, ...)                    \
   do {                                  \
      if (DBG_ENABLED(NEUTRON_DBG_MSGS)) \
         mesa_logd(fmt, ##__VA_ARGS__);  \
   } while (0)

struct neutron_ml_device {
   struct pipe_ml_device base;
   struct pipe_context *context;
};

static inline struct neutron_ml_device *
neutron_ml_device(struct pipe_ml_device *dev)
{
   return (struct neutron_ml_device *)dev;
}

struct neutron_screen {
   struct pipe_screen pscreen;
   struct neutron_ml_device ml_device;
   int fd;
};

static inline struct neutron_screen *
neutron_screen(struct pipe_screen *p)
{
   return (struct neutron_screen *)p;
}

static inline struct neutron_screen *
neutron_ml_device_screen(struct pipe_ml_device *pdevice)
{
   struct neutron_ml_device *dev = neutron_ml_device(pdevice);
   return container_of(dev, struct neutron_screen, ml_device);
}

struct neutron_context {
   struct pipe_context base;
   uint32_t syncobj_handle;
};

static inline struct neutron_context *
neutron_context(struct pipe_context *pctx)
{
   return (struct neutron_context *)pctx;
}

struct neutron_resource {
   struct pipe_resource base;
   uint32_t handle;
   uint64_t size;
   void *map;
};

static inline struct neutron_resource *
neutron_resource(struct pipe_resource *p)
{
   return (struct neutron_resource *)p;
}

struct pipe_screen *
neutron_screen_create(int fd,
                      const struct pipe_screen_config *config,
                      struct renderonly *ro);

#endif /* NEUTRON_DEVICE_H */
