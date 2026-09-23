/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>
#include <string.h>

#include "thames_kernel_buffer.h"

#define INITIAL_SIZE 32
#define GROW_SIZE    32

struct thames_kernel_buffer *
thames_kernel_buffer_new(void)
{
   struct thames_kernel_buffer *buf = calloc(1, sizeof(*buf));

   buf->data = calloc(INITIAL_SIZE, sizeof(uint32_t));

   buf->cursor = buf->data;
   buf->size = INITIAL_SIZE;

   return buf;
}

void
thames_kernel_buffer_emit32(struct thames_kernel_buffer *buf, uint32_t word)
{
   unsigned used = buf->cursor - buf->data;

   if (used >= buf->size) {
      buf->size += GROW_SIZE;
      buf->data = realloc(buf->data, buf->size * sizeof(uint32_t));
      buf->cursor = buf->data + used;
   }

   *buf->cursor++ = word;
}

void
thames_kernel_buffer_emit64(struct thames_kernel_buffer *buf, uint64_t dword)
{
   thames_kernel_buffer_emit32(buf, (uint32_t)(dword & 0xFFFFFFFF));
   thames_kernel_buffer_emit32(buf, (uint32_t)(dword >> 32));
}

void
thames_kernel_buffer_free(struct thames_kernel_buffer *buf)
{
   if (buf) {
      free(buf->data);
      free(buf);
   }
}
