/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef PTX_H
#define PTX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum ptx_fatbin_status {
   PTX_FATBIN_OK,
   PTX_FATBIN_NOT_FATBIN,
   PTX_FATBIN_NO_PTX,
   PTX_FATBIN_UNSUPPORTED_COMPRESSION,
   PTX_FATBIN_CORRUPT,
   PTX_FATBIN_OUT_OF_MEMORY,
};

enum ptx_fatbin_status ptx_fatbin_extract(const void *data, size_t size, char **out_text, size_t *out_len,
                                          uint32_t *out_sm);

const char *ptx_fatbin_status_string(enum ptx_fatbin_status status);


#ifdef __cplusplus
}
#endif

#endif
