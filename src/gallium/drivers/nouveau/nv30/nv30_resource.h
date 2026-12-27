#ifndef __NV30_RESOURCE_H__
#define __NV30_RESOURCE_H__

#include "nouveau_buffer.h"

void nv30_resource_screen_init(struct pipe_screen *);
void nv30_resource_init(struct pipe_context *);

struct nv30_surface {
   struct pipe_surface base;
   uint32_t offset;
   uint32_t pitch;
   uint32_t width;
   uint16_t height;
   uint16_t depth;
};

static inline struct nv30_surface *
nv30_surface(struct pipe_surface *ps)
{
   return (struct nv30_surface *)ps;
}

void
nv30_miptree_surface_init(struct nv30_surface *, struct pipe_resource *,
                          const struct pipe_surface *);

struct nv30_miptree_level {
   uint32_t offset;
   uint32_t pitch;
   uint32_t zslice_size;
};

struct nv30_miptree {
   struct nv04_resource base;
   struct nv30_miptree_level level[13];
   uint32_t uniform_pitch;
   uint32_t layer_size;
   bool swizzled;
   bool padded; /* levels padded to a power of two, see nv30_miptree_create() */
   /* The size of level 0 as laid out. It's larger than the resource's for the
    * NPOT cube and 3D textures that are stored scaled up, see
    * nv30_miptree_create().
    */
   unsigned width, height, depth;
   bool resampled;
   unsigned ms_mode;
   unsigned ms_x:1;
   unsigned ms_y:1;
};

static inline struct nv30_miptree *
nv30_miptree(struct pipe_resource *pt)
{
   return (struct nv30_miptree *)pt;
}

struct pipe_resource *
nv30_miptree_create(struct pipe_screen *, const struct pipe_resource *);

struct pipe_resource *
nv30_miptree_from_handle(struct pipe_screen *, const struct pipe_resource *,
                         struct winsys_handle *);

void
nv30_framebuffer_init(struct pipe_context *pctx,
                      const struct pipe_framebuffer_state *fb,
                      struct pipe_surface **cbufs,
                      struct pipe_surface **zsbuf);

bool
nv30_miptree_get_handle(struct pipe_screen *pscreen,
                        struct pipe_context *context,
                        struct pipe_resource *pt,
                        struct winsys_handle *handle,
                        unsigned usage);

void
nv30_miptree_destroy(struct pipe_screen *pscreen, struct pipe_resource *pt);

void
nv30_resource_copy_region(struct pipe_context *pipe,
                          struct pipe_resource *dst, unsigned dst_level,
                          unsigned dstx, unsigned dsty, unsigned dstz,
                          struct pipe_resource *src, unsigned src_level,
                          const struct pipe_box *src_box);

void
nv30_blit(struct pipe_context *pipe,
          const struct pipe_blit_info *blit_info);

struct nv30_context;

bool
nv30_zshadow_update(struct nv30_context *nv30,
                    const struct pipe_framebuffer_state *fb,
                    struct pipe_surface *hw_zsbuf);

void
nv30_zshadow_prepare(struct nv30_context *nv30, bool cleared);

void
nv30_zshadow_release(struct nv30_context *nv30);

void
nv30_cshadow_update(struct nv30_context *nv30,
                    const struct pipe_framebuffer_state *fb,
                    struct pipe_surface *hw_cbuf);

void
nv30_cshadow_prepare(struct nv30_context *nv30, bool cleared);

void
nv30_cshadow_release(struct nv30_context *nv30);

void
nv30_shadow_access(struct nv30_context *nv30, struct pipe_resource *res,
                   bool write);

void
nv30_shadow_flush(struct nv30_context *nv30, bool reload);

void
nv30_shadow_sample(struct nv30_context *nv30);

void
nv30_flush_resource(struct pipe_context *pipe,
                    struct pipe_resource *resource);

void *
nv30_miptree_transfer_map(struct pipe_context *pipe, struct pipe_resource *pt,
                          unsigned level, unsigned usage,
                          const struct pipe_box *box,
                          struct pipe_transfer **ptransfer);

void
nv30_miptree_transfer_unmap(struct pipe_context *pipe,
                            struct pipe_transfer *ptx);

#endif
