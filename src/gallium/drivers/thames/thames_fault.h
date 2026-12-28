/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_FAULT_H
#define THAMES_FAULT_H

#include <stdbool.h>
#include <stdint.h>

struct thames_subgraph;

bool thames_fault_report(struct thames_subgraph *subgraph, uint32_t result);

#endif /* THAMES_FAULT_H */
