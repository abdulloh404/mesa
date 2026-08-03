/*
 * Copyright © 2012-2013 Rob Clark <robclark@freedesktop.org>
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Rob Clark <robclark@freedesktop.org>
 */

#ifndef FD2_PROGRAM_H_
#define FD2_PROGRAM_H_

#include "pipe/p_context.h"

#include "freedreno_context.h"


#include "disasm.h"
#include "ir2.h"

/* The constant file is split between the two stages by SQ_VS/PS_CONST_BASE,
 * and the driver keeps one constant of its own in each half for the tile
 * offset gl_FragCoord and the binning shader need.  Put it at the top of the
 * smaller half so everything below it is the application's.
 */
#define VS_CONST_BASE 0x20
#define PS_CONST_BASE 0x120
#define FD2_VS_CONST_SIZE 0x100
#define FD2_PS_CONST_SIZE 0xe0
#define FD2_RESERVED_CONST (FD2_PS_CONST_SIZE - 1)

struct fd2_shader_stateobj {
   nir_shader *nir;
   mesa_shader_stage type;
   bool is_a20x;

   /* note: using same set of immediates for all variants
    * it doesn't matter, other than the slightly larger command stream
    */
   unsigned first_immediate; /* const reg # of first immediate */
   unsigned num_immediates;
   struct {
      uint32_t val[4];
      unsigned ncomp;
   } immediates[64];

   bool writes_psize;
   bool need_param;
   bool has_kill;

   /* note:
    * fragment shader only has one variant
    * first vertex shader variant is always binning shader
    * we should use a dynamic array but in normal case there is
    * only 2 variants (and 3 sometimes with GALLIUM_HUD)
    */
   struct ir2_shader_variant variant[8];
};

bool fd2_program_variant_ok(struct fd_program_stateobj *prog);
void fd2_program_emit(struct fd_context *ctx, struct fd_ringbuffer *ring,
                      struct fd_program_stateobj *prog) assert_dt;

void fd2_prog_init(struct pipe_context *pctx);

#endif /* FD2_PROGRAM_H_ */
