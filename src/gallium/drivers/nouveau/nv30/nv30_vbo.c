/*
 * Copyright 2012 Red Hat Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
 * OTHER DEALINGS IN THE SOFTWARE.
 *
 * Authors: Ben Skeggs
 *
 */

#include "util/format/u_format.h"
#include "util/u_draw.h"
#include "util/u_inlines.h"
#include "util/u_prim.h"
#include "translate/translate.h"

#include "nouveau_fence.h"
#include "nv_object.xml.h"
#include "nv30/nv30-40_3d.xml.h"
#include "nv30/nv30_context.h"
#include "nv30/nv30_format.h"
#include "nv30/nv30_winsys.h"

static void
nv30_emit_vtxattr(struct nv30_context *nv30, struct pipe_vertex_buffer *vb,
                  struct pipe_vertex_element *ve, unsigned attr)
{
   const unsigned nc = util_format_get_nr_components(ve->src_format);
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   struct nv04_resource *res = nv04_resource(vb->buffer.resource);
   const void *data;
   float v[4];

   data = nouveau_resource_map_offset(&nv30->base, res, vb->buffer_offset +
                                      ve->src_offset, NOUVEAU_BO_RD);

   util_format_unpack_rgba(ve->src_format, v, data, 1);

   switch (nc) {
   case 4:
      BEGIN_NV04(push, NV30_3D(VTX_ATTR_4F(attr)), 4);
      PUSH_DATAf(push, v[0]);
      PUSH_DATAf(push, v[1]);
      PUSH_DATAf(push, v[2]);
      PUSH_DATAf(push, v[3]);
      break;
   case 3:
      BEGIN_NV04(push, NV30_3D(VTX_ATTR_3F(attr)), 3);
      PUSH_DATAf(push, v[0]);
      PUSH_DATAf(push, v[1]);
      PUSH_DATAf(push, v[2]);
      break;
   case 2:
      BEGIN_NV04(push, NV30_3D(VTX_ATTR_2F(attr)), 2);
      PUSH_DATAf(push, v[0]);
      PUSH_DATAf(push, v[1]);
      break;
   case 1:
      BEGIN_NV04(push, NV30_3D(VTX_ATTR_1F(attr)), 1);
      PUSH_DATAf(push, v[0]);
      break;
   default:
      assert(0);
      break;
   }
}

static inline void
nv30_vbuf_range(struct nv30_context *nv30, int vbi,
                uint32_t *base, uint32_t *size)
{
   assert(nv30->vbo_max_index != ~0);
   *base = nv30->vbo_min_index * nv30->vertex->strides[vbi];
   *size = (nv30->vbo_max_index -
            nv30->vbo_min_index + 1) * nv30->vertex->strides[vbi];
}

static void
nv30_prevalidate_vbufs(struct nv30_context *nv30)
{
   struct pipe_vertex_buffer *vb;
   struct nv04_resource *buf;
   int i;
   uint32_t base, size;

   nv30->vbo_fifo = nv30->vbo_user = 0;

   for (i = 0; i < nv30->num_vtxbufs; i++) {
      vb = &nv30->vtxbuf[i];
      if (!nv30->vertex->strides[i] || !vb->buffer.resource) /* NOTE: user_buffer not implemented */
         continue;
      buf = nv04_resource(vb->buffer.resource);

      /* NOTE: user buffers with temporary storage count as mapped by GPU */
      if (!nouveau_resource_mapped_by_gpu(vb->buffer.resource)) {
         if (nv30->vbo_push_hint) {
            nv30->vbo_fifo = ~0;
            continue;
         } else {
            if (buf->status & NOUVEAU_BUFFER_STATUS_USER_MEMORY) {
               nv30->vbo_user |= 1 << i;
               assert(nv30->vertex->strides[i] > vb->buffer_offset);
               nv30_vbuf_range(nv30, i, &base, &size);
               nouveau_user_buffer_upload(&nv30->base, buf, base, size);
            } else {
               nouveau_buffer_migrate(&nv30->base, buf, NOUVEAU_BO_GART);
            }
            nv30->base.vbo_dirty = true;
         }
      }
   }
}

