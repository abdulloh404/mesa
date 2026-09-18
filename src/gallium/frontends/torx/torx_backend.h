/*
 * Copyright (c) 2026 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * SPDX-License-Identifier: MIT
 */

#ifndef _TORX_BACKEND_H_
#define _TORX_BACKEND_H_

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"

#ifdef __cplusplus
extern "C" {
#endif

struct torx_backend {
   struct pipe_screen *screen;
   struct pipe_context *context;
   struct pipe_ml_device *ml_dev;
};

struct torx_backend *torx_backend_create(void);
void torx_backend_destroy(struct torx_backend *backend);

#ifdef __cplusplus
}
#endif

#endif /* _TORX_BACKEND_H_ */
