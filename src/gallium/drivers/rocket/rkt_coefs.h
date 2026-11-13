/*
 * Copyright (c) 2024 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#ifndef RKT_COEFS_H
#define RKT_COEFS_H

#include "rkt_ml.h"

uint8_t *
rkt_fill_weights(const struct pipe_ml_operation *poperation, unsigned *size);

float rkt_max_weights_scale(const struct pipe_ml_operation *poperation);

uint8_t *
rkt_fill_biases(const struct pipe_ml_operation *poperation,
                unsigned *truncate_bits, unsigned *size);

#endif /* RKT_COEFS_H */