static void
nv30_update_user_vbufs(struct nv30_context *nv30)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   uint32_t base, offset, size;
   int i;
   uint32_t written = 0;

   for (i = 0; i < nv30->vertex->num_elements; i++) {
      struct pipe_vertex_element *ve = &nv30->vertex->pipe[i];
      const int b = ve->vertex_buffer_index;
      struct pipe_vertex_buffer *vb = &nv30->vtxbuf[b];
      struct nv04_resource *buf = nv04_resource(vb->buffer.resource);

      if (!(nv30->vbo_user & (1 << b)))
         continue;

      if (!nv30->vertex->strides[i]) {
         nv30_emit_vtxattr(nv30, vb, ve, i);
         continue;
      }
      nv30_vbuf_range(nv30, b, &base, &size);

      if (!(written & (1 << b))) {
         written |= 1 << b;
         nouveau_user_buffer_upload(&nv30->base, buf, base, size);
      }

      offset = vb->buffer_offset + ve->src_offset;

      BEGIN_NV04(push, NV30_3D(VTXBUF(i)), 1);
      PUSH_RESRC(push, NV30_3D(VTXBUF(i)), BUFCTX_VTXTMP, buf, offset,
                       NOUVEAU_BO_LOW | NOUVEAU_BO_RD,
                       0, NV30_3D_VTXBUF_DMA1);
   }
   nv30->base.vbo_dirty = true;
}

static inline void
nv30_release_user_vbufs(struct nv30_context *nv30)
{
   uint32_t vbo_user = nv30->vbo_user;

   while (vbo_user) {
      int i = ffs(vbo_user) - 1;
      vbo_user &= ~(1 << i);

      nouveau_buffer_release_gpu_storage(nv04_resource(nv30->vtxbuf[i].buffer.resource));
   }

   nouveau_bufctx_reset(nv30->bufctx, BUFCTX_VTXTMP);
}

void
nv30_vbo_validate(struct nv30_context *nv30)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   struct nv30_vertex_stateobj *vertex = nv30->vertex;
   struct pipe_vertex_element *ve;
   struct pipe_vertex_buffer *vb;
   unsigned i, redefine;

   nouveau_bufctx_reset(nv30->bufctx, BUFCTX_VTXBUF);
   if (!nv30->vertex || nv30->draw_flags)
      return;

   /* Without any enabled vertex array the hardware fetches no vertices and
    * draws nothing. Let the draw module emit the vertices instead.
    */
   if (!vertex->num_elements) {
      nv30->draw_flags |= NV30_NEW_VERTEX;
      return;
   }

   if (unlikely(vertex->need_conversion || vertex->no_arrays) ||
       nv30->vbo_bias_fifo) {
      nv30->vbo_fifo = ~0;
      nv30->vbo_user = 0;
   } else {
      nv30_prevalidate_vbufs(nv30);
   }

   if (!PUSH_SPACE(push, 128))
      return;

   redefine = MAX2(vertex->num_elements, nv30->state.num_vtxelts);
   if (redefine == 0)
      return;

   BEGIN_NV04(push, NV30_3D(VTXFMT(0)), redefine);

   for (i = 0; i < vertex->num_elements; i++) {
      ve = &vertex->pipe[i];
      vb = &nv30->vtxbuf[ve->vertex_buffer_index];

      if (likely(vertex->strides[ve->vertex_buffer_index]) || nv30->vbo_fifo)
         PUSH_DATA (push, (vertex->strides[ve->vertex_buffer_index] << 8) | vertex->element[i].state);
      else
         PUSH_DATA (push, NV30_3D_VTXFMT_TYPE_V32_FLOAT);
   }

   for (; i < nv30->state.num_vtxelts; i++) {
      PUSH_DATA (push, NV30_3D_VTXFMT_TYPE_V32_FLOAT);
   }

   for (i = 0; i < vertex->num_elements; i++) {
      struct nv04_resource *res;
      unsigned offset;
      bool user;

      ve = &vertex->pipe[i];
      vb = &nv30->vtxbuf[ve->vertex_buffer_index];
      user = (nv30->vbo_user & (1 << ve->vertex_buffer_index));

      res = nv04_resource(vb->buffer.resource);

      if (nv30->vbo_fifo || unlikely(ve->src_stride == 0)) {
         if (!nv30->vbo_fifo)
            nv30_emit_vtxattr(nv30, vb, ve, i);
         continue;
      }

      offset = ve->src_offset + vb->buffer_offset;

      BEGIN_NV04(push, NV30_3D(VTXBUF(i)), 1);
      PUSH_RESRC(push, NV30_3D(VTXBUF(i)), user ? BUFCTX_VTXTMP : BUFCTX_VTXBUF,
                       res, offset, NOUVEAU_BO_LOW | NOUVEAU_BO_RD,
                       0, NV30_3D_VTXBUF_DMA1);
   }

   nv30->state.num_vtxelts = vertex->num_elements;
}

