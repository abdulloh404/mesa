/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_UNITS_H
#define THAMES_UNITS_H

#include <stdint.h>

#include "thames_emit.h"

#include "asm/assembler.h"

#define THAMES_UNITS_REG_CONFIGS_BASE D0

#define THAMES_UNITS_REG_STREAM_ADDRESS A0
#define THAMES_UNITS_REG_SE0_BASE       BM3
#define THAMES_UNITS_REG_SE1_BASE       BM4

#define THAMES_UNITS_REG_HALF_HIGH VBM0
#define THAMES_UNITS_REG_HALF_LOW  VBM1

#define THAMES_UNITS_REG_SE1_FILL ECR541
#define THAMES_UNITS_REG_SE0_FILL ECR525

#define THAMES_UNITS_REG_MMA_OFFSET VB1

#define THAMES_UNITS_REG_MMA_CONFIG_LOW         CUCR0
#define THAMES_UNITS_REG_MMA_CONFIG_HIGH        CUCR1
#define THAMES_UNITS_REG_MMA_CONFIG_CONTROL     CUCR1_CUCR0
#define THAMES_UNITS_REG_SA0_TEMPLATE_LOW       CUCR0
#define THAMES_UNITS_REG_SA0_TEMPLATE_HIGH      CUCR1
#define THAMES_UNITS_REG_SA0_TEMPLATE_CONTROL   CUCR1_CUCR0
#define THAMES_UNITS_REG_SE_TEMPLATE_LOW        CUCR2
#define THAMES_UNITS_REG_SE_TEMPLATE_HIGH       CUCR3
#define THAMES_UNITS_REG_SE_TEMPLATE_CONTROL    CUCR3_CUCR2
#define THAMES_UNITS_REG_SCALE_TEMPLATE_LOW     CUCR4
#define THAMES_UNITS_REG_SCALE_TEMPLATE_HIGH    CUCR5
#define THAMES_UNITS_REG_SCALE_TEMPLATE_CONTROL CUCR5_CUCR4
#define THAMES_UNITS_REG_BIAS_TEMPLATE_LOW      CUCR6
#define THAMES_UNITS_REG_BIAS_TEMPLATE_HIGH     CUCR7
#define THAMES_UNITS_REG_BIAS_TEMPLATE_CONTROL  CUCR7_CUCR6

#define THAMES_UNITS_CONFIG_HALF 32u

#define THAMES_UNITS_DELAY_OPEN_FIRST  9u
#define THAMES_UNITS_DELAY_OPEN_SECOND 7u

#define THAMES_UNITS_DELAY_SAOPEN 3u

#define THAMES_UNITS_OPEN_SE0(offset, cursor)                                                  \
   do {                                                                                        \
      thames_units_load_config(emitter, offset);                                               \
      EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SE_TEMPLATE_HIGH));            \
      EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SE_TEMPLATE_LOW));              \
      EMIT(ADDD_I(D1, cursor, 0x0u, THAMES_UNITS_REG_STREAM_ADDRESS));                         \
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);                                         \
      EMIT(MV(L2X, THAMES_UNITS_REG_STREAM_ADDRESS, THAMES_UNITS_REG_SE0_BASE));               \
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);                                         \
      EMIT(SEOPEN(C2, THAMES_UNITS_REG_SE0_BASE, 0x0u, THAMES_UNITS_REG_SE_TEMPLATE_CONTROL)); \
      thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_FIRST);                                 \
      thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_SECOND);                                \
   } while (0)

#define THAMES_UNITS_OPEN_SE1(offset, cursor)                                                  \
   do {                                                                                        \
      thames_units_load_config(emitter, offset);                                               \
      EMIT(MVC(C2, THAMES_UNITS_REG_HALF_HIGH, THAMES_UNITS_REG_SE_TEMPLATE_HIGH));            \
      EMIT(MVC(C2, THAMES_UNITS_REG_HALF_LOW, THAMES_UNITS_REG_SE_TEMPLATE_LOW));              \
      EMIT(ADDD_I(D1, cursor, 0x0u, THAMES_UNITS_REG_STREAM_ADDRESS));                         \
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);                                         \
      EMIT(MV(L2X, THAMES_UNITS_REG_STREAM_ADDRESS, THAMES_UNITS_REG_SE1_BASE));               \
      thames_emit_nop(emitter, THAMES_EMIT_DELAY_ALU);                                         \
      EMIT(SEOPEN(C2, THAMES_UNITS_REG_SE1_BASE, 0x1u, THAMES_UNITS_REG_SE_TEMPLATE_CONTROL)); \
      thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_FIRST);                                 \
      thames_emit_nop(emitter, THAMES_UNITS_DELAY_OPEN_SECOND);                                \
   } while (0)

#define THAMES_UNITS_REG_FILL_READ_BASE D3
#define THAMES_UNITS_REG_FILL_TILE_BASE D4

void thames_units_load_config(struct thames_emitter *emitter, uint32_t offset);

void thames_units_start_mma_open(struct thames_emitter *emitter, uint32_t config_offset,
                                 uint32_t operand_offset);

void thames_units_open_mma(struct thames_emitter *emitter, uint32_t config_offset,
                           uint32_t operand_offset);

void thames_units_open_bias_table(struct thames_emitter *emitter, uint32_t offset);

void thames_units_open_scale_table(struct thames_emitter *emitter, uint32_t offset);

void thames_units_open_store(struct thames_emitter *emitter, uint32_t offset);

void thames_units_open_paced_store(struct thames_emitter *emitter, uint32_t offset);

void thames_units_fill_tile(struct thames_emitter *emitter, uint32_t tile_read_offset,
                            uint32_t tile_write_offset, unsigned vectors);

#endif /* THAMES_UNITS_H */
