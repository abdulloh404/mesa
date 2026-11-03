/*
 * Copyright 2008 Corbin Simpson <MostAwesomeDude@gmail.com>
 * Copyright 2010 Marek Olšák <maraeo@gmail.com>
 * SPDX-License-Identifier: MIT
 */

#include "draw/draw_context.h"
#include "draw/draw_private.h"

#include "util/u_upload_mgr.h"

#include "util/os_time.h"

#include "r300_context.h"
#include "r300_cs.h"
#include "r300_emit.h"


static void r300_flush_and_cleanup(struct r300_context *r300, unsigned flags,
                                   struct pipe_fence_handle **fence)
{
    struct r300_atom *atom;

    r300_emit_hyperz_end(r300);
    r300_emit_query_end(r300);
    if (r300->screen->caps.is_r500)
        r500_emit_index_bias(r300, 0);

    /* The DDX doesn't set these regs. */
    {
        CS_LOCALS(r300);
        if (!r300->screen->caps.has_tcl && r300->screen->caps.has_hardware_tcl) {
            /* Clear only the TCL bypass semantic while preserving the
             * platform's normal VAP byte-swap mode. */
#if UTIL_ARCH_LITTLE_ENDIAN
            OUT_CS_REG(R300_VAP_CNTL_STATUS, R300_VC_NO_SWAP);
#else
            OUT_CS_REG(R300_VAP_CNTL_STATUS, R300_VC_32BIT_SWAP);
#endif
        }
        OUT_CS_REG_SEQ(R300_GB_MSPOS0, 2);
        OUT_CS(0x66666666);
        OUT_CS(0x6666666);
    }

    r300->flush_counter++;
    r300->rws->cs_flush(&r300->cs, flags, fence);
    r300->dirty_hw = 0;

    /* New kitchen sink, baby. */
    foreach_atom(r300, atom) {
        if (atom->state || atom->allow_null_state) {
            r300_mark_atom_dirty(r300, atom);
        }
    }
    r300->vertex_arrays_dirty = true;

    /* Unmark HWTCL state for SWTCL. */
    if (!r300->screen->caps.has_tcl) {
        r300->vs_state.dirty = false;
        r300->vs_constants.dirty = false;
        r300->clip_state.dirty = false;
    }
}

static void r300_flush_cs(struct r300_context *r300, unsigned flags,
                          struct pipe_fence_handle **fence)
{
    if (r300->dirty_hw) {
        r300_flush_and_cleanup(r300, flags, fence);
    } else {
        if (fence) {
            /* We have to create a fence object, but the command stream is empty
             * and we cannot emit an empty CS. Let's write to some reg. */
            CS_LOCALS(r300);
            OUT_CS_REG(RB3D_COLOR_CHANNEL_MASK, 0);
            r300->rws->cs_flush(&r300->cs, flags, fence);
        } else {
            /* Even if hw is not dirty, we should at least reset the CS in case
             * the space checking failed for the first draw operation. */
            r300->rws->cs_flush(&r300->cs, flags, NULL);
        }
    }
}

/* Submit any draws using the grant, leaving room for decompression. The
 * caller's fence must cover both the draws and the decompressed depth.
 */
void r300_release_hyperz(struct r300_context *r300, unsigned flags,
                         struct pipe_fence_handle **fence)
{
    r300_flush_cs(r300, flags, NULL);

    if (r300->zmask_pool_enabled)
        r300_zmask_decompress_resource(r300, NULL);
    else if (r300->locked_zbuffer)
        r300_decompress_zmask_locked(r300);
    else
        r300_decompress_zmask(r300);

    r300_flush_cs(r300, flags, fence);
    r300->rws->cs_sync_flush(&r300->cs);
    r300_request_hyperz(r300, false);
    r300->hyperz_enabled = false;
    r300->hyperz_release_pending = false;
    r300->hiz_in_use = false;

    /* The next draw must emit the registers with HyperZ disabled. */
    r300_mark_atom_dirty(r300, &r300->hyperz_state);
    r300_update_hyperz(r300);
}

static void r300_flush_internal(struct pipe_context *pipe, unsigned flags,
                                struct pipe_fence_handle **fence, bool allow_release)
{
    struct r300_context *r300 = r300_context(pipe);

    if (r300->hyperz_enabled) {
        if (r300->num_z_clears) {
            r300->hyperz_time_of_last_flush = os_time_get();
            r300->num_z_clears = 0;
            r300->hyperz_release_pending = false;
        } else if (!r300->zmask_decompress && !r300->zmask_pool_decompressing &&
                   os_time_get() - r300->hyperz_time_of_last_flush > 2000000) {
            /* A command-space flush may interrupt a draw or an internal clear. */
            r300->hyperz_release_pending = !allow_release || r300->blitter->running;
            if (!r300->hyperz_release_pending) {
                r300_release_hyperz(r300, flags, fence);
                return;
            }
        }
    }
    r300_flush_cs(r300, flags, fence);
}

void r300_flush(struct pipe_context *pipe, unsigned flags,
                struct pipe_fence_handle **fence)
{
    r300_flush_internal(pipe, flags, fence, false);
}

static void r300_flush_wrapped(struct pipe_context *pipe,
                               struct pipe_fence_handle **fence,
                               unsigned flags)
{
    struct r300_context *r300 = r300_context(pipe);

    /* Without the ZMASK pool, other contexts cannot resolve compressed depth
     * after an application flush. Write it out before publishing the fence.
     */
    if (!r300->zmask_pool_enabled && r300->zmask_in_use) {
        if (r300->locked_zbuffer)
            r300_decompress_zmask_locked(r300);
        else
            r300_decompress_zmask(r300);
    }

    /* Another context can write this image after the flush. Without ZMASK
     * there is no compressed depth for that context to resolve first.
     */
    if (r300->hiz_in_use && !r300->zmask_in_use) {
        r300->hiz_in_use = false;
        r300_mark_atom_dirty(r300, &r300->hyperz_state);
    }

    if (flags & PIPE_FLUSH_HINT_FINISH)
        flags &= ~PIPE_FLUSH_ASYNC;

    r300_flush_internal(pipe, flags, fence, true);
}

void r300_init_flush_functions(struct r300_context* r300)
{
    r300->context.flush = r300_flush_wrapped;
}
