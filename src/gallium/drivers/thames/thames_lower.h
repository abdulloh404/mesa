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

#endif /* THAMES_LOWER_H */
