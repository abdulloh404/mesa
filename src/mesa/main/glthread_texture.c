/* SPDX-License-Identifier: MIT */

/* Marshalling of glBindTextureUnit, which drops the calls that bind what the
 * unit already has. See BindTextureUnit_redundant.
 */

#include "main/glthread_marshal.h"
#include "main/shared.h"
#include "main/texobj.h"
#include "dispatch.h"
#include "main/mtypes.h"

struct marshal_cmd_BindTextureUnit
{
   struct marshal_cmd_base cmd_base;
   GLuint unit;
   GLuint texture;
   uint32_t seq; /* 0 if the call can't be confirmed */
};

uint32_t
_mesa_unmarshal_BindTextureUnit(struct gl_context *ctx,
                                const struct marshal_cmd_BindTextureUnit *restrict cmd)
{
   CALL_BindTextureUnit(ctx->Dispatch.Current, (cmd->unit, cmd->texture));

   /* Confirm that the call worked, i.e. the name is a texture that the unit
    * now has bound, so that repeating it can be dropped. A failing call has
    * to be repeated to generate its error again.
    */
   if (cmd->seq &&
       _mesa_texture_unit_has_name(&ctx->Texture.Unit[cmd->unit], cmd->texture))
      p_atomic_set(&ctx->GLThread.DsaTextureDone[cmd->unit], cmd->seq);

   return align(sizeof(struct marshal_cmd_BindTextureUnit), 8) / 8;
}

/**
 * Return whether glBindTextureUnit would bind what the unit already has and
 * can be dropped. That is the case if the same call came last, nothing has
 * changed the bindings since, the GL thread has seen the call succeed, and no
 * other context has ever been able to delete or replace the texture.
 * Otherwise remember the texture for the next call, and return in \p seq the
 * sequence number to give the GL thread for confirming success (0 if the call
 * can't be confirmed).
 */
static bool
BindTextureUnit_redundant(struct gl_context *ctx, GLuint unit, GLuint texture,
                          uint32_t *seq)
{
   struct glthread_state *glthread = &ctx->GLThread;

   *seq = 0;
   if (unit >= GLTHREAD_DSA_TEXTURE_UNITS)
      return false;

   /* Check this before comparing: after the context's shared state was
    * replaced by a share list call the record can hold stale names, but the
    * new state has had more than one context.
    */
   if (!texture || !_mesa_shared_state_single_context(ctx->Shared)) {
      glthread->DsaTextureUnits[unit] = 0;
      return false;
   }

   if (glthread->DsaTextureUnits[unit] == texture) {
      *seq = glthread->DsaTextureSeq[unit];
      return p_atomic_read(&glthread->DsaTextureDone[unit]) == *seq;
   }

   /* 0 means unconfirmed, so skip it when the counter wraps. */
   if (++glthread->DsaTextureSeq[unit] == 0)
      glthread->DsaTextureSeq[unit] = 1;
   glthread->DsaTextureUnits[unit] = texture;
   glthread->DsaTextureAnyBound = true;
   *seq = glthread->DsaTextureSeq[unit];
   return false;
}

void GLAPIENTRY
_mesa_marshal_BindTextureUnit(GLuint unit, GLuint texture)
{
   GET_CURRENT_CONTEXT(ctx);
   uint32_t seq;

   if (BindTextureUnit_redundant(ctx, unit, texture, &seq))
      return;

   struct marshal_cmd_BindTextureUnit *cmd =
      _mesa_glthread_allocate_command(ctx, DISPATCH_CMD_BindTextureUnit,
                                      sizeof(*cmd));
   cmd->unit = unit;
   cmd->texture = texture;
   cmd->seq = seq;
}
