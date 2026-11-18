/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "dev/intel_device_info.h"
#include "gen_enums.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Enumeration representing the various asynchronous units that can run
 * computations in parallel on behalf of a shader thread.
 */
enum intel_eu_unit {
   /** EU front-end. */
   EU_UNIT_FE,
   /** EU FPU0 (Note that co-issue to FPU1 is currently not modeled here). */
   EU_UNIT_FPU,
   /** Extended Math unit (AKA FPU1 on Gfx8-11, part of the EU on Gfx6+). */
   EU_UNIT_EM,
   /** Sampler shared function. */
   EU_UNIT_SAMPLER,
   /** Pixel Interpolator shared function. */
   EU_UNIT_PI,
   /** Unified Return Buffer shared function. */
   EU_UNIT_URB,
   /** Data Port Data Cache shared function. */
   EU_UNIT_DP_DC,
   /** Data Port Render Cache shared function. */
   EU_UNIT_DP_RC,
   /** Data Port Constant Cache shared function. */
   EU_UNIT_DP_CC,
   /** Message Gateway shared function. */
   EU_UNIT_GATEWAY,
   /** Thread Spawner shared function. */
   EU_UNIT_SPAWNER,
   /** Number of asynchronous units currently tracked. */
   EU_NUM_UNITS,
   /** Dummy unit for instructions that don't consume runtime from the above. */
   EU_UNIT_NULL = EU_NUM_UNITS
};

enum gen_perf_send_class {
   GEN_PERF_SEND_UNKNOWN,
   GEN_PERF_SEND_HDC_READ_ONLY,
   GEN_PERF_SEND_RENDER_CACHE_TYPED_ATOMIC,
   GEN_PERF_SEND_RENDER_CACHE_MEMORY_FENCE,
   GEN_PERF_SEND_RENDER_CACHE_64BIT,
   GEN_PERF_SEND_RENDER_CACHE,
   GEN_PERF_SEND_SAMPLER,
   GEN_PERF_SEND_HDC0_MEMORY_FENCE,
   GEN_PERF_SEND_HDC0,
   GEN_PERF_SEND_HDC1_ATOMIC,
   GEN_PERF_SEND_HDC1,
   GEN_PERF_SEND_PIXEL_INTERPOLATOR,
   GEN_PERF_SEND_LSC_LOAD_STORE,
   GEN_PERF_SEND_LSC_FENCE,
   GEN_PERF_SEND_LSC_ATOMIC,
   GEN_PERF_SEND_SPAWNER,
   GEN_PERF_SEND_URB_FENCE,
   GEN_PERF_SEND_URB,
};

struct gen_perf_info {
   const struct intel_device_info *devinfo;
   gen_opcode opcode;
   /** Destination size in 32-byte GRF units. */
   unsigned sd;
   /** Bank conflict penalty size in 32-byte GRF units (equal to sd if non-zero). */
   unsigned sc;
   /** Execution size in 32-byte GRF units. */
   unsigned sx;
   /** Source size. */
   unsigned ss;
   unsigned exec_type_size_bytes;
   /** Repeat count for DPAS instructions. */
   uint8_t dpas_rcount;
   gen_math math_func;
   enum gen_perf_send_class send_class;
   /** Whether SEND message fusion is disabled (Gfx12.x only) */
   bool fused_send_disable;
};

/**
 * Timing information of an instruction used to estimate the performance of
 * the program.
 */
struct gen_perf_desc {
   /**
    * Back-end unit its runtime shall be accounted to, in addition to the
    * EU front-end which is always assumed to be involved.
    */
   enum intel_eu_unit u;
   /**
    * Overhead cycles from the time that the EU front-end starts executing
    * the instruction until it's ready to execute the next instruction.
    */
   int df;
   /**
    * Overhead cycles from the time that the back-end starts executing the
    * instruction until it's ready to execute the next instruction.
    */
   int db;
   /**
    * Latency cycles from the time that the back-end starts executing the
    * instruction until its sources have been read from the register file.
    */
   int ls;
   /**
    * Latency cycles from the time that the back-end starts executing the
    * instruction until its regular destination has been written to the
    * register file.
    */
   int ld;
   /**
    * Latency cycles from the time that the back-end starts executing the
    * instruction until its accumulator destination has been written to the
    * ARF file.
    *
    * Note that this is an approximation of the real behavior of accumulating
    * instructions in the hardware: Instead of modeling a pair of back-to-back
    * accumulating instructions as a first computation with latency equal to ld
    * followed by another computation with a mid-pipeline stall (e.g. after the
    * "M" part of a MAC instruction), we model the stall as if it occurred at
    * the top of the pipeline, with the latency of the accumulator computation
    * offset accordingly.
    */
   int la;
   /**
    * Latency cycles from the time that the back-end starts executing the
    * instruction until its flag destination has been written to the ARF file.
    */
   int lf;
};

typedef struct gen_perf_desc perf_desc;

/**
 * Return desc if the opcode and predicate-specific performance model exists,
 * or NULL otherwise.
 */
const struct gen_perf_desc *gen_opcode_perf_desc(const struct gen_perf_info *info,
                                                 struct gen_perf_desc *desc);

/**
 * Compute the timing information of an instruction based on any relevant
 * information from the IR and a number of parameters specifying a linear
 * approximation: Parameter X_Y specifies the derivative of timing X relative
 * to info field Y, while X_1 specifies the independent term of the
 * approximation of timing X.
 */
static inline struct gen_perf_desc
gen_perf_calculate_desc(const struct gen_perf_info *info, enum intel_eu_unit u,
                        int df_1, int df_sd, int df_sc,
                        int db_1, int db_sx,
                        int ls_1, int ld_1, int la_1, int lf_1,
                        int l_ss, int l_sd)
{
   /* If fused SEND is disabled, double those parameters. */
   ls_1 *= info->fused_send_disable ? 2 : 1;
   l_ss *= info->fused_send_disable ? 2 : 1;

   struct gen_perf_desc desc = {
      u,
      df_1 + df_sd * (int)info->sd + df_sc * (int)info->sc,
      db_1 + db_sx * (int)info->sx,
      ls_1 + l_ss * (int)info->ss,
      ld_1 + l_ss * (int)info->ss + l_sd * (int)info->sd,
      la_1,
      lf_1,
   };
   return desc;
}

#ifdef __cplusplus
}
#endif
