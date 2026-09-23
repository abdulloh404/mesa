/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#ifndef THAMES_KERNEL_BUFFER_H
#define THAMES_KERNEL_BUFFER_H

#include <stdint.h>

struct thames_kernel_buffer {
   uint32_t *data;
   uint32_t *cursor;
   unsigned size; /* capacity in uint32_t units */
};

struct thames_kernel_buffer *thames_kernel_buffer_new(void);
void thames_kernel_buffer_emit32(struct thames_kernel_buffer *buf, uint32_t word);
void thames_kernel_buffer_emit64(struct thames_kernel_buffer *buf, uint64_t dword);
void thames_kernel_buffer_free(struct thames_kernel_buffer *buf);

#endif /* THAMES_KERNEL_BUFFER_H */
