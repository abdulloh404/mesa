/* SPDX-License-Identifier: MIT */
#include "r300_context.h"
#include "r300_texture.h"
#include "r300_texture_desc.h"
#include "util/format/u_format.h"

/* ZMASK RAM belongs to the screen. One context owns the HyperZ grant, but
 * other contexts must be able to decompress shared resources. Keep the
 * mutex through decompression submission so slots cannot be reused, or
 * access released, while that work is still buffered in a context.
 */

static struct r300_zmask_slot *
zmask_find(struct r300_screen *screen, const struct pipe_surface *surface)
{
    if (!surface || !surface->texture)
        return NULL;
    for (unsigned i = 0; i < R300_ZMASK_SLOTS; i++) {
        struct r300_zmask_slot *slot = &screen->zmask_slots[i];
        /* Compatible views of the same image share its ZMASK contents. */
        if (slot->surface && slot->surface->texture == surface->texture &&
            slot->surface->level == surface->level &&
            slot->surface->first_layer == surface->first_layer)
            return slot;
    }
    return NULL;
}

static void zmask_changed(struct r300_context *r300)
{
    unsigned old = p_atomic_read(&r300->screen->zmask_serial);
    unsigned serial = p_atomic_inc_return(&r300->screen->zmask_serial);
    if (r300->zmask_serial == old)
        r300->zmask_serial = serial;
}

bool r300_request_hyperz(struct r300_context *r300, bool enable)
{
    struct r300_screen *screen = r300->screen;
    if (r300->zmask_pool_enabled)
        mtx_lock(&screen->zmask_mutex);
    bool granted = r300->rws->cs_request_feature(&r300->cs,
                           RADEON_FID_R300_HYPERZ_ACCESS, enable);
    if (r300->zmask_pool_enabled) {
        if (enable && granted) {
            assert(!screen->zmask_owner || screen->zmask_owner == r300);
            screen->zmask_owner = r300;
        } else if (!enable) {
            assert(screen->zmask_owner == r300);
            for (unsigned i = 0; i < R300_ZMASK_SLOTS; i++)
                assert(!screen->zmask_slots[i].surface);
            screen->zmask_owner = NULL;
        }
        mtx_unlock(&screen->zmask_mutex);
    }
    return granted;
}

bool r300_acquire_hyperz(struct r300_context *r300)
{
    if (!r300->hyperz_enabled && r300_request_hyperz(r300, true)) {
        r300->hyperz_enabled = true;
        r300_mark_fb_state_dirty(r300, R300_CHANGED_HYPERZ_FLAG);
    }
    return r300->hyperz_enabled;
}

void r300_zmask_bind(struct r300_context *r300, const struct pipe_surface *surface)
{
    struct r300_screen *screen = r300->screen;
    mtx_lock(&screen->zmask_mutex);
    struct r300_zmask_slot *slot = zmask_find(screen, surface);
    if (slot && slot->compressed && screen->zmask_owner != r300 &&
        !r300->zmask_pool_decompressing) {
        /* Binding also happens while the blitter restores state. Resolve a
         * foreign slot before the next draw or clear that uses this binding.
         */
        r300->zmask_serial = p_atomic_read(&screen->zmask_serial) - 1;
        slot = NULL;
    }
    struct r300_hyperz_state *z = r300->hyperz_state.state;
    struct pipe_framebuffer_state *fb = r300->fb_state.state;
    /* A depthless pass does not touch HiZ. Preserve it when returning to
     * the same depth buffer, but invalidate it before binding another one.
     */
    if (r300->hiz_in_use && (!surface || !surface->texture)) {
        if (fb->zsbuf.texture)
            pipe_surface_reference(&r300->hiz_zbuffer, r300->fb_zsbuf,
                                   &r300->context, r300_surface_destroy);
    } else {
        const struct pipe_surface *hiz_surface = r300->hiz_zbuffer ?
                                                r300->hiz_zbuffer : &fb->zsbuf;
        if (!pipe_surface_equal(hiz_surface, surface))
            r300->hiz_in_use = false;
        pipe_surface_reference(&r300->hiz_zbuffer, NULL,
                               &r300->context, r300_surface_destroy);
    }
    r300->zmask_in_use = slot && slot->compressed;
    r300->zmask_offset = slot ? slot->offset << 4 : 0;
    if (r300->zmask_in_use && (r300->zmask_pool_decompressing ||
                             !pipe_surface_equal(&fb->zsbuf, surface)))
        z->zb_depthclearvalue = slot->clear_value;
    r300_mark_atom_dirty(r300, &r300->hyperz_state);
    mtx_unlock(&screen->zmask_mutex);
}

