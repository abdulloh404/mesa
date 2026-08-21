/*
 * Copyright 2025 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_PERFETTO_H
#define RADV_PERFETTO_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct ac_ds_queue;

void radv_driver_ds_init(void);

#ifdef HAVE_PERFETTO
uint64_t radv_ds_begin_submit(void);
void radv_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts);

#else
static inline uint64_t radv_ds_begin_submit(void)
{
   return 0;
}

static inline void
radv_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts)
{
   (void)queue;
   (void)start_ts;
}

#endif /* HAVE_PERFETTO */

#ifdef __cplusplus
}
#endif

#endif /* RADV_PERFETTO_H */
