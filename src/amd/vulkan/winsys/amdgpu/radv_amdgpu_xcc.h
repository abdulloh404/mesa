/* SPDX-License-Identifier: MIT */

struct radv_xcc_pending {
   struct radeon_winsys_bo *bo;
   struct radeon_winsys_bo *flags_bo;
   struct radv_xcc_pending *next;
   uint32_t *source;
   unsigned num_ibs;
   unsigned sizes[RADV_MAX_IBS_PER_SUBMIT];
   struct drm_amdgpu_cs_chunk_ib ibs[8];
};

static void
radv_xcc_pending_free(struct radv_xcc_pending *pending)
{
   if (pending)
      free(pending->source);
   free(pending);
}

static void
radv_xcc_cleanup(struct radv_amdgpu_ctx *ctx, bool wait)
{
   simple_mtx_lock(&ctx->xcc_mutex);
   struct radv_xcc_pending **link = &ctx->xcc_pending;
   while (*link) {
      struct radv_xcc_pending *entry = *link;
      bool busy = true;
      int r = ac_drm_bo_wait_for_idle(ctx->ws->dev, radv_amdgpu_winsys_bo(entry->bo)->bo,
                                     wait ? 10000000000ull : 0, &busy);
      if (!wait && (r || busy)) {
         link = &entry->next;
         continue;
      }
      *link = entry->next;
      ctx->ws->base.buffer_destroy(&ctx->ws->base, entry->bo);
      ctx->ws->base.buffer_destroy(&ctx->ws->base, entry->flags_bo);
      radv_xcc_pending_free(entry);
   }
   simple_mtx_unlock(&ctx->xcc_mutex);
}

static bool
radv_xcc_shared_write(const uint32_t *packet, unsigned words)
{
   unsigned op = (packet[0] >> 8) & 0xff;
   unsigned dst = words >= 2 ? (packet[1] >> 8) & 0xf : 0;
   if (op == PKT3_WRITE_DATA && words >= 5)
      return dst == 2 || dst == 5;
   if (op == PKT3_COPY_DATA && words >= 6)
      return dst == COPY_DATA_DST_MEM_GRBM || dst == COPY_DATA_TC_L2 || dst == COPY_DATA_DST_MEM;
   if (op == PKT3_RELEASE_MEM && words >= 8) {
      unsigned data = (packet[2] >> 29) & 7;
      return data == EOP_DATA_SEL_VALUE_32BIT || data == EOP_DATA_SEL_VALUE_64BIT ||
             data == EOP_DATA_SEL_TIMESTAMP;
   }
   return false;
}

static unsigned
radv_xcc_barrier(uint32_t *dst, uint64_t flags, unsigned xcc, unsigned epoch)
{
   unsigned n = 0;
   dst[n++] = 0xc0004602;
   dst[n++] = 0x407;
   dst[n++] = 0xc0055802;
   dst[n++] = 0x08c40000;
   dst[n++] = UINT32_MAX;
   dst[n++] = 0xff;
   dst[n++] = 0;
   dst[n++] = 0;
   dst[n++] = 10;
   uint64_t address = flags + xcc * 64;
   dst[n++] = 0xc0033700;
   dst[n++] = 0x00100500;
   dst[n++] = address;
   dst[n++] = address >> 32;
   dst[n++] = epoch;
   unsigned first = xcc == 7 ? 0 : 8;
   unsigned end = xcc == 7 ? 7 : 9;
   for (unsigned i = first; i < end; i++) {
      address = flags + i * 64;
      dst[n++] = 0xc0053c00;
      dst[n++] = 0x15;
      dst[n++] = address;
      dst[n++] = address >> 32;
      dst[n++] = epoch;
      dst[n++] = UINT32_MAX;
      dst[n++] = 0x80000004;
   }
   if (xcc == 7) {
      address = flags + 8 * 64;
      dst[n++] = 0xc0033700;
      dst[n++] = 0x00100500;
      dst[n++] = address;
      dst[n++] = address >> 32;
      dst[n++] = epoch;
   }
   return n;
}

static bool
radv_xcc_acquire_covered(const uint32_t *packet, unsigned words)
{
   return words == 7 && packet[0] == 0xc0055802 &&
          !(packet[1] & ~0x88c40008u) &&
          packet[2] == UINT32_MAX && packet[3] == 0xff &&
          !packet[4] && !packet[5] && packet[6] == 10;
}