static void *
nv30_vertex_state_create(struct pipe_context *pipe, unsigned num_elements,
                         const struct pipe_vertex_element *elements)
{
    struct nv30_vertex_stateobj *so;
    struct translate_key transkey;
    unsigned i;

    so = CALLOC(1, sizeof(*so) + sizeof(*so->element) * num_elements);
    if (!so)
        return NULL;
    memcpy(so->pipe, elements, sizeof(*elements) * num_elements);
    so->num_elements = num_elements;
    so->need_conversion = false;
    /* Without an enabled array the hardware fetches no vertices, so a draw
     * that uses only constant attributes has to push them inline.
     */
    so->no_arrays = true;

    transkey.nr_elements = 0;
    transkey.output_stride = 0;

    for (i = 0; i < num_elements; i++) {
        const struct pipe_vertex_element *ve = &elements[i];
        const unsigned vbi = ve->vertex_buffer_index;
        enum pipe_format fmt = ve->src_format;

        so->element[i].state = nv30_vtxfmt(pipe->screen, fmt)->hw;
        if (!so->element[i].state) {
            switch (util_format_get_nr_components(fmt)) {
            case 1: fmt = PIPE_FORMAT_R32_FLOAT; break;
            case 2: fmt = PIPE_FORMAT_R32G32_FLOAT; break;
            case 3: fmt = PIPE_FORMAT_R32G32B32_FLOAT; break;
            case 4: fmt = PIPE_FORMAT_R32G32B32A32_FLOAT; break;
            default:
                assert(0);
                FREE(so);
                return NULL;
            }
            so->element[i].state = nv30_vtxfmt(pipe->screen, fmt)->hw;
            so->need_conversion = true;
        }

        if (1) {
            unsigned j = transkey.nr_elements++;

            transkey.element[j].type = TRANSLATE_ELEMENT_NORMAL;
            transkey.element[j].input_format = ve->src_format;
            transkey.element[j].input_buffer = vbi;
            transkey.element[j].input_offset = ve->src_offset;
            transkey.element[j].instance_divisor = ve->instance_divisor;

            transkey.element[j].output_format = fmt;
            transkey.element[j].output_offset = transkey.output_stride;
            transkey.output_stride += (util_format_get_stride(fmt, 1) + 3) & ~3;
        }
        so->strides[vbi] = ve->src_stride;
        if (ve->src_stride)
            so->no_arrays = false;
    }

    so->translate = translate_create(&transkey);
    so->vtx_size = transkey.output_stride / 4;
    so->vtx_per_packet_max = NV04_PFIFO_MAX_PACKET_LEN / MAX2(so->vtx_size, 1);
    return so;
}

