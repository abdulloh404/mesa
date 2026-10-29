/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef PTX_PRIVATE_H
#define PTX_PRIVATE_H

#include "ptx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PTX_FATBIN_MAGIC     0xBA55ED50u
#define PTX_FATBIN_KIND_PTX  1
#define PTX_FATBIN_FLAG_LZ4  0x2000u
#define PTX_FATBIN_FLAG_ZSTD 0x8000u

#ifdef __cplusplus
}
#endif

#endif