static bool
radv_xcc_sync_packet(unsigned op)
{
   return op == PKT3_EVENT_WRITE || op == PKT3_ACQUIRE_MEM || op == PKT3_SURFACE_SYNC ||
          op == PKT3_RELEASE_MEM || op == PKT3_WAIT_REG_MEM || op == PKT3_PFP_SYNC_ME;
}

static int
radv_xcc_chain(uint32_t *stream, unsigned words, unsigned capacity, uint64_t va, unsigned *first_words)
{
   const unsigned max_words = 0xffff8;
   if (words <= max_words) {
      *first_words = words;
      return 0;
   }
   struct radv_xcc_segment {
      unsigned source, words, target, padded;
   };
   unsigned allocated = words / (max_words - 4) + 2;
   struct radv_xcc_segment *segments = malloc((size_t)allocated * sizeof(*segments));
   if (!segments)
      return -ENOMEM;
   unsigned count = 0, source = 0;
   uint64_t target = 0;
   int ret = 0;
   while (source < words) {
      unsigned end = source, protected_end = source, cut = source;
      while (end < words) {
         uint32_t h = stream[end];
         unsigned size = h == 0xffff1000 ? 1 : ((h >> 16) & 0x3fff) + 2;
         if (size > words - end || size > max_words - 4 - (end - source))
            break;
         if (((h >> 8) & 0xff) == PKT3_COND_EXEC) {
            if (size != 5 || (stream[end + 4] & 0x3fff) > words - end - size) {
               ret = -EINVAL;
               goto done;
            }
            protected_end = MAX2(protected_end, end + size + (stream[end + 4] & 0x3fff));
         }
         end += size;
         if (end >= protected_end)
            cut = end;
      }
      if (cut == source) {
         ret = -EINVAL;
         goto done;
      }
      if (count == allocated) {
         allocated *= 2;
         void *next = realloc(segments, (size_t)allocated * sizeof(*segments));
         if (!next) {
            ret = -ENOMEM;
            goto done;
         }
         segments = next;
      }
      unsigned payload = cut - source;
      unsigned padded = align64(payload + (cut < words ? 4 : 0), 8);
      if (target + padded > capacity) {
         ret = -ENOMEM;
         goto done;
      }
      segments[count++] = (struct radv_xcc_segment){source, payload, target, padded};
      target += padded;
      source = cut;
   }
   for (unsigned i = count; i-- > 0;) {
      const struct radv_xcc_segment *s = &segments[i];
      uint32_t *dst = stream + s->target;
      memmove(dst, stream + s->source, (size_t)s->words * 4);
      unsigned tail = s->padded - (i + 1 < count ? 4 : 0);
      for (unsigned j = s->words; j < tail; j++)
         dst[j] = 0xffff1000;
      if (i + 1 < count) {
         uint64_t next_va = va + (uint64_t)segments[i + 1].target * 4;
         dst[tail] = 0xc0023f00;
         dst[tail + 1] = next_va;
         dst[tail + 2] = next_va >> 32;
         dst[tail + 3] = segments[i + 1].padded | S_3F3_CHAIN(1) | S_3F3_VALID(1);
      }
   }
   *first_words = segments[0].padded;
done:
   free(segments);
   return ret;
}

