/*
 * Copyright © 2025 Karol Herbst
 * SPDX-License-Identifier: MIT
 */

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "util/macros.h"
#include "util/ralloc.h"
#include "util/u_memory.h"
#include "util/u_inlines.h"

#include "nocl/nocl_cuda_public.h"

static const uint32_t NOCL_COMPILER_LOG_SIZE = 0x1000;

enum nocl_dbg {
   NOCL_DBG_32          = BITFIELD_BIT(0),
   NOCL_DBG_JIT_NO_OPTS = BITFIELD_BIT(1),
   NOCL_DBG_NIR         = BITFIELD_BIT(2),
   NOCL_DBG_PTX         = BITFIELD_BIT(3),
   NOCL_DBG_VERBOSE     = BITFIELD_BIT(4),
};

#define NOCL_CALL(func) nocl_error(nocl_dispatch.func)

static inline bool
nocl_error(CUresult err)
{
   if (err == CUDA_SUCCESS)
      return false;

   const char *err_str;
   if (nocl_dispatch.cuGetErrorString(err, &err_str)) {
      printf("NOCL-ERROR: UNKNOWN\n");
   } else {
      printf("NOCL-ERROR: %s\n", err_str);
   }

   return true;
}

struct nocl_screen {
   struct pipe_screen base;
#if CUDA_VERSION >= 12090
   CUlogsCallbackHandle verbose_handle;
#endif
   CUdevice cu_dev;
   CUcontext cu_ctx;
   struct disk_cache *disk_cache;
   uint32_t debug;
   uint16_t ptx;
   uint16_t sm;
   char name[128];
};

struct nocl_buffer {
   struct pipe_resource base;
   union {
      CUdeviceptr dptr;
      void *ptr;
   };
};

struct nocl_texture {
   struct pipe_resource base;
   CUarray cu_array;
};

struct nocl_program {
   CUmodule cu_mod;
   CUfunction cu_func;
   CUtexref *tex_refs;
   CUsurfref *surf_refs;

   uint32_t shared_size;
   uint32_t num_textures;
   uint32_t num_images;
};

struct nocl_context {
   struct pipe_context base;
   void *kernel_input;
   uint32_t kernel_input_size;
   uint32_t kernel_input_capacity;
   CUstream cu_stream;
   CUevent cu_timestamp_start;
   uint64_t timestamp_start;
   struct nocl_program *prog;
   struct pipe_sampler_view **sviews;
   struct pipe_sampler_states **samplers;
   struct pipe_image_view *iviews;
};

struct pipe_fence_handle {
   struct pipe_reference ref;
   CUevent cu_event;
};

struct nocl_transfer {
   struct pipe_transfer base;
   void *ptr;
};

struct pipe_query {
   CUevent cu_event_base;
   CUevent cu_event;
};

struct nocl_sampler_view {
   struct pipe_sampler_view base;
};

static inline struct nocl_screen*
nocl_screen(struct pipe_screen *pscreen)
{
   return (struct nocl_screen *)pscreen;
}

static inline struct nocl_screen*
nocl_screen_and_make_current(struct pipe_screen *pscreen)
{
   struct nocl_screen *nocl = nocl_screen(pscreen);
   NOCL_CALL(cuCtxSetCurrent(nocl->cu_ctx));
   return nocl;
}

static inline struct nocl_context*
nocl_context(struct pipe_context *pctx)
{
   return (struct nocl_context *)pctx;
}

static inline struct nocl_context*
nocl_context_and_make_current(struct pipe_context *pctx)
{
   nocl_screen_and_make_current(pctx->screen);
   return nocl_context(pctx);
}

static inline struct nocl_program*
nocl_program(void *prog)
{
   return (struct nocl_program *)prog;
}

static inline struct nocl_buffer*
nocl_buffer(struct pipe_resource *pres)
{
   assert(pres->target == PIPE_BUFFER);
   return (struct nocl_buffer *)pres;
}

static inline struct nocl_texture*
nocl_texture(struct pipe_resource *pres)
{
   assert(pres->target != PIPE_BUFFER);
   return (struct nocl_texture *)pres;
}

static inline struct nocl_transfer*
nocl_transfer(struct pipe_transfer *pxfer)
{
   return (struct nocl_transfer *)pxfer;
}

static inline struct nocl_sampler_view*
nocl_sampler_view(struct pipe_sampler_view *psview)
{
   return (struct nocl_sampler_view *)psview;
}

void nocl_finalize_nir(struct pipe_screen *pscreen, struct nir_shader *nir, bool optimize);
bool nocl_nir_lower_cf(struct nir_shader *nir);
bool nocl_nir_opt_algebraic_late(struct nir_shader *nir, const struct nocl_screen *nocl);
bool nocl_nir_lower_algebraic_late(struct nir_shader *nir, const struct nocl_screen *nocl);
struct nir_shader_compiler_options *nocl_get_nir_options(struct nocl_screen *nocl);
