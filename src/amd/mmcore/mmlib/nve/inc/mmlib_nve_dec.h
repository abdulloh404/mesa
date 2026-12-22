/*
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for MMLIB nve decode engine

#pragma once

#include "mmlib.h"
#include "mmlib_decode.h"

#ifdef __cplusplus
extern "C" {
#endif // __cplusplus

typedef struct _mmlib_nve_dec_engine_properties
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

    uint32   histogram_bin_count;                               ///< Luma histogram bins (valid if support_luma_histogram)
    uint32   histogram_counter_bit_depth;                       ///< Luma histogram counter bit depth (valid if support_luma_histogram)
    uint32   histogram_component_mask;                          ///< mmlib_dec_histogram_component bits the engine can produce

} mmlib_nve_dec_engine_properties;

mmlib_status mmlib_nve_dec_create_engine_context(const mmlib_init_input* input, mmlib_init_output* output);

mmlib_status mmlib_nve_dec_destroy_engine_context(mmlib_handle handle);

void mmlib_nve_dec_fill_func_table(mmlib_handle handle, mmlib_queue_type queueType, void* pTable);

#ifdef __cplusplus
}

class MMlibNveDecodeEngine
{
public:
    MMlibNveDecodeEngine(const mmlib_init_input* pInput);

    ~MMlibNveDecodeEngine();

    mmlib_status query_decode_capability(mmlib_dec_capability** cap, const mmlib_dec_profile* profile, uint32 buffer_size);

    mmlib_status create_decoder(const mmlib_dec_session_param& param,
        mmlib_handle* decoder);

    mmlib_status get_decoder_size(uint32* size);

    static mmlib_status get_decoder_buffer_requirement(const mmlib_dec_session_param& param,
        mmlib_dec_buffer_requirements* req);

    mmlib_status get_dec_ref_requirement(const mmlib_dec_session_param& param,
        mmlib_dec_image_requirements* req);

    mmlib_status get_dec_target_requirement(const mmlib_dec_session_param& param,
        mmlib_dec_image_requirements* req);

    const mmlib_allocator& get_allocator() const { return m_initInputInfo.allocator; }
    const mmlib_hw_info& get_hw_info() const { return m_initInputInfo.info; }
    const mmlib_init_input& get_init_input_info() const { return m_initInputInfo; }

    mmlib_allocator get_allocator() { return m_allocator; }

    static uint32 get_sw_context_size();

    static uint32 get_hw_context_size(const mmlib_dec_session_param& param);

    uint32 get_dpb_size(uint32 width, uint32 height, mmlib_video_subsample subSample);

    mmlib_status get_nve_dec_properties(
        mmlib_hw_info*               hw_info,
        mmlib_dec_capability**       mmlib_dec_cap,
        mmlib_nve_dec_engine_properties* mmlib_nve_dec_engine_properties);

    mmlib_status get_cmd_size(mmlib_cmd_type type, mmlib_cmd_size* cmd_size);

    mmlib_status build_resolve_query_cmd(
        uint32                  queryCount,
        mmlib_cmd_buffer*       pCmdBuf);

    mmlib_status build_end_query_cmd(
        mmlib_cmd_buffer* pCmdBuf);


    mmlib_status build_marker_cmd(
        uint32*       pCmdPtr,
        mmlib_buffer* pTsBuf);

    mmlib_status build_predication_cmd(
        uint32*       pCmdPtr,
        mmlib_buffer* pPredicationBuf,
        uint8         predPolarity);

protected:

    const mmlib_init_input m_initInputInfo;
    const mmlib_allocator& m_allocator;
};

#endif // __cplusplus