static void
nv30_vertex_state_delete(struct pipe_context *pipe, void *hwcso)
{
   struct nv30_vertex_stateobj *so = hwcso;

   if (so->translate)
      so->translate->release(so->translate);
   FREE(hwcso);
}

static void
nv30_vertex_state_bind(struct pipe_context *pipe, void *hwcso)
{
   struct nv30_context *nv30 = nv30_context(pipe);

   nv30->vertex = hwcso;
   nv30->dirty |= NV30_NEW_VERTEX;
}

/* Most vertices in one VB_VERTEX_BATCH or VB_INDEX_BATCH packet. */
#define NV30_BATCH_MAX (2047 * 256)

/* Words needed for a VB_VERTEX_BATCH or VB_INDEX_BATCH primitive, including
 * VERTEX_BEGIN_END and its STOP.
 */
static inline unsigned
nv30_batch_words(unsigned count)
{
   return 4 + DIV_ROUND_UP(count, NV30_BATCH_MAX) + DIV_ROUND_UP(count, 256);
}

static void
nv30_draw_arrays(struct nv30_context *nv30,
                 unsigned mode, unsigned start, unsigned count,
                 unsigned instance_count)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   unsigned prim;

   prim = nv30_prim_gl(mode);

   nv30_reserve_prim(push, nv30_batch_words(count));
   BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
   PUSH_DATA (push, prim);
   while (count) {
      unsigned npush  = MIN2(count, NV30_BATCH_MAX);
      unsigned wpush  = ((npush + 255) & ~255) >> 8;

      count -= npush;

      BEGIN_NI04(push, NV30_3D(VB_VERTEX_BATCH), wpush);
      while (npush >= 256) {
         PUSH_DATA (push, 0xff000000 | start);
         start += 256;
         npush -= 256;
      }

      if (npush)
         PUSH_DATA (push, ((npush - 1) << 24) | start);
   }
   BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
   PUSH_DATA (push, NV30_3D_VERTEX_BEGIN_END_STOP);
}

static void
nv30_draw_elements_inline_u08(struct nouveau_pushbuf *push, const uint8_t *map,
                              unsigned start, unsigned count)
{
   map += start;

   if (count & 1) {
      BEGIN_NV04(push, NV30_3D(VB_ELEMENT_U32), 1);
      PUSH_DATA (push, *map++);
   }

   count >>= 1;
   while (count) {
      unsigned npush = MIN2(count, NV04_PFIFO_MAX_PACKET_LEN);
      count -= npush;

      BEGIN_NI04(push, NV30_3D(VB_ELEMENT_U16), npush);
      while (npush--) {
         PUSH_DATA (push, (map[1] << 16) | map[0]);
         map += 2;
      }
   }

}

static void
nv30_draw_elements_inline_u16(struct nouveau_pushbuf *push, const uint16_t *map,
                              unsigned start, unsigned count)
{
   map += start;

   if (count & 1) {
      BEGIN_NV04(push, NV30_3D(VB_ELEMENT_U32), 1);
      PUSH_DATA (push, *map++);
   }

   count >>= 1;
   while (count) {
      unsigned npush = MIN2(count, NV04_PFIFO_MAX_PACKET_LEN);
      count -= npush;

      BEGIN_NI04(push, NV30_3D(VB_ELEMENT_U16), npush);
      while (npush--) {
         PUSH_DATA (push, (map[1] << 16) | map[0]);
         map += 2;
      }
   }
}

static void
nv30_draw_elements_inline_u32(struct nouveau_pushbuf *push, const uint32_t *map,
                              unsigned start, unsigned count)
{
   map += start;

   while (count) {
      const unsigned nr = MIN2(count, NV04_PFIFO_MAX_PACKET_LEN);

      BEGIN_NI04(push, NV30_3D(VB_ELEMENT_U32), nr);
      PUSH_DATAp(push, map, nr);

      map += nr;
      count -= nr;
   }
}

