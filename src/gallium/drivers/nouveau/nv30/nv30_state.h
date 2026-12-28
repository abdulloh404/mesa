#ifndef __NV30_STATE_H__
#define __NV30_STATE_H__

#include "pipe/p_state.h"
#include "tgsi/tgsi_scan.h"
#include "util/u_dynarray.h"

#define NV30_QUERY_ZCULL_0 (PIPE_QUERY_TYPES + 0)
#define NV30_QUERY_ZCULL_1 (PIPE_QUERY_TYPES + 1)
#define NV30_QUERY_ZCULL_2 (PIPE_QUERY_TYPES + 2)
#define NV30_QUERY_ZCULL_3 (PIPE_QUERY_TYPES + 3)

#define SB_DATA(so, u)        (so)->data[(so)->size++] = (u)
#define SB_MTHD30(so, mthd, size)                                          \
   SB_DATA((so), ((size) << 18) | (7 << 13) | NV30_3D_##mthd)
#define SB_MTHD35(so, mthd, size)                                          \
   SB_DATA((so), ((size) << 18) | (7 << 13) | NV35_3D_##mthd)
#define SB_MTHD40(so, mthd, size)                                          \
   SB_DATA((so), ((size) << 18) | (7 << 13) | NV40_3D_##mthd)

struct nv30_blend_stateobj {
   struct pipe_blend_state pipe;
   unsigned data[16];
   unsigned size;
   /* NV3x has one blend equation for color and alpha, see nv30_draw_vbo() */
   bool split;
   uint32_t cmask;
};

struct nv30_rasterizer_stateobj {
   struct pipe_rasterizer_state pipe;
   unsigned data[36];
   unsigned size;
   /* user clip planes that clip z instead of the hardware, see
    * nv30_rasterizer_state_create()
    */
   unsigned zclip_planes;
};

struct nv30_zsa_stateobj {
   struct pipe_depth_stencil_alpha_state pipe;
   unsigned data[36];
   unsigned size;
};

struct nv30_sampler_state {
   struct pipe_sampler_state pipe;
   unsigned fmt;
   unsigned wrap;
   unsigned en;
   unsigned filt;
   unsigned bcol;
   /* 4.8 */
   unsigned min_lod;
   unsigned max_lod;
};

struct nv30_sampler_view {
   struct pipe_sampler_view pipe;
   unsigned fmt;
   unsigned swz;
   unsigned fmt_swz; /* TEX_SWIZZLE without the view's swizzle */
   unsigned filt;
   unsigned filt_mask;
   unsigned wrap;
   unsigned wrap_mask;
   unsigned npot_size0;
   unsigned npot_size1;
   /* 4.8 */
   unsigned base_lod;
   unsigned high_lod;
};

struct nv30_shader_reloc {
   unsigned location;
   int target;
};

struct nv30_vertprog_exec {
   uint32_t data[4];
};

struct nv30_vertprog_data {
   int index; /* immediates == -1 */
   float value[4];
};

struct nv30_vertprog {
   struct pipe_shader_state pipe;
   struct tgsi_shader_info info;

   struct draw_vertex_shader *draw;
   bool translated;
   unsigned enabled_ucps;
   unsigned zclip_ucps;
   uint16_t texcoord[10];

   struct util_dynarray branch_relocs;
   struct nv30_vertprog_exec *insns;
   unsigned nr_insns;

   struct util_dynarray const_relocs;
   struct nv30_vertprog_data *consts;
   unsigned nr_consts;

   struct nouveau_heap *exec;
   struct nouveau_heap *data;
   uint32_t ir;
   uint32_t or;
   void *nvfx;
};

/* Fragment program constant indices at or above this one are not taken
 * from the constant buffer; they hold the coordinate scale for the texture
 * bound to unit (index - NV30_FP_TEXSCALE_BASE). See nv30_fragprog.c.
 */
#define NV30_FP_TEXSCALE_BASE 0x10000

/* The fragment program constant that stands in for the facing input on
 * NV3x: 1.0 while drawing front faces and -1.0 while drawing back faces.
 */
#define NV30_FP_FACE_CONST 0x20000

/* Fragment program constant indices at or above this one hold the clamp
 * limits for the padded texture bound to unit (index - NV30_FP_TEXCLAMP_BASE):
 * the last texel center in .xy and the texture edge in .zw, as scaled
 * coordinates. See nv30_fragprog.c.
 */
#define NV30_FP_TEXCLAMP_BASE 0x30000

struct nv30_fragprog_data {
   unsigned offset;
   unsigned index;
};

#define NV30_FP_TEXCOORD_PCOORD 0xfffe

struct nv30_fragprog {
   struct pipe_shader_state pipe;
   struct tgsi_shader_info info;

   struct draw_fragment_shader *draw;
   bool translated;

   uint32_t *insn;
   unsigned insn_len;

   uint16_t texcoord[10]; /* generic index + 8, or NV30_FP_TEXCOORD_PCOORD */
   struct nv30_fragprog_data *consts;
   unsigned nr_consts;

   struct pipe_resource *buffer;
   uint32_t vp_or; /* appended to VP_RESULT_EN */
   uint32_t fp_control;
   uint32_t point_sprite_control;
   uint32_t coord_conventions;
   uint32_t texcoords;
   uint32_t rt_enable;
   uint32_t txd_units; /* sampled with explicit derivatives */

   /* The coordinates the program wraps itself, for the linear textures
    * that NV30 can only clamp: bit (2 * unit + axis) for S and T.
    */
   uint32_t wrap_repeat;
   uint32_t wrap_mirror;
   /* The coordinates the program clamps to the edge or the border of a
    * padded texture, the ones the hardware would clamp at the padding.
    */
   uint32_t wrap_clamp;
   uint32_t wrap_border;
};

struct nv30_vertex_element {
   unsigned state;
};

struct nv30_vertex_stateobj {
   struct pipe_vertex_element pipe[PIPE_MAX_ATTRIBS];
   struct translate *translate;
   bool need_conversion;
   bool no_arrays;
   uint16_t strides[PIPE_MAX_ATTRIBS];
   unsigned num_elements;
   unsigned vtx_size;
   unsigned vtx_per_packet_max;
   struct nv30_vertex_element element[];
};

#endif