void r300_zmask_update(struct r300_context *r300)
{
    if (!r300->zmask_pool_enabled || r300->zmask_pool_decompressing ||
        r300->zmask_serial == p_atomic_read(&r300->screen->zmask_serial))
        return;
    struct pipe_framebuffer_state *fb = r300->fb_state.state;
    struct r300_screen *screen = r300->screen;
    mtx_lock(&screen->zmask_mutex);
    struct r300_zmask_slot *slot = zmask_find(screen, &fb->zsbuf);
    if (slot && slot->compressed && screen->zmask_owner != r300)
        r300_zmask_decompress_surface(r300, &fb->zsbuf);

    r300->zmask_serial = p_atomic_read(&screen->zmask_serial);
    /* Another context may have modified the depth buffer. */
    r300->hiz_in_use = false;
    r300_zmask_bind(r300, &fb->zsbuf);
    r300_mark_fb_state_dirty(r300, R300_CHANGED_HYPERZ_FLAG);
    r300_mark_atom_dirty(r300, &r300->textures_state);
    mtx_unlock(&screen->zmask_mutex);
}

static bool zmask_in_range(const struct pipe_surface *surface,
                           unsigned first_level, unsigned last_level,
                           unsigned first_layer, unsigned last_layer)
{
    return surface->level >= first_level && surface->level <= last_level &&
           surface->first_layer >= first_layer && surface->first_layer <= last_layer;
}

/* A NULL resource decompresses all slots for the owner. Shared accesses must
 * synchronize the producers of the requested images.
 */
void r300_zmask_decompress_range(struct r300_context *r300, struct pipe_resource *resource,
                                 unsigned first_level, unsigned last_level,
                                 unsigned first_layer, unsigned last_layer,
                                 enum r300_hiz_action hiz_action)
{
    if (r300->zmask_pool_decompressing ||
        (resource && !util_format_is_depth_or_stencil(resource->format)))
        return;

    /* Sampling leaves depth values unchanged. Invalidate HiZ before a
     * potential write or export even if no compressed ZMASK slot exists.
     */
    struct pipe_framebuffer_state *current_fb = r300->fb_state.state;
    const struct pipe_surface *hiz_surface = r300->locked_zbuffer ?
        r300->locked_zbuffer : r300->hiz_zbuffer ?
        r300->hiz_zbuffer : &current_fb->zsbuf;
    if (hiz_action == R300_INVALIDATE_HIZ && r300->hiz_in_use &&
        (!resource || (resource == hiz_surface->texture &&
                       zmask_in_range(hiz_surface, first_level, last_level,
                                      first_layer, last_layer)))) {
        r300->hiz_in_use = false;
        pipe_surface_reference(&r300->hiz_zbuffer, NULL,
                               &r300->context, r300_surface_destroy);
        r300_mark_atom_dirty(r300, &r300->hyperz_state);
    }

    if (!r300->zmask_pool_enabled)
        return;

    /* Sampling often revisits the same resolved depth texture. Any change
     * to retained depth invalidates this result, including another context's
     * clear. Publish it only after the resolve has been submitted below.
     */
    if (resource && resource == r300->zmask_uncompressed &&
        r300->zmask_uncompressed_serial ==
        p_atomic_read(&r300->screen->zmask_serial))
        return;

