/*
 * Copyright 2014 Broadcom
 * Copyright 2018 Alyssa Rosenzweig
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <errno.h>
#include <string.h>

#include "util/log.h"
#include "util/os_file.h"
#include "util/u_screen.h"

#include "thames/thames_device.h"
#include "thames_drm_public.h"

struct pipe_screen *
thames_drm_screen_create(int fd, const struct pipe_screen_config *config)
{
   int dup_fd = os_dupfd_cloexec(fd);

   if (dup_fd < 0) {
      const char *error = strerror(errno);

      mesa_loge("couldn't duplicate the device file descriptor: %s",
                error);
      return NULL;
   }

   return u_pipe_screen_lookup_or_create(dup_fd, config, NULL,
                                         thames_screen_create);
}
