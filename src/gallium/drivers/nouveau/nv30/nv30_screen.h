#ifndef __NV30_SCREEN_H__
#define __NV30_SCREEN_H__

#include <stdio.h>

#include "util/list.h"

#include "nouveau_debug.h"
#include "nouveau_screen.h"
#include "nouveau_fence.h"
#include "nouveau_heap.h"
#include "nv30/nv30_resource.h"
#include "compiler/nir/nir.h"

struct nv30_context;

/* What the hardware is set to. A context switch replaces it with the
 * previous context's, so a context's own settings don't belong here.
 */
struct nv30_graph_state {
   unsigned rt_enable;
   unsigned scissor_off;
   unsigned num_vtxelts;
   int index_bias;
   bool prim_restart;
   bool flushed;
   /* user clip planes holding the z planes, see nv30_validate_clip() */
   unsigned zclip_planes;
   struct nv30_fragprog *fragprog;
   uint32_t filter_opt[PIPE_MAX_SAMPLERS]; /* TEX_FILTER_OPTIMIZATION */
};

struct nv30_screen {
   struct nouveau_screen base;

   struct nv30_context *cur_ctx;

   struct nouveau_bo *notify;

   struct nouveau_object *ntfy;
   struct nouveau_object *fence;
   /* Byte of the fence notifier word that holds each byte of the fence
    * value, from least to most significant. Only used on big-endian hosts.
    */
   uint8_t fence_byte[4];
   enum {
      NV30_FENCE_UNCALIBRATED,
      NV30_FENCE_CALIBRATING,
      NV30_FENCE_CALIBRATED,
   } fence_calibration;

   struct nouveau_object *query;
   struct nouveau_heap *query_heap;
   struct list_head queries;

   struct nouveau_object *null;
   struct nouveau_object *eng3d;
   struct nouveau_object *m2mf;
   struct nouveau_object *surf2d;
   struct nouveau_object *swzsurf;
   struct nouveau_object *sifm;

   /*XXX: nvfx state */
   struct nouveau_heap *vp_exec_heap;
   struct nouveau_heap *vp_data_heap;

   nir_shader_compiler_options fs_compiler_options;

   unsigned max_sample_count;

   /* the hardware state while there is no current context */
   struct nv30_graph_state save_state;
};

static inline struct nv30_screen *
nv30_screen(struct pipe_screen *pscreen)
{
   return (struct nv30_screen *)pscreen;
}

#endif
