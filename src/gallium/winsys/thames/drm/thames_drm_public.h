/*
 * Copyright 2014 Broadcom
 * Copyright 2018 Alyssa Rosenzweig
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_DRM_PUBLIC_H
#define THAMES_DRM_PUBLIC_H

struct pipe_screen;
struct pipe_screen_config;

struct pipe_screen *
thames_drm_screen_create(int fd, const struct pipe_screen_config *config);

#endif /* THAMES_DRM_PUBLIC_H */
