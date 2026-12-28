/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_CODEGEN_H
#define THAMES_CODEGEN_H

#include <stdint.h>

#include "util/macros.h"

#include "../thames_ml.h"

struct pipe_ml_operation;
struct thames_kernel_buffer;
struct thames_emitter;

#define THAMES_CONV_MMA_VECTOR 32u

#define THAMES_CONV_BLOCK_PIXELS THAMES_CONV_MMA_VECTOR

#define THAMES_DW_MMA_VECTOR 32u

#define ADD_GROUP_ELEMENTS 8u

#define ADD_GROUPS 4u

#define ADD_ELEMENTS_PER_TRIP (ADD_GROUP_ELEMENTS * ADD_GROUPS)

#define NCHW_EDGE THAMES_VECTOR_SIZE

static inline unsigned
dw_calc_border_top(const struct thames_operation *operation)
{
   return operation->conv.window.height / 2u;
}

static inline unsigned
dw_calc_border_left(const struct thames_operation *operation)
{
   return operation->conv.window.width / 2u;
}

static inline unsigned
dw_calc_border_right(const struct thames_operation *operation)
{
   return operation->conv.window.width / 2u;
}

static inline unsigned
dw_calc_padded_width(const struct thames_operation *operation)
{
   return operation->ifm.width + dw_calc_border_left(operation) + dw_calc_border_right(operation);
}

static inline unsigned
dw_calc_padded_height(const struct thames_operation *operation)
{
   return operation->ifm.height + 2u * dw_calc_border_top(operation);
}

static inline unsigned
nchw_calc_final_step(unsigned length, unsigned trips)
{
   return length - NCHW_EDGE * (trips - 1u);
}

unsigned thames_allocate_constants(struct thames_subgraph *subgraph, unsigned size,
                                   unsigned align);

int32_t thames_calc_branch_offset(struct thames_emitter *emitter, unsigned branch,
                                  unsigned target);

void thames_emit_copy_cycle_start(struct thames_emitter *emitter);
void thames_emit_copy_cycle_stop(struct thames_emitter *emitter);

void thames_transfer_emit_trigger(struct thames_emitter *emitter,
                                  const struct thames_subgraph *subgraph,
                                  unsigned channel);

void thames_transfer_emit_wait(struct thames_emitter *emitter,
                               const struct thames_subgraph *subgraph,
                               unsigned channel, unsigned queued_behind);

void thames_emit_tile_event_wait(struct thames_emitter *emitter);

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

bool thames_conv_schedule(const struct thames_core_info *core_info,
                          struct thames_operation *operation,
                          const struct thames_tensor *input,
                          const struct thames_tensor *output);

bool thames_dw_schedule(const struct thames_core_info *core_info,
                        struct thames_operation *operation,
                        const struct thames_tensor *input,
                        const struct thames_tensor *output);

void thames_conv_build_coefs(struct thames_subgraph *subgraph,
                             struct thames_operation *operation,
                             const struct thames_tensor *input,
                             const struct thames_tensor *output);

void thames_dw_build_coefs(struct thames_subgraph *subgraph,
                           struct thames_operation *operation,
                           const struct thames_tensor *input,
                           const struct thames_tensor *output);

bool thames_add_is_supported(const struct pipe_ml_operation *operation);

void thames_add_calc_quant(struct thames_add *add,
                           const struct thames_tensor *input0,
                           const struct thames_tensor *input1,
                           const struct thames_tensor *output);

bool thames_nchw_is_rgb(const struct thames_operation *operation);

bool thames_conv_can_walk_tiles(const struct thames_conv *conv);

unsigned thames_conv_calc_walk_overread(const struct thames_operation *operation,
                                        const struct thames_tensor *input);

void thames_compile_add(struct thames_subgraph *subgraph,
                        struct thames_operation *operation,
                        struct thames_kernel_buffer *kernel);

void thames_compile_conv(struct thames_subgraph *subgraph,
                         struct thames_operation *operation,
                         struct thames_kernel_buffer *kernel);

void thames_compile_dw(struct thames_subgraph *subgraph,
                       struct thames_operation *operation,
                       struct thames_kernel_buffer *kernel);

void thames_compile_nchw(struct thames_subgraph *subgraph,
                         struct thames_operation *operation,
                         struct thames_kernel_buffer *kernel);

void thames_compile_graph(struct thames_subgraph *subgraph);

#endif /* THAMES_CODEGEN_H */
