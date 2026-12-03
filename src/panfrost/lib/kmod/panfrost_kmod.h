/*
 * Copyright 2025 Collabora Limited
 * SPDX-License-Identifier: MIT
 */


#ifndef PANFROST_KMOD_H_
#define PANFROST_KMOD_H_

#include "pan_kmod.h"

struct drm_panfrost_submit;

int
panfrost_kmod_ioctl_notrace(const struct pan_kmod_dev *dev, unsigned long cmd,
                            void *args);

#define panfrost_kmod_ioctl(dev, op, arg)                                    \
   ({                                                                        \
      PAN_TRACE_SCOPE(PAN_TRACE_LIB_KMOD, "panfrost_kmod_ioctl op=" #op);    \
      panfrost_kmod_ioctl_notrace(dev, op, arg);                             \
   })

#endif /* PANFROST_KMOD_H_ */