static void
nv30_draw_elements_inline_u32_short(struct nouveau_pushbuf *push,
                                    const uint32_t *map,
                                    unsigned start, unsigned count)
{
   map += start;

   if (count & 1) {
      BEGIN_NV04(push, NV30_3D(VB_ELEMENT_U32), 1);
      PUSH_DATA (push, *map++);
   }

   count >>= 1;
   while (count) {
      unsigned npush = MIN2(count, NV04_PFIFO_MAX_PACKET_LEN);
      count -= npush;

      BEGIN_NI04(push, NV30_3D(VB_ELEMENT_U16), npush);
      while (npush--) {
         PUSH_DATA (push, (map[1] << 16) | map[0]);
         map += 2;
      }
   }
}

static bool
nv30_hw_idxbuf(struct nv30_context *nv30, const struct pipe_draw_info *info)
{
   return nv30->screen->eng3d->oclass == NV40_3D_CLASS &&
          info->index_size > 1 && !info->has_user_indices;
}

static void
nv30_emit_idxbuf(struct nv30_context *nv30, const struct pipe_draw_info *info)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   struct nv04_resource *res = nv04_resource(info->index.resource);

   assert(nouveau_resource_mapped_by_gpu(&res->base));

   BEGIN_NV04(push, NV30_3D(IDXBUF_OFFSET), 2);
   PUSH_RESRC(push, NV30_3D(IDXBUF_OFFSET), BUFCTX_IDXBUF, res, 0,
                    NOUVEAU_BO_LOW | NOUVEAU_BO_RD, 0, 0);
   PUSH_MTHD (push, NV30_3D(IDXBUF_FORMAT), BUFCTX_IDXBUF, res->bo,
                    (info->index_size == 2) ? 0x00000010 : 0x00000000,
                    res->domain | NOUVEAU_BO_RD,
                    0, NV30_3D_IDXBUF_FORMAT_DMA1);
}

static void
nv30_draw_elements(struct nv30_context *nv30, bool shorten,
                   const struct pipe_draw_info *info,
                   unsigned mode, unsigned start, unsigned count,
                   unsigned instance_count, int32_t index_bias,
		   unsigned index_size)
{
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   struct nouveau_object *eng3d = nv30->screen->eng3d;
   unsigned prim = nv30_prim_gl(mode);

   if (eng3d->oclass >= NV40_3D_CLASS && index_bias != nv30->state.index_bias) {
      BEGIN_NV04(push, NV40_3D(VB_ELEMENT_BASE), 1);
      PUSH_DATA (push, index_bias);
      nv30->state.index_bias = index_bias;
   }

   if (nv30_hw_idxbuf(nv30, info)) {
      nv30_reserve_prim(push, nv30_batch_words(count));
      BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
      PUSH_DATA (push, prim);
      while (count) {
         unsigned npush  = MIN2(count, NV30_BATCH_MAX);
         unsigned wpush  = ((npush + 255) & ~255) >> 8;

         count -= npush;

         BEGIN_NI04(push, NV30_3D(VB_INDEX_BATCH), wpush);
         while (npush >= 256) {
            PUSH_DATA (push, 0xff000000 | start);
            start += 256;
            npush -= 256;
         }

         if (npush)
            PUSH_DATA (push, ((npush - 1) << 24) | start);
      }
      BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
      PUSH_DATA (push, NV30_3D_VERTEX_BEGIN_END_STOP);
   } else {
      const void *data;
      if (!info->has_user_indices)
         data = nouveau_resource_map_offset(&nv30->base,
                                            nv04_resource(info->index.resource),
                                            0, NOUVEAU_BO_RD);
      else
         data = info->index.user;
      if (!data)
         return;

      /* An odd element, then pairs of 16-bit elements or one 32-bit
       * element per word, plus a header per packet.
       */
      const bool wide = index_size == 4 && !shorten;
      const unsigned max = (NV30_PRIM_MAX_WORDS - 32) * (wide ? 1 : 2);

      while (count) {
         unsigned n = count, step;

         nv30_split_prim(info, info->primitive_restart, max, &n, &step);

         unsigned words = wide ?
            n + DIV_ROUND_UP(n, NV04_PFIFO_MAX_PACKET_LEN) :
            2 + n / 2 + DIV_ROUND_UP(n / 2, NV04_PFIFO_MAX_PACKET_LEN);
         nv30_reserve_prim(push, 4 + words);
         BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
         PUSH_DATA (push, prim);
         switch (index_size) {
         case 1:
            nv30_draw_elements_inline_u08(push, data, start, n);
            break;
         case 2:
            nv30_draw_elements_inline_u16(push, data, start, n);
            break;
         case 4:
            if (shorten)
               nv30_draw_elements_inline_u32_short(push, data, start, n);
            else
               nv30_draw_elements_inline_u32(push, data, start, n);
            break;
         default:
            assert(0);
            return;
         }
         BEGIN_NV04(push, NV30_3D(VERTEX_BEGIN_END), 1);
         PUSH_DATA (push, NV30_3D_VERTEX_BEGIN_END_STOP);

         start += step;
         count -= step;
      }
   }
}

