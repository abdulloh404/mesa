/*
 * Copyright 2007 VMware, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef SP_QUAD_H
#define SP_QUAD_H

#include "pipe/p_state.h"


/* softpipe quad geometry: a 2x2 pixel block, RGBA channels. */

#define SP_QUAD_SIZE    4  /* 4 pixels/quad */
#define SP_NUM_CHANNELS 4  /* R,G,B,A */

/* Per-attribute interpolation coefficients the rasterizer setup hands the
 * fragment stage (a0 + dadx*x + dady*y), in xyzw layout.  Layout-compatible
 * with the former tgsi_interp_coef. */
struct sp_interp_coef
{
   float a0[SP_NUM_CHANNELS];
   float dadx[SP_NUM_CHANNELS];
   float dady[SP_NUM_CHANNELS];
};


#define QUAD_PRIM_POINT 1
#define QUAD_PRIM_LINE  2
#define QUAD_PRIM_TRI   3


/* The rasterizer generates 2x2 quads of fragment and feeds them to
 * the current fp_machine (see below).
 * Remember that Y=0=top with Y increasing down the window.
 */
#define QUAD_TOP_LEFT     0
#define QUAD_TOP_RIGHT    1
#define QUAD_BOTTOM_LEFT  2
#define QUAD_BOTTOM_RIGHT 3

#define MASK_TOP_LEFT     (1 << QUAD_TOP_LEFT)
#define MASK_TOP_RIGHT    (1 << QUAD_TOP_RIGHT)
#define MASK_BOTTOM_LEFT  (1 << QUAD_BOTTOM_LEFT)
#define MASK_BOTTOM_RIGHT (1 << QUAD_BOTTOM_RIGHT)
#define MASK_ALL          0xf


/**
 * Quad stage inputs (pos, coverage, front/back face, etc)
 */
struct quad_header_input
{
   int x0, y0;                /**< quad window pos, always even */
   unsigned layer;
   unsigned viewport_index;
   float coverage[SP_QUAD_SIZE]; /**< fragment coverage for antialiasing */
   unsigned facing:1;         /**< Front (0) or back (1) facing? */
   unsigned prim:2;           /**< QUAD_PRIM_POINT, LINE, TRI */
};


/**
 * Quad stage inputs/outputs.
 */
struct quad_header_inout
{
   unsigned mask:4;
};


/**
 * Quad stage outputs (color & depth).
 */
struct quad_header_output
{
   /** colors in SOA format (rrrr, gggg, bbbb, aaaa) */
   float color[PIPE_MAX_COLOR_BUFS][SP_NUM_CHANNELS][SP_QUAD_SIZE];
   float depth[SP_QUAD_SIZE];
   uint8_t stencil[SP_QUAD_SIZE];
};


/**
 * Encodes everything we need to know about a 2x2 pixel block.  Uses
 * "Channel-Serial" or "SoA" layout.  
 */
struct quad_header {
   struct quad_header_input input;
   struct quad_header_inout inout;
   struct quad_header_output output;

   /* Redundant/duplicated:*/
   const struct sp_interp_coef *posCoef;
   const struct sp_interp_coef *coef;
};

#endif /* SP_QUAD_H */
