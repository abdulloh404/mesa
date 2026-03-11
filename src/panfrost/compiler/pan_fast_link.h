/*
 * Copyright © 2026 Google, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef __PAN_FAST_LINK_H__
#define __PAN_FAST_LINK_H__

#include "pan_compiler.h"

#ifdef __cplusplus
extern "C" {
#endif

struct pan_shader_part {
   const void *binary;
   unsigned size;
   /* Binary size without the trailing zero padding */
   unsigned code_size;
   unsigned work_reg_count;
   uint64_t preload;
};

struct pan_linked_shader {
   void *binary;
   unsigned size;
   unsigned work_reg_count;
   uint64_t preload;
};

bool pan_fast_link(struct pan_linked_shader *linked,
                   const struct pan_shader_part *prolog,
                   const struct pan_shader_part *main_part,
                   const struct pan_shader_part *epilog);

void pan_fast_link_cleanup(struct pan_linked_shader *linked);

#ifdef __cplusplus
}
#endif

#endif /* __PAN_FAST_LINK_H__ */