    struct r300_screen *screen = r300->screen;
    struct pipe_framebuffer_state saved = {0};
    bool progress = false;
    bool whole_resource_resolved = true;
    bool hyperz_enabled = r300->hyperz_enabled;
    bool hiz_in_use = r300->hiz_in_use;
    struct pipe_surface *hiz_zbuffer = NULL;
    mtx_lock(&screen->zmask_mutex);
    r300->zmask_pool_decompressing = true;
    for (unsigned i = 0; i < R300_ZMASK_SLOTS; i++) {
        struct r300_zmask_slot *slot = &screen->zmask_slots[i];
        if (!slot->surface ||
            (resource && slot->surface->texture != resource))
            continue;
        if (!zmask_in_range(slot->surface, first_level, last_level, first_layer, last_layer)) {
            whole_resource_resolved = false;
            continue;
        }
        if (!slot->compressed) {
            pipe_surface_reference(&slot->surface, NULL,
                                   &r300->context, r300_surface_destroy);
            continue;
        }
        if (!progress) {
            assert(screen->zmask_owner);
            if (screen->zmask_owner != r300)
                screen->rws->cs_sync_flush(&screen->zmask_owner->cs);
            util_copy_framebuffer_state(&saved, r300->fb_state.state);
            if (hiz_in_use)
                pipe_surface_reference(&hiz_zbuffer, r300->hiz_zbuffer,
                                       &r300->context, r300_surface_destroy);
            /* Kernel access belongs to the shared DRM file. Keep the owner's
             * grant alive while this context submits the decompression.
             */
            r300->hyperz_enabled = true;
            r300_mark_fb_state_dirty(r300, R300_CHANGED_HYPERZ_FLAG);
        }
        struct pipe_framebuffer_state fb = {0};
        pipe_surface_size(slot->surface, &fb.width, &fb.height);
        fb.zsbuf = *slot->surface;
        r300->context.set_framebuffer_state(&r300->context, &fb);
        r300_decompress_zmask(r300);
        progress = true;
    }
    if (progress) {
        r300->context.set_framebuffer_state(&r300->context, &saved);
        util_unreference_framebuffer_state(&saved);
        /* Submit before publishing free slots or uncompressed resources.
         * Another context must not reuse metadata before this work is queued.
         */
        r300_flush(&r300->context, 0, NULL);
        r300->rws->cs_sync_flush(&r300->cs);
        r300->hyperz_enabled = hyperz_enabled;
        /* The resolve runs with HiZ disabled and leaves its bounds intact. */
        r300->hiz_in_use = hiz_in_use;
        pipe_surface_reference(&r300->hiz_zbuffer, hiz_zbuffer,
                               &r300->context, r300_surface_destroy);
        pipe_surface_reference(&hiz_zbuffer, NULL,
                               &r300->context, r300_surface_destroy);
        if (!hyperz_enabled) {
            r300->zmask_in_use = false;
            r300->zmask_serial = 0;
        }
        r300_mark_fb_state_dirty(r300, R300_CHANGED_HYPERZ_FLAG);
    }
    if (resource && whole_resource_resolved) {
        pipe_resource_reference(&r300->zmask_uncompressed, resource);
        r300->zmask_uncompressed_serial = p_atomic_read(&screen->zmask_serial);
    }
    r300->zmask_pool_decompressing = false;
    mtx_unlock(&screen->zmask_mutex);
}

/* Wide color with late Z testing can hang RV370 in 8x8 mode. Changing
 * the layout affects every face of the level, so only the grant owner can
 * resolve those faces. Recheck at clear time if ownership changes.
 */
void r300_zmask_update_mode(struct r300_context *r300,
                            const struct pipe_framebuffer_state *fb)
{
    struct r300_screen *screen = r300->screen;
    if (screen->caps.is_r400 || screen->caps.is_r500 || !fb->zsbuf.texture ||
        r300->zmask_decompress || r300->zmask_pool_decompressing)
        return;

    for (unsigned i = 0; i < fb->nr_cbufs; i++) {
        if (!fb->cbufs[i].texture || util_format_get_blocksizebits(fb->cbufs[i].format) <= 32)
            continue;

        struct r300_resource *tex = r300_resource(fb->zsbuf.texture);
        unsigned level = fb->zsbuf.level;
        mtx_lock(&screen->zmask_mutex);
        if ((!screen->zmask_owner || screen->zmask_owner == r300) &&
            tex->tex.zcomp8x8[level]) {
            r300_zmask_decompress_range(r300, &tex->b, level, level, 0, UINT_MAX,
                                        R300_INVALIDATE_HIZ);
            r300_texture_set_zmask_mode(screen, tex, level, false);
            zmask_changed(r300);
        }
        mtx_unlock(&screen->zmask_mutex);
        break;
    }
}

static bool zmask_clear_allowed(struct r300_context *r300)
{
    struct pipe_framebuffer_state *fb =
        (struct pipe_framebuffer_state*)r300->fb_state.state;
    struct r300_resource *tex = r300_resource(fb->zsbuf.texture);
    unsigned zmask_dwords = tex->tex.zmask_dwords[fb->zsbuf.level];

    if (!zmask_dwords)
        return false;

    /* On tested RV530, 3D_CLEAR_ZMASK does not work above 0x1400. Avoid fast Z
     * clear in that range and fall back to normal depth clear.
     *
     * FIXME: Validate whether pre-R5xx families need a similar guard and/or
     * a different threshold. */
    if (r300->screen->caps.is_r500 && zmask_dwords > 0x1400)
        return false;

    return true;
}