static void
nv30_draw_vbo_pass(struct pipe_context *pipe, const struct pipe_draw_info *info,
                   unsigned drawid_offset,
                   const struct pipe_draw_indirect_info *indirect,
                   const struct pipe_draw_start_count_bias *draws)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   int i;

   if (!info->primitive_restart &&
       !u_trim_pipe_prim(info->mode, (unsigned*)&draws[0].count))
      return;

   /* For picking only a few vertices from a large user buffer, push is better,
    * if index count is larger and we expect repeated vertices, suggest upload.
    */
   nv30->vbo_push_hint = /* the 64 is heuristic */
      !(info->index_size &&
        info->index_bounds_valid &&
        ((info->max_index - info->min_index + 64) < draws[0].count));

   if (info->index_bounds_valid) {
      nv30->vbo_min_index = info->min_index;
      nv30->vbo_max_index = info->max_index;
   } else {
      nv30->vbo_min_index = 0;
      nv30->vbo_max_index = ~0;
   }

   /* NV30-class 3D has no index bias method, so let the push path add the
    * bias to the vertex fetches.
    */
   bool bias_fifo = info->index_size && draws[0].index_bias &&
                    nv30->screen->eng3d->oclass < NV40_3D_CLASS;
   if (bias_fifo != nv30->vbo_bias_fifo) {
      nv30->vbo_bias_fifo = bias_fifo;
      nv30->dirty |= NV30_NEW_ARRAYS;
   }

   if (nv30->vbo_push_hint != !!nv30->vbo_fifo)
      nv30->dirty |= NV30_NEW_ARRAYS;

   if (nv30->vbo_user && !(nv30->dirty & (NV30_NEW_VERTEX | NV30_NEW_ARRAYS)))
      nv30_update_user_vbufs(nv30);

   /* Must precede nv30_state_validate(); see PUSH_MTHDl(). */
   if (nv30_hw_idxbuf(nv30, info))
      nv30_emit_idxbuf(nv30, info);

   nv30_state_validate(nv30, ~0, true);
   if (nv30->draw_flags) {
      nv30_render_vbo(pipe, info, drawid_offset, &draws[0]);
      PUSH_RESET(push, BUFCTX_IDXBUF);
      return;
   } else
   if (nv30->vbo_fifo) {
      nv30_push_vbo(nv30, info, &draws[0]);
      return;
   }

   for (i = 0; i < nv30->num_vtxbufs && !nv30->base.vbo_dirty; ++i) {
      if (!nv30->vtxbuf[i].buffer.resource)
         continue;
      if (nv30->vtxbuf[i].buffer.resource->flags & PIPE_RESOURCE_FLAG_MAP_COHERENT)
         nv30->base.vbo_dirty = true;
   }

   if (!nv30->base.vbo_dirty && info->index_size && !info->has_user_indices &&
       info->index.resource->flags & PIPE_RESOURCE_FLAG_MAP_COHERENT)
      nv30->base.vbo_dirty = true;

   if (nv30->base.vbo_dirty) {
      BEGIN_NV04(push, NV30_3D(VTX_CACHE_INVALIDATE_1710), 1);
      PUSH_DATA (push, 0);
      nv30->base.vbo_dirty = false;
   }

   if (!info->index_size) {
      nv30_draw_arrays(nv30,
                       info->mode, draws[0].start, draws[0].count,
                       info->instance_count);
   } else {
      bool shorten = info->index_bounds_valid && info->max_index <= 65535;

      if (info->primitive_restart != nv30->state.prim_restart) {
         if (info->primitive_restart) {
            BEGIN_NV04(push, NV40_3D(PRIM_RESTART_ENABLE), 2);
            PUSH_DATA (push, 1);
            PUSH_DATA (push, info->restart_index);

            if (info->restart_index > 65535)
               shorten = false;
         } else {
            BEGIN_NV04(push, NV40_3D(PRIM_RESTART_ENABLE), 1);
            PUSH_DATA (push, 0);
         }
         nv30->state.prim_restart = info->primitive_restart;
      } else
      if (info->primitive_restart) {
         BEGIN_NV04(push, NV40_3D(PRIM_RESTART_INDEX), 1);
         PUSH_DATA (push, info->restart_index);

         if (info->restart_index > 65535)
            shorten = false;
      }

      nv30_draw_elements(nv30, shorten, info,
                         info->mode, draws[0].start, draws[0].count,
                         info->instance_count, draws[0].index_bias, info->index_size);
   }

   PUSH_RESET(push, BUFCTX_IDXBUF);
   nv30_state_release(nv30);
   nv30_release_user_vbufs(nv30);
}