static int
radv_xcc_submit_cached(struct radv_amdgpu_ctx *ctx, struct radv_amdgpu_cs_request *request,
                       unsigned num_chunks, const struct drm_amdgpu_cs_chunk *chunks, uint32_t **source)
{
   struct radeon_winsys *ws = &ctx->ws->base;
   uint64_t total = 0, dispatches = 0, shared_writes = 0, sync_packets = 0;
   unsigned max_ib_size = 0, conditionals = 0;
   uint32_t tmpring = 0;
   for (unsigned i = 0; i < request->number_of_ibs; i++) {
      const struct radv_amdgpu_cs_ib_info *ib = &request->ibs[i];
      if (!ib->cpu || ib->ip_type != AMD_IP_COMPUTE)
         return -EINVAL;
      for (unsigned dw = 0; dw < ib->size;) {
         uint32_t h = ib->cpu[dw];
         unsigned words = h == 0xffff1000 ? 1 : ((h >> 16) & 0x3fff) + 2;
         unsigned op = (h >> 8) & 0xff;
         if ((h >> 30) != 3 || dw + words > ib->size || op == 0x3f)
            return -EINVAL;
         if (op == 0x76 && words >= 3 && ib->cpu[dw + 1] == (0xb860 - 0xb000) / 4)
            tmpring = ib->cpu[dw + 2];
         dispatches += op == 0x15 || op == 0x16;
         shared_writes += radv_xcc_shared_write(ib->cpu + dw, words);
         sync_packets += radv_xcc_sync_packet(op);
         if (op == PKT3_COND_EXEC) {
            if (words != 5 || (ib->cpu[dw + 4] & 0x3fff) > ib->size - dw - words)
               return -EINVAL;
            conditionals++;
         }
         dw += words;
      }
      total += ib->size;
      max_ib_size = MAX2(max_ib_size, ib->size);
   }
   uint64_t stride64 = total + dispatches * 5 + (sync_packets + shared_writes * 2 + 1) * 96 + 16;
   stride64 = align64(stride64 + (stride64 / 0x7fff0 + 2) * 16, 1024);
   if (stride64 > UINT32_MAX)
      return -ENOMEM;
   unsigned stride = stride64;
   struct radv_xcc_pending *pending = NULL;
   struct radeon_winsys_bo *bo = NULL;
   struct radeon_winsys_bo *flags_bo = NULL;
   uint64_t bytes = (uint64_t)stride * 4 * 8;
   simple_mtx_lock(&ctx->xcc_mutex);
   struct radv_xcc_pending **link = &ctx->xcc_pending;
   while (*link) {
      bool busy = true;
      struct radv_xcc_pending *entry = *link;
      if (entry->bo->size >= bytes &&
          !ac_drm_bo_wait_for_idle(ctx->ws->dev, radv_amdgpu_winsys_bo(entry->bo)->bo, 0, &busy) && !busy) {
         pending = entry;
         *link = entry->next;
         bo = entry->bo;
         flags_bo = entry->flags_bo;
         break;
      }
      link = &entry->next;
   }
   simple_mtx_unlock(&ctx->xcc_mutex);
   if (!bo && ws->buffer_create(ws, bytes, 4096, RADEON_DOMAIN_GTT,
                         RADEON_FLAG_CPU_ACCESS | RADEON_FLAG_NO_INTERPROCESS_SHARING,
                         RADV_BO_PRIORITY_CS, 0, &bo) != VK_SUCCESS)
      return -ENOMEM;
   if (!flags_bo && ws->buffer_create(ws, 4096, 4096, RADEON_DOMAIN_VRAM,
                                     RADEON_FLAG_CPU_ACCESS | RADEON_FLAG_NO_INTERPROCESS_SHARING |
                                        RADEON_FLAG_GL2_BYPASS,
                                     RADV_BO_PRIORITY_FENCE, 0, &flags_bo) != VK_SUCCESS) {
      ws->buffer_destroy(ws, bo);
      radv_xcc_pending_free(pending);
      return -ENOMEM;
   }
   uint32_t *map = radv_buffer_map(ws, bo);
   void *flags_map = radv_buffer_map(ws, flags_bo);
   if (!map || !flags_map) {
      ws->buffer_destroy(ws, bo);
      ws->buffer_destroy(ws, flags_bo);
      radv_xcc_pending_free(pending);
      return -ENOMEM;
   }
   bool reuse = pending && pending->source && pending->num_ibs == request->number_of_ibs;
   for (unsigned i = 0; reuse && i < request->number_of_ibs; i++)
      reuse = pending->sizes[i] == request->ibs[i].size;
   reuse = reuse && !memcmp(pending->source, *source, (size_t)total * sizeof(uint32_t));
   uint64_t flags = flags_bo->va;
   memset(flags_map, 0, 4096);
   struct drm_amdgpu_cs_chunk_ib ibs[8] = {0};
   struct drm_amdgpu_cs_chunk *out = calloc(num_chunks + 8, sizeof(*out));
   struct drm_amdgpu_bo_list_entry *handles = calloc(request->num_handles + 2, sizeof(*handles));
   if (!pending)
      pending = calloc(1, sizeof(*pending));
   unsigned *offsets = conditionals && !reuse ? malloc(((size_t)max_ib_size + 1) * sizeof(*offsets)) : NULL;
   int ret = -ENOMEM;
   if (!out || !handles || !pending || (conditionals && !reuse && !offsets))
      goto done;
   memcpy(handles, request->handles, request->num_handles * sizeof(*handles));
   handles[request->num_handles].bo_handle = radv_amdgpu_winsys_bo(bo)->bo_handle;
   handles[request->num_handles].bo_priority = RADV_BO_PRIORITY_CS;
   handles[request->num_handles + 1].bo_handle = radv_amdgpu_winsys_bo(flags_bo)->bo_handle;
   handles[request->num_handles + 1].bo_priority = RADV_BO_PRIORITY_FENCE;
   struct drm_amdgpu_bo_list_in list = {
      .operation = ~0u, .list_handle = ~0u, .bo_number = request->num_handles + 2,
      .bo_info_size = sizeof(*handles), .bo_info_ptr = (uintptr_t)handles,
   };
   unsigned nc = 0;
   for (unsigned xcc = 0; xcc < 8; xcc++) {
      if (reuse) {
         ibs[xcc] = pending->ibs[xcc];
         out[nc++] = (struct drm_amdgpu_cs_chunk) {
            .chunk_id = AMDGPU_CHUNK_ID_IB, .length_dw = sizeof(ibs[xcc]) / 4,
            .chunk_data = (uintptr_t)&ibs[xcc],
         };
         continue;
      }
      uint32_t *dst = map + (size_t)stride * xcc;
      unsigned n = 0, epoch = 0;
      bool dirty = false;
      for (unsigned i = 0; i < request->number_of_ibs; i++) {
         const struct radv_amdgpu_cs_ib_info *ib = &request->ibs[i];
         unsigned protected_end = 0;
         if (offsets)
            memset(offsets, 0xff, ((size_t)ib->size + 1) * sizeof(*offsets));
         for (unsigned dw = 0; dw < ib->size;) {
            if (offsets)
               offsets[dw] = n;
            uint32_t h = ib->cpu[dw];
            unsigned words = h == 0xffff1000 ? 1 : ((h >> 16) & 0x3fff) + 2;
            unsigned op = (h >> 8) & 0xff;
            bool dispatch = op == 0x15 || op == 0x16;
            if (op == PKT3_COND_EXEC)
               protected_end = MAX2(protected_end, dw + words + (ib->cpu[dw + 4] & 0x3fff));
            if (radv_xcc_shared_write(ib->cpu + dw, words)) {
               n += radv_xcc_barrier(dst + n, flags, xcc, ++epoch);
               if (xcc == 7) {
                  memcpy(dst + n, ib->cpu + dw, words * 4);
                  n += words;
               }
               n += radv_xcc_barrier(dst + n, flags, xcc, ++epoch);
               if (dw >= protected_end)
                  dirty = false;
               dw += words;
               continue;
            }
            if (dirty && radv_xcc_sync_packet(op)) {
               n += radv_xcc_barrier(dst + n, flags, xcc, ++epoch);
               if (dw >= protected_end)
                  dirty = false;
               if ((h & ~2u) == 0xc0004600 && ib->cpu[dw + 1] == 0x407) {
                  unsigned next = dw + words;
                  if (dw >= protected_end && ib->size - next >= 7 &&
                      radv_xcc_acquire_covered(ib->cpu + next, 7)) {
                     if (offsets)
                        offsets[next] = n;
                     next += 7;
                  }
                  dw = next;
                  continue;
               }
               if (radv_xcc_acquire_covered(ib->cpu + dw, words)) {
                  dw += words;
                  continue;
               }
            }
            if (dispatch) {
               dst[n++] = 0xc0037602;
               dst[n++] = (0xb894 - 0xb000) / 4;
               dst[n++] = xcc;
               dst[n++] = 0;
               dst[n++] = 1;
            }
            memcpy(dst + n, ib->cpu + dw, words * 4);
            if (op == 0x76 && words >= 4 && ib->cpu[dw + 1] == (0xb840 - 0xb000) / 4) {
               uint64_t scratch = ((uint64_t)(ib->cpu[dw + 3] & 0xff) << 40) |
                                  ((uint64_t)ib->cpu[dw + 2] << 8);
               scratch += (uint64_t)xcc * (tmpring & 0xfff) * ((tmpring >> 12) & 0x1fff) * 1024;
               dst[n + 2] = scratch >> 8;
               dst[n + 3] = scratch >> 40;
            }
            n += words;
            if (dispatch)
               dirty = true;
            dw += words;
         }
         if (offsets) {
            offsets[ib->size] = n;
            for (unsigned dw = 0; dw < ib->size;) {
               uint32_t h = ib->cpu[dw];
               unsigned words = h == 0xffff1000 ? 1 : ((h >> 16) & 0x3fff) + 2;
               if (((h >> 8) & 0xff) == PKT3_COND_EXEC) {
                  unsigned count = ib->cpu[dw + 4] & 0x3fff;
                  unsigned target = offsets[dw + words + count];
                  unsigned first = offsets[dw] + words;
                  if (target == UINT32_MAX || target < first || target - first > 0x3fff) {
                     ret = -EINVAL;
                     goto done;
                  }
                  dst[offsets[dw] + 4] = (ib->cpu[dw + 4] & ~0x3fffu) | (target - first);
               }
               dw += words;
            }
         }
      }
      n += radv_xcc_barrier(dst + n, flags, xcc, ++epoch);
      while (n % 8)
         dst[n++] = 0xffff1000;
      assert(n <= stride);
      unsigned first_words;
      ret = radv_xcc_chain(dst, n, stride, bo->va + (uint64_t)stride * xcc * 4, &first_words);
      if (ret)
         goto done;
      ibs[xcc] = (struct drm_amdgpu_cs_chunk_ib) {
         .va_start = bo->va + (uint64_t)stride * xcc * 4, .ib_bytes = first_words * 4,
         .ip_type = AMD_IP_COMPUTE, .ip_instance = xcc + 1, .ring = 0,
      };
      out[nc++] = (struct drm_amdgpu_cs_chunk) {
         .chunk_id = AMDGPU_CHUNK_ID_IB, .length_dw = sizeof(ibs[xcc]) / 4,
         .chunk_data = (uintptr_t)&ibs[xcc],
      };
   }
   for (unsigned i = request->number_of_ibs; i < num_chunks; i++) {
      out[nc] = chunks[i];
      if (out[nc].chunk_id == AMDGPU_CHUNK_ID_BO_HANDLES)
         out[nc].chunk_data = (uintptr_t)&list;
      nc++;
   }
   __sync_synchronize();
   ret = ac_drm_cs_submit_raw2(ctx->ws->dev, ctx->ctx_handle, 0, nc, out, &request->seq_no);
   if (!ret) {
      request->ip_instance = 8;
      request->ring = 0;
      if (!reuse) {
         free(pending->source);
         pending->source = *source;
         *source = NULL;
         pending->num_ibs = request->number_of_ibs;
         for (unsigned i = 0; i < request->number_of_ibs; i++)
            pending->sizes[i] = request->ibs[i].size;
         memcpy(pending->ibs, ibs, sizeof(ibs));
      }
      pending->bo = bo;
      pending->flags_bo = flags_bo;
      simple_mtx_lock(&ctx->xcc_mutex);
      pending->next = ctx->xcc_pending;
      ctx->xcc_pending = pending;
      simple_mtx_unlock(&ctx->xcc_mutex);
      bo = NULL;
      flags_bo = NULL;
      pending = NULL;
   }

done:
   free(offsets);
   free(out);
   free(handles);
   radv_xcc_pending_free(pending);
   if (bo)
      ws->buffer_destroy(ws, bo);
   if (flags_bo)
      ws->buffer_destroy(ws, flags_bo);
   return ret;
}

