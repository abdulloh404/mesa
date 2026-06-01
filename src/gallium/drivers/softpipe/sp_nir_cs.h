/*
 * Copyright 2007 VMware, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef SP_NIR_CS_H
#define SP_NIR_CS_H

struct pipe_context;
struct pipe_grid_info;
struct softpipe_context;

/* Register the CS-only system-value and shared-memory callbacks on
 * softpipe->nir_cb.  Called once at context create (sp_context.c). */
void
sp_nir_init_compute_funcs(struct softpipe_context *softpipe);

/* Compute entry point: dispatch a grid through the nir_exec interpreter.
 * Registered on softpipe->pipe.launch_grid (sp_context.c). */
void
softpipe_launch_grid(struct pipe_context *context,
                     const struct pipe_grid_info *info);

#endif
