/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_CODEGEN_H
#define THAMES_CODEGEN_H

#include <stdint.h>

#include "util/macros.h"

#include "../thames_ml.h"

struct thames_kernel_buffer;
struct thames_emitter;

#define NCHW_EDGE THAMES_VECTOR_SIZE

static inline unsigned
nchw_calc_final_step(unsigned length, unsigned trips)
{
   return length - NCHW_EDGE * (trips - 1u);
}

unsigned thames_allocate_constants(struct thames_subgraph *subgraph, unsigned size,
                                   unsigned align);

int32_t thames_calc_branch_offset(struct thames_emitter *emitter, unsigned branch,
                                  unsigned target);

#define THAMES_REG_PARAMS_BASE    A4
#define THAMES_REG_CONSTANTS_BASE D13
#define THAMES_REG_IO_BASE        D14
#define THAMES_REG_L2_BASE        D12

#define THAMES_ENTRY_FRAME   0xA0u
#define THAMES_RP_SLOT       0x08u
#define THAMES_A8_SLOT       0x10u
#define THAMES_A9_SLOT       0x18u
#define THAMES_A13_SLOT      0x20u
#define THAMES_A14_SLOT      0x28u
#define THAMES_A15_SLOT      0x30u
#define THAMES_VB14_SLOT     0x40u
#define THAMES_VB15_SLOT     0x60u
#define THAMES_A10_SLOT      0x80u
#define THAMES_A11_SLOT      0x88u
#define THAMES_A12_SLOT      0x90u

bool thames_nchw_is_rgb(const struct thames_operation *operation);

void thames_compile_nchw(struct thames_subgraph *subgraph,
                         struct thames_operation *operation,
                         struct thames_kernel_buffer *kernel);

void thames_compile_graph(struct thames_subgraph *subgraph);

#endif /* THAMES_CODEGEN_H */
