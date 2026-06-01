/*
 * Copyright 2007 VMware, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef SP_NIR_FS_H
#define SP_NIR_FS_H

struct softpipe_context;

/* Register the FS-only callbacks on softpipe->nir_cb.  Called once at context
 * create (sp_context.c). */
void
sp_nir_init_fragment_funcs(struct softpipe_context *softpipe);

struct sp_fragment_shader_variant *
sp_nir_create_fs_variant_exec(struct softpipe_context *softpipe);


#endif
