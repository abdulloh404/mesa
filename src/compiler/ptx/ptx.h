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

struct ptx_module;

struct ptx_param_info {
   const char *name;
   uint32_t offset, size, align;
};

struct ptx_module *ptx_module_parse(const char *text, size_t len);
void ptx_module_destroy(struct ptx_module *mod);
unsigned ptx_module_num_entries(const struct ptx_module *mod);
const char *ptx_module_entry_name(const struct ptx_module *mod, unsigned idx);
int ptx_module_find_entry(const struct ptx_module *mod, const char *name);
unsigned ptx_entry_num_params(const struct ptx_module *mod, unsigned entry);
const struct ptx_param_info *ptx_entry_param(const struct ptx_module *mod, unsigned entry, unsigned idx);
uint32_t ptx_entry_params_size(const struct ptx_module *mod, unsigned entry);
uint32_t ptx_entry_shared_size(const struct ptx_module *mod, unsigned entry);
bool ptx_entry_max_threads(const struct ptx_module *mod, unsigned entry, uint32_t out[3]);
size_t ptx_module_data_size(const struct ptx_module *mod);
void ptx_module_write_data(const struct ptx_module *mod, void *dst);

enum ptx_debug_flags {
   PTX_DEBUG_PTX = 1 << 0,
   PTX_DEBUG_NIR = 1 << 1,
   PTX_DEBUG_DUMP = 1 << 2,
};

uint64_t ptx_debug_flags(void);


#ifdef __cplusplus
}
#endif

#endif
