/*
 * Copyright (c) 2026 Gyeyoung Baek <gye976@gmail.com>
 * SPDX-License-Identifier: MIT
 */

#ifndef RKT_PUBLIC_H
#define RKT_PUBLIC_H

struct pipe_ml_device;

/* The only device supported so far, without parameters to tell apart */
#define RKT_ML_DEVICE_SPEC "rk3588"

/* Creates a device that compiles subgraphs without the hardware. */
struct pipe_ml_device *rkt_ml_device_create(const char *spec);

#endif /* RKT_PUBLIC_H */
