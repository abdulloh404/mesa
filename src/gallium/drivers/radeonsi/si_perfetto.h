/*
 * Copyright 2023 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef SI_PERFETTO_H
#define SI_PERFETTO_H

#include <stdint.h>

#include "util/perf/u_trace.h"
#include "amd/common/ac_perfetto.h"

#ifdef __cplusplus
extern "C" {
#endif

struct pipe_context;

enum si_ds_queue_stage {
   SI_DS_QUEUE_STAGE_QUEUE,
   SI_DS_QUEUE_STAGE_COMPUTE,
   SI_DS_QUEUE_STAGE_DRAW,
   SI_DS_QUEUE_STAGE_N_STAGES,
};

struct si_ds_flush_data {
   struct ac_ds_queue *queue;

   /* u_trace element in which we copy other traces in case we deal with
    * reusable command buffers.
    */
   struct u_trace trace;

   /* Unique submission ID associated with the trace */
   uint64_t submission_id;
};

void si_driver_ds_init(void);

void si_ds_flush_data_init(struct si_ds_flush_data *data, struct ac_ds_queue *queue,
                           uint64_t submission_id);

void si_ds_flush_data_fini(struct si_ds_flush_data *data);

#ifdef HAVE_PERFETTO
uint64_t si_ds_begin_submit(struct ac_ds_queue *queue);
void si_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts);

#else
static inline uint64_t si_ds_begin_submit(struct ac_ds_queue *queue)
{
   return 0;
}

static inline void si_ds_end_submit(struct ac_ds_queue *queue, uint64_t start_ts)
{
}

#endif /* HAVE_PERFETTO */

#ifdef __cplusplus
}
#endif

#endif /* SI_PERFETTO_H */
