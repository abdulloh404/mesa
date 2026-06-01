/*
 * Copyright 2016 Red Hat
 * SPDX-License-Identifier: MIT
 */

#ifndef SP_NIR_BUFFER_H
#define SP_NIR_BUFFER_H
#include "tgsi/tgsi_exec.h"
#include "nir.h"

/* softpipe-owned constant-buffer binding.  Layout matches the TGSI
 * tgsi_exec_consts_info it is cast to at the TGSI machine boundary; the
 * nir_exec backend reads it directly. */
struct sp_consts_info {
   const void *ptr;
   unsigned size;
};

/* softpipe-owned shader-buffer (SSBO) bindings.  This is the single owner of
 * the views; the TGSI lookup adapter and the nir_exec backend both read it. */
struct sp_buffer
{
   struct pipe_shader_buffer sp_bview[PIPE_MAX_SHADER_BUFFERS];
};

/* Thin TGSI machine-binding adapter: a tgsi_buffer whose lookup reads an
 * sp_buffer it points at. */
struct sp_tgsi_buffer
{
   struct tgsi_buffer base;
   const struct sp_buffer *buf;
};


/* Shared SSBO lookup, used by the TGSI adapter and the nir_exec backend. */
void *
sp_buffer_lookup(const struct sp_buffer *buf, uint32_t unit, uint32_t *size);

struct softpipe_context;

/* Register the nir_exec buffer/memory driver callbacks on softpipe->nir_cb. */
void
sp_nir_init_buffer_funcs(struct softpipe_context *softpipe);

#endif
