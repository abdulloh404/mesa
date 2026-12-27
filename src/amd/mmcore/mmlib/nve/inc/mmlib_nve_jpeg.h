/*
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for MMLIB nve decode engine

#pragma once

#include "mmlib.h"
#include "mmlib_decode.h"
#include "mmlib_nve_dec.h"

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

mmlib_status mmlib_nve_jpeg_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output);

mmlib_status mmlib_nve_jpeg_destroy_engine_context(mmlib_handle handle);

void mmlib_nve_jpeg_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, void* pTable);
#ifdef __cplusplus

struct mmlib_nve_jpeg_engine_properties :
    public mmlib_nve_dec_engine_properties
{
};

class MMlibNveJpegEngine : public MMlibNveDecodeEngine
{
public:
    MMlibNveJpegEngine(const mmlib_init_input* pInput);

    mmlib_status get_nve_jpeg_properties(
        mmlib_hw_info* hw_info,
        mmlib_dec_capability** mmlib_dec_cap,
        mmlib_nve_jpeg_engine_properties* mmlib_nve_jpeg_engine_properties);
};
}
#endif // __cplusplus