static int
radv_xcc_submit(struct radv_amdgpu_ctx *ctx, struct radv_amdgpu_cs_request *request,
                unsigned num_chunks, const struct drm_amdgpu_cs_chunk *chunks)
{
   unsigned count = request->number_of_ibs;
   if (!count || count > RADV_MAX_IBS_PER_SUBMIT)
      return -EINVAL;
   size_t words = 0;
   for (unsigned i = 0; i < count; i++) {
      if (!request->ibs[i].cpu ||
          request->ibs[i].ip_type != AMD_IP_COMPUTE)
         return -EINVAL;
      words += request->ibs[i].size;
   }
   if (words > SIZE_MAX / sizeof(uint32_t))
      return -ENOMEM;
   struct radv_amdgpu_cs_ib_info *ibs = calloc(count, sizeof(*ibs));
   uint32_t *source = malloc(MAX2(words, 1) * sizeof(*source));
   if (!ibs || !source) {
      free(ibs);
      free(source);
      return -ENOMEM;
   }
   size_t offset = 0;
   for (unsigned i = 0; i < count; i++) {
      ibs[i] = request->ibs[i];
      memcpy(source + offset, ibs[i].cpu, ibs[i].size * 4);
      ibs[i].cpu = source + offset;
      offset += ibs[i].size;
   }
   struct radv_amdgpu_cs_request local = *request;
   local.ibs = ibs;
   int ret = radv_xcc_submit_cached(ctx, &local, num_chunks, chunks, &source);
   if (!ret) {
      request->seq_no = local.seq_no;
      request->ip_instance = local.ip_instance;
      request->ring = local.ring;
   }
   free(source);
   free(ibs);
   return ret;
}
