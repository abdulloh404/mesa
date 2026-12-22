/*
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for nve decoder

#pragma once

#include "mmlib_nve_dec.h"

// =====================================================================================================================
//
class MMlibNveDecoder
{
public:
    MMlibNveDecoder(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);
    virtual ~MMlibNveDecoder();

    // Writes one firmware command (DATA0/DATA1/CMD packets) carrying a 64-bit address. Also used by the engine-level
    // commands (CMD_COMMON_OP_BUFFER), which have no decoder.
    static uint32* write_fw_command(uint32* pCmdSpace, uint64 address, uint32 cmdId);

    virtual mmlib_status get_create_cmd_size(mmlib_cmd_size* size);

    virtual mmlib_status build_create_cmd(
        mmlib_dec_cmd_buffer&   buffer
    );

    virtual mmlib_status get_decode_cmd_size(
        const mmlib_dec_cmd_param& param,
        mmlib_cmd_size* size
    );

    virtual mmlib_status build_decode_cmd(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer
    );

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    ) = 0;

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    ) = 0;

    mmlib_allocator get_allocator() const { return m_allocator; }

protected:
     void SetDecodeTargetResource(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    );

    mmlib_status get_surface_plane_info(
        mmlib_surface_info* pSurface,
        mmlib_plane_info** ppLumaPlane,
        mmlib_plane_info** ppChromaPlane
    );

    mmlib_status collect_dec_cmd_buffers(
        mmlib_dec_cmd_buffer& buffer
    );

    uint32* write_sw_context_buf_cmd(
        uint32* pCmdSpace);

    uint32* write_create_msg_buf_cmd(
        uint32* pCmdSpace);

    uint32* write_decode_msg_buf_cmd(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        uint32* pCmdSpace);

    uint32* write_bitstream_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace);

    uint32* write_decode_target_buf_cmd(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        uint32* pCmdSpace);

    uint32* write_dpb_buf_cmd(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        uint32* pCmdSpace);

    uint32* write_hw_context_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace);

    virtual uint32* write_aux_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace);

    uint32* write_postproc_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace);

    uint32* write_postproc_hist_buf_cmd(
        uint32* pCmdSpace);

    mmlib_status build_aot_message(
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage,
        uint32 curr_id,
        const uint32* ref_id_list,
        uint8 num_ref);

    uint32 convert_to_fw_codec(mmlib_decode_type codec);

    bool is_video_subsample_444(const mmlib_dec_cmd_param& param);
    bool is_video_subsample_422(const mmlib_dec_cmd_param& param);
    bool is_video_high_bit_depth(const mmlib_dec_cmd_param& param);

protected:
    MMlibNveDecodeEngine* m_pEngine;
    mmlib_allocator m_allocator;
    mmlib_dec_session_param m_param;

    uint32 m_session_id;
    uint32 m_dpbSize;
    uint32 m_dpbSizeWorstCase;
    uint32 m_frame_index;

    mmlib_dec_buffer* m_embedded_buffer;
    mmlib_dec_buffer* m_session_buffer;
    mmlib_dec_buffer* m_bitstream_buffer;
    // Histogram outputs for the current frame, each optional, indexed by NveHistComponent
    enum NveHistComponent { NveHistY = 0, NveHistU = 1, NveHistV = 2, NveHistCount = 3 };
    mmlib_dec_buffer* m_histogram_buffer[NveHistCount];

    // Firmware keeps the post processor enabled for the rest of the session once a CMD_POSTPROC_BUFFER is sent,
    // and reuses the last post processor buffer it was given. So once started, it must be sent with every frame.
    bool m_postproc_started;

    mmlib_plane_info* m_pLumaPlane;
    mmlib_plane_info* m_pChromaPlane;

    mmlib_plane_info* m_pDpbPlane;

    uint8* m_begin_cmd_ptr;
    uint8* m_begin_embedded_ptr;

    uint8* m_cmd_ptr;
    uint8* m_embedded_ptr;

    uint32 m_session_offset;
    uint32 m_bitstream_offset;
};

// =====================================================================================================================
//
class MMlibNveDecoderH264 : public MMlibNveDecoder
{
public:
    MMlibNveDecoderH264(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);

    virtual mmlib_status get_decode_cmd_size(
        const mmlib_dec_cmd_param& param,
        mmlib_cmd_size* size
    ) override;

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    ) override;

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    ) override;
};

// =====================================================================================================================
//
class MMlibNveDecoderHEVC : public MMlibNveDecoder
{
public:
    MMlibNveDecoderHEVC(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);

    virtual mmlib_status get_decode_cmd_size(
        const mmlib_dec_cmd_param& param,
        mmlib_cmd_size* size
    ) override;

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    ) override;

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    ) override;

private:
    virtual uint32* write_aux_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace) override;
};

// =====================================================================================================================
//
class MMlibNveDecoderVP9 : public MMlibNveDecoder
{
public:
    MMlibNveDecoderVP9(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);

    virtual mmlib_status get_decode_cmd_size(
        const mmlib_dec_cmd_param& param,
        mmlib_cmd_size* size
    ) override;

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    ) override;

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    ) override;

private:
    virtual uint32* write_aux_buf_cmd(
        const mmlib_dec_cmd_param& param,
        uint32* pCmdSpace) override;
};

// =====================================================================================================================
//
class MMlibNveDecoderAV1 : public MMlibNveDecoder
{
public:
    MMlibNveDecoderAV1(MMlibNveDecodeEngine* pEngine, const mmlib_dec_session_param& param);

    virtual mmlib_status get_decode_cmd_size(
        const mmlib_dec_cmd_param& param,
        mmlib_cmd_size* size
    ) override;

    virtual mmlib_status build_decode_message(
        const mmlib_dec_cmd_param& param,
        void* pMessage
    ) override;

    virtual mmlib_status build_aot_message(
        const mmlib_dec_cmd_param& param,
        mmlib_dec_cmd_buffer& buffer,
        void* pMessage
    ) override;
};
