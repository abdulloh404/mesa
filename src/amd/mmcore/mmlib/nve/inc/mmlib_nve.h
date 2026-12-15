/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for MMLIB NVE engine
#ifndef _MMLIB_NVE_H
#define _MMLIB_NVE_H

#include "mmlib.h"
#include "mmlib_encode.h"

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

typedef struct _mmlib_nve_engine_properties
{
    uint32   min_dpb_pitch_alignment;                           ///< Min pitch alignment for dpb.
    union
    {
        struct
        {
            uint32 support_bank_pipe_swizzle        : 1;        ///< Hardware can do bank/pipe swizzle for tile mode
            uint32 support_dynamic_feedback_buffer  : 1;        ///< dynamic feedback buffer support
            uint32 support_luma_histogram           : 1;        ///< Support Luma Histogram on decode
            uint32 support_array_of_textures        : 1;        ///< Support Dynamic DPB tier 2 for AOT
            uint32 support_unified_decode_target    : 1;        ///< Support Unified decode target
            uint32 reserved                         : 27;       ///< Reserved for future use.
        };
        uint32 u32_all;                                         ///< Flags packed as 32-bit uint.
    } flags;

} mmlib_nve_engine_properties;

mmlib_status mmlib_nve_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output);

mmlib_status mmlib_nve_destroy_engine_context(mmlib_handle handle);

void mmlib_nve_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, uint32 instance, void* pTable);

#ifdef __cplusplus
}
#endif // __cplusplus

#ifdef __cplusplus

class MMlibNVEEngine
{
public:
    MMlibNVEEngine(const mmlib_init_input* pInput);

    virtual ~MMlibNVEEngine();

    const mmlib_allocator& get_allocator() const { return m_initInputInfo.allocator; }
    const mmlib_hw_info& get_hw_info() const { return m_initInputInfo.info; }
    const mmlib_init_input& get_init_input_info() const { return m_initInputInfo; }

    mmlib_allocator get_allocator() { return m_allocator; }

    mmlib_status create_enc_config(mmlib_enc_operation operation);
    mmlib_status destroy_enc_config();
    mmlib_handle get_enc_config(mmlib_enc_operation operation);

protected:

    const mmlib_init_input m_initInputInfo;
    const mmlib_allocator& m_allocator;

    struct encode_config
    {
        mmlib_handle pAvcConfig;
        mmlib_handle pHevcConfig;
        mmlib_handle pAv1Config;
    };

    encode_config m_encodeConfig;
};

#endif // __cplusplus

#endif