static void
nv30_set_face_pass(struct nv30_context *nv30, bool back, uint32_t cull)
{
   if (nv30->state.face_back != back) {
      nv30->state.face_back = back;
      nv30->dirty |= NV30_NEW_FRAGCONST;
   }
   if (nv30->state.face_cull != cull) {
      nv30->state.face_cull = cull;
      nv30->dirty |= NV30_NEW_RASTERIZER;
   }
}

/* NV3x fragment programs have no facing input, so a program that reads it
 * takes the facing from a constant instead (see nvfx_fragprog.c). Draw
 * the front faces with that constant set to 1.0 while the back faces are
 * culled, then the other way around.
 */
static void
nv30_draw_vbo_faces(struct pipe_context *pipe,
                    const struct pipe_draw_info *info,
                    unsigned drawid_offset,
                    const struct pipe_draw_indirect_info *indirect,
                    const struct pipe_draw_start_count_bias *draws)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nv30_fragprog *fp = nv30->fragprog.program;
   const struct pipe_rasterizer_state *rast;
   bool tris;

   if (nv30->screen->eng3d->oclass >= NV40_3D_CLASS ||
       !fp || !fp->info.uses_frontface || !nv30->rast) {
      nv30_draw_vbo_pass(pipe, info, drawid_offset, indirect, draws);
      return;
   }

   rast = &nv30->rast->pipe;
   tris = u_reduced_prim(info->mode) == MESA_PRIM_TRIANGLES;

   /* Points and lines are always front facing. Unfilled polygons go
    * through the draw module as points and lines, which culling would not
    * separate, so they are treated as front facing too unless only back
    * faces are drawn.
    */
   if (tris && rast->cull_face == PIPE_FACE_FRONT) {
      nv30_set_face_pass(nv30, true, 0);
      nv30_draw_vbo_pass(pipe, info, drawid_offset, indirect, draws);
   } else if (!tris || rast->cull_face != PIPE_FACE_NONE ||
              rast->fill_front != PIPE_POLYGON_MODE_FILL ||
              rast->fill_back != PIPE_POLYGON_MODE_FILL) {
      nv30_set_face_pass(nv30, false, 0);
      nv30_draw_vbo_pass(pipe, info, drawid_offset, indirect, draws);
   } else {
      nv30_set_face_pass(nv30, false, NV30_3D_CULL_FACE_BACK);
      nv30_draw_vbo_pass(pipe, info, drawid_offset, indirect, draws);
      nv30_set_face_pass(nv30, true, NV30_3D_CULL_FACE_FRONT);
      nv30_draw_vbo_pass(pipe, info, drawid_offset, indirect, draws);
   }

   nv30_set_face_pass(nv30, false, 0);
}

