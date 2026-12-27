/*
 * Copyright © 2014 Connor Abbott
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#ifndef NIR_SCHEDULE_H
#define NIR_SCHEDULE_H

#include "nir_defines.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Struct filled in by the intrinsic_cb callback of nir_schedule_options to
 * specify a backend-specific dependency on an intrinsic.
 */
typedef struct nir_schedule_dependency {
   /* Which class of dependency this is. The meanings of the classes are
    * specific to the backend. This must be less than
    * NIR_SCHEDULE_N_DEPENDENCY_CLASSES.
    */
   int klass;
   /* The type of dependency */
   enum {
      NIR_SCHEDULE_READ_DEPENDENCY,
      NIR_SCHEDULE_WRITE_DEPENDENCY,
   } type;
} nir_schedule_dependency;

typedef struct nir_schedule_options {
   /* On some hardware with some stages the inputs and outputs to the shader
    * share the same memory. In that case the scheduler needs to ensure that
    * all output writes are scheduled after all of the input writes to avoid
    * overwriting them. This is a bitmask of stages that need that.
    */
   unsigned stages_with_shared_io_memory;
   /* The approximate amount of register pressure at which point the scheduler
    * will try to reduce register usage.
    */
   int threshold;
   /* Callback used to adjust pressure when constants may become immediates. */
   unsigned (*const_pressure_cb)(const nir_def *def, unsigned pressure,
                                 void *user_data);
   void *const_pressure_cb_data;
   /* If set, instead of trying to optimise parallelism, the scheduler will try
    * to always minimise register pressure. This can be used as a fallback when
    * register allocation fails so that it can at least try to generate a
    * working shader even if it’s inefficient.
    */
   bool fallback;
   /* Callback used to add custom dependencies on intrinsics. If it returns
    * true then a dependency should be added and dep is filled in to describe
    * it.
    */
   bool (*intrinsic_cb)(nir_intrinsic_instr *intr,
                        nir_schedule_dependency *dep,
                        void *user_data);

   /* Data to pass to the intrinsic callback */
   void *intrinsic_cb_data;

   /* Callback used to specify instruction delays */
   unsigned (*instr_delay_cb)(nir_instr *instr, void *user_data);

   /* Data to pass to the instruction delay callback */
   void *instr_delay_cb_data;

   /* Search window in original instruction order; zero leaves it unrestricted. */
   unsigned search_size;

} nir_schedule_options;

/* Stats from the NIR pressure and delay models. */
typedef struct nir_schedule_stats {

   uint32_t max_pressure;
   uint32_t max_pressure_after;
   uint64_t pressure_sum;
   uint64_t pressure_samples;
   double mean_pressure;
   uint32_t block_count;
   uint32_t changed_block_count;
   uint32_t moved_instr_count;
   uint32_t max_displacement;
   uint64_t displacement_sum;
   /* Longest CSR and CSP runs within one block. */
   uint32_t cst_max_run;
   uint32_t csp_max_run;

   uint32_t scheduled_count;
   uint32_t csp_count;
   uint32_t csr_count;
   uint32_t fallback_count;

   /* Ready choices that defer a longer ready path inside the search window. */
   uint32_t critical_defer_count;
   /* Maximum overlap between two modeled instruction execution intervals. */
   uint32_t max_delay_overlapped;

   /* Sum of pressure above the threshold after each scheduled instruction. */
   uint32_t pressure_excess_sum;
   /* Longest CSR run without a decrease in pressure. */
   uint32_t csr_nonreducing_run_max;

   uint32_t stall_sum;
   uint32_t stall_max;
   /* Stalling choices made while a head inside the search window was ready. */
   uint32_t stall_with_ready_count;

   struct {
      uint32_t ready_reg_freed;
      uint32_t leader_reg_freed;
      uint32_t partial_path;
      /* The pressure-neutral (regs no-op) choice. */
      uint32_t stall;
      uint32_t anything_in_ready;
      uint32_t anything_in_leader;
   } csr_strategy;
} nir_schedule_stats;

/* If non-NULL, stats is reset and filled for this call. */
bool nir_schedule(nir_shader *shader,
                  const nir_schedule_options *options,
                  nir_schedule_stats *stats);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* NIR_SCHEDULE_H */