bool r300_zmask_prepare_clear(struct r300_context *r300)
{
    struct pipe_framebuffer_state *fb = r300->fb_state.state;
    struct r300_resource *tex = r300_resource(fb->zsbuf.texture);
    struct r300_screen *screen = r300->screen;
    if (!r300->zmask_pool_enabled)
        return zmask_clear_allowed(r300);

    mtx_lock(&screen->zmask_mutex);
    if ((tex->b.bind & PIPE_BIND_SHARED) || tex->zmask_shared ||
        (screen->zmask_owner && screen->zmask_owner != r300))
        goto fail;

    r300_zmask_update_mode(r300, fb);
    /* The clear count is per pipe; reserve metadata for every pipe. */
    unsigned size = tex->tex.zmask_dwords[fb->zsbuf.level] *
                    r300_hyperz_pipe_count(screen);
    unsigned capacity = screen->caps.zmask_ram * r300_hyperz_pipe_count(screen);
    if (!zmask_clear_allowed(r300) || size > capacity || !r300_acquire_hyperz(r300))
        goto fail;

    assert(screen->zmask_owner == r300);
    struct r300_zmask_slot *slot = zmask_find(screen, &fb->zsbuf);
    if (slot) {
        screen->zmask_misses = 0;
        mtx_unlock(&screen->zmask_mutex);
        return true;
    }
    unsigned offset = 0;
    for (unsigned i = 0; i < R300_ZMASK_SLOTS; i++) {
        struct r300_zmask_slot *other = &screen->zmask_slots[i];
        if (!other->surface) {
            slot = other;
            continue;
        }
        if (offset < other->offset + other->size &&
            other->offset < offset + size) {
            offset = other->offset + other->size;
            i = -1;
        }
    }
    if (!slot || offset + size > capacity) {
        /* Keep useful cached buffers when another clear does not fit.
         * Replace them after a full cache's worth of misses without reuse.
         */
        if (++screen->zmask_misses < R300_ZMASK_SLOTS)
            goto fail;
        r300_zmask_decompress_resource(r300, NULL);
        slot = &screen->zmask_slots[0];
        offset = 0;
        assert(!slot->surface);
    }
    screen->zmask_misses = 0;
    pipe_surface_reference(&slot->surface, r300->fb_zsbuf,
                           &r300->context, r300_surface_destroy);
    slot->offset = offset;
    slot->size = size;
    slot->compressed = false;
    r300->zmask_offset = offset << 4;
    r300_mark_fb_state_dirty(r300, R300_CHANGED_HYPERZ_FLAG);
    mtx_unlock(&screen->zmask_mutex);
    return true;

fail:
    mtx_unlock(&screen->zmask_mutex);
    return false;
}

void r300_zmask_clear_done(struct r300_context *r300)
{
    if (!r300->zmask_pool_enabled)
        return;
    struct pipe_framebuffer_state *fb = r300->fb_state.state;
    struct r300_hyperz_state *z = r300->hyperz_state.state;
    mtx_lock(&r300->screen->zmask_mutex);
    struct r300_zmask_slot *slot = zmask_find(r300->screen, &fb->zsbuf);
    assert(slot);
    slot->clear_value = z->zb_depthclearvalue;
    slot->compressed = true;
    r300->zmask_in_use = true;
    zmask_changed(r300);
    mtx_unlock(&r300->screen->zmask_mutex);
}

void r300_zmask_decompress_done(struct r300_context *r300)
{
    if (!r300->zmask_pool_enabled)
        return;
    struct pipe_framebuffer_state *fb = r300->fb_state.state;
    mtx_lock(&r300->screen->zmask_mutex);
    struct r300_zmask_slot *slot = zmask_find(r300->screen, &fb->zsbuf);
    assert(slot);
    pipe_surface_reference(&slot->surface, NULL,
                           &r300->context, r300_surface_destroy);
    slot->compressed = false;
    r300->hiz_in_use = false;
    zmask_changed(r300);
    mtx_unlock(&r300->screen->zmask_mutex);
}