static void
nv30_set_blend_pass(struct nv30_context *nv30, unsigned pass)
{
   if (nv30->state.blend_pass != pass) {
      nv30->state.blend_pass = pass;
      nv30->dirty |= NV30_NEW_BLEND;
   }
}

/* NV3x has a single blend equation for color and alpha: draw the color
 * channels and alpha in separate passes when they differ.
 */
static void
nv30_draw_vbo(struct pipe_context *pipe, const struct pipe_draw_info *info,
              unsigned drawid_offset,
              const struct pipe_draw_indirect_info *indirect,
              const struct pipe_draw_start_count_bias *draws,
              unsigned num_draws)
{
   struct nv30_context *nv30 = nv30_context(pipe);
   struct nouveau_pushbuf *push = nv30->base.pushbuf;
   uint32_t cmask;

   /* one draw at a time, or the passes would draw everything twice */
   if (num_draws > 1) {
      util_draw_multi(pipe, info, drawid_offset, indirect, draws, num_draws);
      return;
   }

   if (!indirect && (!draws[0].count || !info->instance_count))
      return;

   /* Before anything else, as loading the temporary color buffer or zeta
    * may use the blitter, which replaces most of the state, and the passes
    * below cull and mask.
    */
   nv30_shadow_sample(nv30);
   nv30_cshadow_prepare(nv30, false);
   nv30_zshadow_prepare(nv30, false);

   if (!nv30->blend || !nv30->blend->split) {
      nv30_draw_vbo_faces(pipe, info, drawid_offset, indirect, draws);
      return;
   }

   cmask = nv30->blend->cmask;
   if ((cmask & ~NV30_3D_COLOR_MASK_A) && (cmask & NV30_3D_COLOR_MASK_A)) {
      /* the alpha pass counts the samples */
      bool count = nv30->occlusion_queries;

      if (count) {
         BEGIN_NV04(push, NV30_3D(QUERY_ENABLE), 1);
         PUSH_DATA (push, 0);
      }
      nv30->state.zs_readonly = true;
      nv30->dirty |= NV30_NEW_ZSA;
      nv30_set_blend_pass(nv30, NV30_BLEND_PASS_RGB);
      nv30_draw_vbo_faces(pipe, info, drawid_offset, indirect, draws);
      nv30->state.zs_readonly = false;
      nv30->dirty |= NV30_NEW_ZSA;
      if (count) {
         BEGIN_NV04(push, NV30_3D(QUERY_ENABLE), 1);
         PUSH_DATA (push, 1);
      }
   }
   nv30_set_blend_pass(nv30, (cmask & NV30_3D_COLOR_MASK_A) ?
                             NV30_BLEND_PASS_ALPHA : NV30_BLEND_PASS_RGB);
   nv30_draw_vbo_faces(pipe, info, drawid_offset, indirect, draws);
   nv30_set_blend_pass(nv30, 0);
}

void
nv30_vbo_init(struct pipe_context *pipe)
{
   pipe->create_vertex_elements_state = nv30_vertex_state_create;
   pipe->delete_vertex_elements_state = nv30_vertex_state_delete;
   pipe->bind_vertex_elements_state = nv30_vertex_state_bind;
   pipe->draw_vbo = nv30_draw_vbo;
   pipe->draw_vbo_buffers = util_draw_vbo_buffers;
}
