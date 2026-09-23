/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_LOWER_H
#define THAMES_LOWER_H

#include "thames_ml.h"

void thames_lower_graph(struct thames_subgraph *subgraph,
                        const struct pipe_ml_operation *poperations,
                        unsigned count);

unsigned thames_lower_ensure_nchw_input(struct thames_subgraph *subgraph,
                                        const struct pipe_tensor *ptensor);

bool thames_conv_is_supported(const struct thames_core_info *core_info,
                              const struct pipe_ml_operation *poperation);

#endif /* THAMES_LOWER_H */
