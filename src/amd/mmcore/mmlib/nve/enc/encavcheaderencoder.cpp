/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcheaderencoder.cpp
* @brief Contains the implementation for EncAvcHeaderEncoder class.
***************************************************************************************************
*/

#include "encutility.h"
#include "encavcheaderencoder.h"
#include "encentropyencoder.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncAvcHeaderEncoder::ConvertAvcProfileToIdc
*
*   @brief
*       Convert AvcProfile to profile_idc
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAvcHeaderEncoder::ConvertAvcProfileToIdc(mmlib_enc_avc_profile profile)
{
    uint32 profileIdc = 0;
    switch (profile)
    {
    case MMLIB_ENC_AVC_PROFILE_BASELINE:
        profileIdc = 66;
        break;
    case MMLIB_ENC_AVC_PROFILE_MAIN:
        profileIdc = 77;
        break;
    case MMLIB_ENC_AVC_PROFILE_HIGH:
        profileIdc = 100;
        break;
    case MMLIB_ENC_AVC_PROFILE_HIGH_10:
        profileIdc = 110;
        break;
    case MMLIB_ENC_AVC_PROFILE_HIGH_444:
        profileIdc = 244;
        break;
    }
    return profileIdc;
}

/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncAvcHeaderEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcHeaderEncoder::EncAvcHeaderEncoder(EncUtilClientSettings* pClientSettings)
    :
    BaseClass(pClientSettings)
{
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::~EncAvcHeaderEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcHeaderEncoder::~EncAvcHeaderEncoder()
{
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodeAud
*
*   @brief
*       Encode AUD
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcHeaderEncoder::EncodeAud(
    mmlib_enc_avc_picture_type pictureType,     ///< [in] picture type
    uint8*                     pBuffer,         ///< [out] pointer to the buffer to receive AUD data
    uint32*                    pSize            ///< [in, out] if pBuffer == NULL, pass out size of the AUD data. If pBuffer != NULL, pass in the size of the buffer and pass out the size of the AUD data
)
{
    EncEntropyByteOutput headerByteOutput(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerByteOutput);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x09, 8);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    // primary_pic_type
    switch (pictureType)
    {
    case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
    case MMLIB_ENC_AVC_PICTURE_TYPE_I:
        entropyEncoder.CodeFixedBits(0, 3);
        break;

    case MMLIB_ENC_AVC_PICTURE_TYPE_P:
    case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
        entropyEncoder.CodeFixedBits(1, 3);
        break;

    case MMLIB_ENC_AVC_PICTURE_TYPE_B:
        entropyEncoder.CodeFixedBits(2, 3);
        break;

    default:
        ASSERT_MESSAGE(false, L"unexpected picture type.");
        entropyEncoder.CodeFixedBits(2, 3);
    }

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = (entropyEncoder.GetBitsOutput() + 7) / 8;

    return;
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodePrefixNalu
*
*   @brief
*       Encode prefix NALU
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcHeaderEncoder::EncodePrefixNalu(
    bool                    isIdr,                  ///< [in] is IDR?
    bool                    isReferencePicture,     ///< [in] is reference picture
    uint32                  temporalId,             ///< [in] temporal ID
    uint8*                  pBuffer,                ///< [out] pointer to the buffer to receive the Nalu data
    uint32*                 pSize,                  ///< [in, out] if pBuffer == NULL, pass out size of the Nalu data in bytes.
                                                    //             If pBuffer != NULL, pass in the size of the buffer in bytes and pass out the size of the nalu data in bytes.
                                                    //             Note that the buffer size must be DWORD (4 bytes) aligned.
    bool                    outputDword             ///< [in] true if output in dwords, false for bytes
)
{
    EncEntropyDwordOutput dwordOutput(m_pClientSettings, reinterpret_cast<uint32*>(pBuffer), *pSize / sizeof(uint32));
    EncEntropyByteOutput byteOutput(m_pClientSettings, pBuffer, *pSize);
    EncEntropyOutput* pHeaderOutput = nullptr;
    if (outputDword)
    {
        pHeaderOutput = &dwordOutput;
    }
    else
    {
        pHeaderOutput = &byteOutput;
    }

    EncEntropyEncoder entropyEncoder(m_pClientSettings, pHeaderOutput);

    uint32 nalRefIdc = isIdr ? 3 : (isReferencePicture ? 2 : 0);

    // Nal header
    entropyEncoder.SetEmulationPrevention(false);

    entropyEncoder.CodeFixedBits(0x00000001, 32);

    // forbidden_zero_bit
    entropyEncoder.CodeFixedBits(0x0, 1);

    // nal_ref_idc
    entropyEncoder.CodeFixedBits(nalRefIdc, 2);

    // nal_unit_type = 14 (Prefix NAL unit)
    entropyEncoder.CodeFixedBits(0xe, 5);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    // svc_extension_flag
    entropyEncoder.CodeFixedBits(0x1, 1);

    // idr_flag
    entropyEncoder.CodeFixedBits(isIdr ? 0x1 : 0x0, 1);

    // priority_id
    entropyEncoder.CodeFixedBits(0x0, 6);

    // no_inter_layer_pred_flag
    entropyEncoder.CodeFixedBits(0x1, 1);

    // dependency_id
    entropyEncoder.CodeFixedBits(0x0, 3);

    // quality_id
    entropyEncoder.CodeFixedBits(0x0, 4);

    // temporal_id
    entropyEncoder.CodeFixedBits(temporalId, 3);

    // use_ref_base_pic_flag
    entropyEncoder.CodeFixedBits(0x0, 1);

    // discardable_flag
    entropyEncoder.CodeFixedBits(0x0, 1);

    // output_flag
    entropyEncoder.CodeFixedBits(0x1, 1);

    // reserved_three_2bits
    entropyEncoder.CodeFixedBits(0x3, 2);

    if (nalRefIdc != 0)
    {
        // store_ref_base_pic_flag
        entropyEncoder.CodeFixedBits(0x0, 1);

        // additional_prefix_nal_unit_extension_flag
        entropyEncoder.CodeFixedBits(0x0, 1);

        // RBSP trailing bits
        entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
        entropyEncoder.ByteAlign();             // byte align
    }

    entropyEncoder.Flush();

    *pSize = (entropyEncoder.GetBitsOutput() + 7) / 8;
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodeSliceHeader
*
*   @brief
*       Encode slice header
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcHeaderEncoder::EncodeSliceHeader(
    const mmlib_enc_avc_sps_param& spsParams,           ///< [in] SPS parameters
    const mmlib_enc_avc_pps_param& ppsParams,           ///< [in] PPS parameters
    const SliceHeaderParams&       sliceHeaderParams,   ///< [in] slice header parameters with picture type
    SliceHeader*                   pSliceHeaderInfo     ///< [out] pointer to retrieve slice header info
)
{
    ASSERT_MESSAGE(pSliceHeaderInfo != nullptr, L"Invalid pointer");

    EncEntropyDwordOutput headerOutput(m_pClientSettings,pSliceHeaderInfo->bitstream_template, MaxSliceHeaderTemplateSizeInDword);
    EncEntropyEncoder entropyEncoder(m_pClientSettings,&headerOutput);
    uint32 instructionIndex = 0;
    uint32 bitsCopied = 0;

    // Nal header
    entropyEncoder.SetEmulationPrevention(false);

    if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR)
    {
        entropyEncoder.CodeFixedBits(0x65, 8);
    }
    else
    {
        if (sliceHeaderParams.p_slice_header_param->is_reference_flag)
        {
            entropyEncoder.CodeFixedBits(0x41, 8);
        }
        else
        {
            entropyEncoder.CodeFixedBits(0x01, 8);
        }
    }


    entropyEncoder.Flush();
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_Copy;
    pSliceHeaderInfo->instructions[instructionIndex].num_bits = entropyEncoder.GetBitsOutput() - bitsCopied;
    bitsCopied = entropyEncoder.GetBitsOutput();
    instructionIndex++;

    //first_mb_in_slice
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_FirstMb;
    instructionIndex++;

    //slice_type
    switch (sliceHeaderParams.picture_type)
    {
    case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
    case MMLIB_ENC_AVC_PICTURE_TYPE_I:
        entropyEncoder.CodeFixedBits(0x08, 7);
        break;

    case MMLIB_ENC_AVC_PICTURE_TYPE_P:
    case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
        entropyEncoder.CodeFixedBits(0x06, 5);
        break;

    case MMLIB_ENC_AVC_PICTURE_TYPE_B:
        entropyEncoder.CodeFixedBits(0x07, 5);
        break;

    default:
        ASSERT_MESSAGE(false, L"Unsupported picture type.");
        return MMLIB_STATUS_INVALID_PARAM;
    }


    //pic_parameter_set_id
    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->pic_parameter_set_id);

    //if (separate_colour_plane_flag = = 1)
    //    colour_plane_id

    //frame number
    entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->frame_num % (1 << (spsParams.log2_max_frame_num_minus4 + 4)), (spsParams.log2_max_frame_num_minus4 + 4));

    /*if (!frame_mbs_only_flag) {
        field_pic_flag 2 u(1)
            if (field_pic_flag)
                bottom_field_flag 2 u(1)
    }*/
    // Field picture not supported.

    //idr_pic_id
    if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR)
    {
        entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->idr_pic_id);
    }

    /*if (pic_order_cnt_type = = 0) {
        pic_order_cnt_lsb 2 u(v)
            if (bottom_field_pic_order_in_frame_present_flag && !field_pic_flag)
                delta_pic_order_cnt_bottom 2 se(v)
    }*/
    if (spsParams.pic_order_cnt_type == 0)
    {
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->picture_order_count %
            (1 << (spsParams.log2_max_pic_order_cnt_lsb_minus4 + 4)), spsParams.log2_max_pic_order_cnt_lsb_minus4 + 4);
    }

    /*if (pic_order_cnt_type = = 1 && !delta_pic_order_always_zero_flag) {
        delta_pic_order_cnt[0] 2 se(v)
            if (bottom_field_pic_order_in_frame_present_flag && !field_pic_flag)
                delta_pic_order_cnt[1] 2 se(v)
    }*/
    else if (spsParams.pic_order_cnt_type == 1 && !spsParams.delta_pic_order_always_zero_flag)
    {
        entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->delta_pic_order_cnt0);
    }

    //if (redundant_pic_cnt_present_flag)
    //      redundant_pic_cnt 2 ue(v)
    if (ppsParams.redundant_pic_cnt_present_flag)
    {
        entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->redundant_pic_cnt);
    }

    // if (slice_type = = B)
    if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
    {
        //direct_spatial_mv_pred_flag
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->direct_spatial_mv_pred_flag ? 1 : 0, 1);
    }

    // if( slice_type = = P | | slice_type = = SP | | slice_type = = B ) {
    if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_P ||
        sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP ||
        sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
    {
        // num_ref_idx_active_override_flag
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->num_ref_idx_active_override_flag, 1);

        /*if (num_ref_idx_active_override_flag) {
            num_ref_idx_l0_active_minus1 2 ue(v)
                if (slice_type = = B)
                    num_ref_idx_l1_active_minus1 2 ue(v)
        }*/
        if (sliceHeaderParams.p_slice_header_param->num_ref_idx_active_override_flag)
        {
            entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_ref_idx_l0_active_minus1);
            if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
            {
                entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_ref_idx_l1_active_minus1);
            }
        }

        EncodeRefListModification(entropyEncoder,
                                  sliceHeaderParams.p_slice_header_param->ref_list0_mod_operations,
                                  sizeof(sliceHeaderParams.p_slice_header_param->ref_list0_mod_operations) /
                                      sizeof(sliceHeaderParams.p_slice_header_param->ref_list0_mod_operations[0]));

        if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_B)
        {
            EncodeRefListModification(entropyEncoder,
                                      sliceHeaderParams.p_slice_header_param->ref_list1_mod_operations,
                                      sizeof(sliceHeaderParams.p_slice_header_param->ref_list1_mod_operations) /
                                          sizeof(sliceHeaderParams.p_slice_header_param->ref_list1_mod_operations[0]));
        }
    }

    if (sliceHeaderParams.picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR)
    {
        // no_output_of_prior_pics_flag
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->no_output_of_prior_pics_flag, 1);

        // long_term_reference_flag
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->long_term_reference_flag, 1);
    }
    // if( nal_ref_idc != 0 )
    else if (sliceHeaderParams.p_slice_header_param->is_reference_flag)
    {
        bool refPicMarkingPresent = sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[0].operation != MMLIB_ENC_AVC_REF_PIC_MARKING_OP_END;
        //adaptive_ref_pic_marking_mode_flag 2 | 5 u(1)
        entropyEncoder.CodeFixedBits(refPicMarkingPresent, 1);
         // if (adaptive_ref_pic_marking_mode_flag
        if (refPicMarkingPresent)
        {
            /* 7.3.3.3 Decoded reference picture marking syntax
             dec_ref_pic_marking() {
                do {
                    memory_management_control_operation 2 | 5 ue(v)
                        if (memory_management_control_operation = = 1 | |
                            memory_management_control_operation = = 3)
                            difference_of_pic_nums_minus1 2 | 5 ue(v)
                            if (memory_management_control_operation = = 2)
                                long_term_pic_num 2 | 5 ue(v)
                                if (memory_management_control_operation = = 3 | |
                                    memory_management_control_operation = = 6)
                                    long_term_frame_idx 2 | 5 ue(v)
                                    if (memory_management_control_operation = = 4)
                                        max_long_term_frame_idx_plus1 2 | 5 ue(v)
                } while (memory_management_control_operation != 0)
            }
            */
            bool bEndOperation = false;
            for (uint32 i = 0; i < sizeof(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations) / sizeof(mmlib_enc_avc_ref_pic_marking_operation); i++)
            {
                switch (sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].operation)
                {

                case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_SHORT_TERM:
                    entropyEncoder.CodeUe(1);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].difference_of_pic_nums_minus1);
                    break;
                case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_LONG_TERM:
                    entropyEncoder.CodeUe(2);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].long_term_pic_num);
                    break;
                case  MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_LONG_TERM:
                    entropyEncoder.CodeUe(3);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].difference_of_pic_nums_minus1);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].long_term_frame_idx);
                    break;
                case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_SET_MAX_LONG_TERM_INDEX:
                    entropyEncoder.CodeUe(4);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].max_long_term_frame_idx_plus1);
                    break;
                case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_UNMARK_ALL:
                    entropyEncoder.CodeUe(5);
                    break;
                case MMLIB_ENC_AVC_REF_PIC_MARKING_OP_MARK_CURRENT_AS_LONG_TERM:
                    entropyEncoder.CodeUe(6);
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->ref_pic_marking_operations[i].long_term_frame_idx);
                    break;
                case  MMLIB_ENC_AVC_REF_PIC_MARKING_OP_END:
                    entropyEncoder.CodeUe(0);
                    bEndOperation = true;
                    break;
                }
                if (bEndOperation)
                {
                    break;
                }
            }
        }

    }

    if ((sliceHeaderParams.picture_type != MMLIB_ENC_AVC_PICTURE_TYPE_IDR) &&
        (sliceHeaderParams.picture_type != MMLIB_ENC_AVC_PICTURE_TYPE_I) &&
        (ppsParams.cabac_enable))
    {
        //cabac_init_idc
        entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->cabac_init_idc);
    }

    entropyEncoder.Flush();
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_Copy;
    pSliceHeaderInfo->instructions[instructionIndex].num_bits = entropyEncoder.GetBitsOutput() - bitsCopied;
    bitsCopied = entropyEncoder.GetBitsOutput();
    instructionIndex++;
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_SliceQpDelta;
    instructionIndex++;

    //if(deblocking_filter_control_present_flag)
    //{
    if (ppsParams.deblocking_filter_control_present_flag)
    {
        //disable_deblocking_filter_idc
        entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->disable_deblocking_filter_idc);

        if (!sliceHeaderParams.p_slice_header_param->disable_deblocking_filter_idc)
        {
            // slice_alpha_c0_offset_div2
            entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->slice_alpha_c0_offset_div2);
            // slice_beta_offset_div2
            entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->slice_beta_offset_div2);
        }
    }

    entropyEncoder.Flush();
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_Copy;
    pSliceHeaderInfo->instructions[instructionIndex].num_bits = entropyEncoder.GetBitsOutput() - bitsCopied;
    bitsCopied = entropyEncoder.GetBitsOutput();
    instructionIndex++;

    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_End;

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodeSps
*
*   @brief
*       Encode SPS
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcHeaderEncoder::EncodeSps(
    const mmlib_enc_avc_sps_param& spsParams,   ///< [in] SPS parameters
    const mmlib_enc_avc_vui_param* pVuiParams,  ///< [in] VUI parameters (nullable)
    uint8*                         pBuffer,     ///< [out] pointer to the buffer to receive SPS data.
    uint32*                        pSize        ///< [in, out] If pBuffer == NULL, pass out size of the SPS data.
                                                ///<           If pBuffer != NULL, pass in the size of the buffer and pass out the size of the SPS data
)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x67, 8);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    //SPS: profile_idc
    uint32 profileIdc = ConvertAvcProfileToIdc(spsParams.profile);
    entropyEncoder.CodeFixedBits(profileIdc, 8);

    // constraint_set_flags :[flag0, flag1, flag2, flag3, flag4, flag5]
    entropyEncoder.CodeFixedBits(spsParams.constraint_set_flags, 6);

    // reserved_zero_2bits
    entropyEncoder.CodeFixedBits(0x0, 2);

    // level_idc
    entropyEncoder.CodeFixedBits(spsParams.level, 8);

    // seq_parameter_set_id
    entropyEncoder.CodeUe(spsParams.seq_parameter_set_id);

    if ((profileIdc == 100) || (profileIdc == 110) || (profileIdc == 122) ||
        (profileIdc == 244) || (profileIdc == 44) || (profileIdc == 83) ||
        (profileIdc == 86) || (profileIdc == 118) || (profileIdc == 128) || (profileIdc == 138))
    {
        // chroma_format_idc
        switch (spsParams.chroma_subsampling)
        {
        case MMLIB_YUV_420:
            entropyEncoder.CodeUe(1);
            break;
        case MMLIB_YUV_422:
            entropyEncoder.CodeUe(2);
            break;
        case MMLIB_YUV_444:
            entropyEncoder.CodeUe(3);
            break;
        case MMLIB_YUV_400:
            entropyEncoder.CodeUe(0);
            break;
        default:
            ASSERT_MESSAGE(false, L"unexpected chroma format.");
            return;
        }

        if (spsParams.chroma_subsampling == MMLIB_YUV_444)
        {
            // separate_colour_plane_flag
            entropyEncoder.CodeFixedBits(0x0, 1);
        }

        //bit_depth_luma_minus8
        entropyEncoder.CodeUe(spsParams.bit_depth - 8);

        //bit_depth_chroma_minus8
        entropyEncoder.CodeUe(spsParams.bit_depth - 8);

        // qpprime_y_zero_transform_bypass_flag and seq_scaling_matrix_present_flag
        entropyEncoder.CodeFixedBits(0x0, 2);
    }

    // log2_max_frame_num_minus4
    entropyEncoder.CodeUe(spsParams.log2_max_frame_num_minus4);     /// @note We hardcode log2_max_frame_num_minus4 = 0 until new feature requires to change this in the future

    // pic_order_cnt_type
    entropyEncoder.CodeUe(spsParams.pic_order_cnt_type);

    if (spsParams.pic_order_cnt_type == 0)
    {
        // log2_max_pic_order_cnt_lsb_minus4
        entropyEncoder.CodeUe(spsParams.log2_max_pic_order_cnt_lsb_minus4);
    }
    else if (spsParams.pic_order_cnt_type == 1)
    {
        entropyEncoder.CodeFixedBits(spsParams.delta_pic_order_always_zero_flag, 1);
        entropyEncoder.CodeSe(spsParams.offset_for_non_ref_pic);
        entropyEncoder.CodeSe(spsParams.offset_for_top_to_bottom_field);
        entropyEncoder.CodeUe(spsParams.num_ref_frames_in_pic_order_cnt_cycle);
        ASSERT_MESSAGE(spsParams.num_ref_frames_in_pic_order_cnt_cycle < 256, L"numRefFramesInPicOrderCntCycle must be < 256");
        for (uint32 i = 0; i < spsParams.num_ref_frames_in_pic_order_cnt_cycle; i++)
        {
            entropyEncoder.CodeSe(spsParams.p_offset_for_ref_frame[i]);
        }
    }

    // max_num_ref_frames
    entropyEncoder.CodeUe(spsParams.max_num_ref_frames);

    // gaps_in_frame_num_value_allowed_flag
    entropyEncoder.CodeFixedBits(spsParams.gaps_in_frame_num_value_allowed_flag, 1);

    // pic_width_in_mbs_minus1
    entropyEncoder.CodeUe(spsParams.pic_width_in_mbs_minus1);

    // pic_height_in_map_units_minus1
    entropyEncoder.CodeUe(spsParams.pic_height_in_map_units_minus1);

    // frame_mbs_only_flag
    entropyEncoder.CodeFixedBits(0x1, 1);

    /*if (!frame_mbs_only_flag)
    {
        // mb_adaptive_frame_field_flag
        entropyEncoder.CodeFixedBits(0x0, 1);
    }*/

    // direct_8x8_inference_flag
    entropyEncoder.CodeFixedBits(0x1, 1);
    // frame_cropping_flag
    entropyEncoder.CodeFixedBits(spsParams.frame_cropping_flag, 1);
    if (spsParams.frame_cropping_flag)
    {
        // frame_crop_left_offset
        entropyEncoder.CodeUe(spsParams.frame_crop_left_offset);

        // frame_crop_right_offset
        entropyEncoder.CodeUe(spsParams.frame_crop_right_offset);

        // frame_crop_top_offset
        entropyEncoder.CodeUe(spsParams.frame_crop_top_offset);

        // frame_crop_bottom_offset
        entropyEncoder.CodeUe(spsParams.frame_crop_bottom_offset);
    }

    // vui_parameters_present_flag
    entropyEncoder.CodeFixedBits(pVuiParams != nullptr, 1);
    if (pVuiParams != nullptr)
    {
        //aspect_ratio_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->aspect_ratio_info_present_flag, 1);
        if (pVuiParams->aspect_ratio_info_present_flag)
        {
            // aspect_ratio_idc u(8)
            entropyEncoder.CodeFixedBits(pVuiParams->aspect_ratio_idc, 8);

            if (pVuiParams->aspect_ratio_idc == 255) // if( aspect_ratio_idc = = Extended_SAR )
            {
                // sar_width u(16)
                entropyEncoder.CodeFixedBits(pVuiParams->sar_width, 16);

                // sar_height u(16)
                entropyEncoder.CodeFixedBits(pVuiParams->sar_height, 16);
            }
        }

        // overscan_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->overscan_info_present_flag, 1);
        if (pVuiParams->overscan_info_present_flag)
        {
            // overscan_appropriate_flag u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->overscan_appropriate_flag, 1);
        }

        // video_signal_type_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->video_signal_type_present_flag, 1);
        if (pVuiParams->video_signal_type_present_flag)
        {
            // video_format u(3)
            entropyEncoder.CodeFixedBits(pVuiParams->video_format, 3);

            // video_full_range_flag u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->video_full_range_flag, 1);

            if (pVuiParams->color_description_present_flag)
            {
                // colour_description_present_flag u(1)
                entropyEncoder.CodeFixedBits(0x1, 1);


                // colour_primaries u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->color_primaries, 8);

                // transfer_characteristics 0 u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->transfer_characteristics, 8);

                // matrix_coefficients 0 u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->matrix_coefficients, 8);
            }
            else
            {
                // colour_description_present_flag u(1)
                entropyEncoder.CodeFixedBits(0x0, 1);
            }
        }

        // chroma_loc_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->chroma_loc_info_present_flag, 1);
        if (pVuiParams->chroma_loc_info_present_flag)
        {
            // chroma_sample_loc_type_top_field 0 ue(v)
            entropyEncoder.CodeUe(pVuiParams->chroma_sample_loc_type_top_field);

            // chroma_sample_loc_type_bottom_field 0 ue(v)
            entropyEncoder.CodeUe(pVuiParams->chroma_sample_loc_type_bottom_field);
        }

        // timing_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->timing_info_present_flag, 1);
        if (pVuiParams->timing_info_present_flag)
        {
            // num_units_in_tick 0 u(32)
            entropyEncoder.CodeFixedBits(pVuiParams->num_units_in_tick, 32);

            // time_scale 0 u(32)
            entropyEncoder.CodeFixedBits(pVuiParams->time_scale, 32);

            // fixed_frame_rate_flag 0 u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->fixed_frame_rate_flag, 1);
        }

        // nal_hrd_parameters_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->nal_hrd_parameters_present_flag, 1);
        if (pVuiParams->nal_hrd_parameters_present_flag)
        {
            EncodeHrdParams(entropyEncoder, *pVuiParams);
        }
        // vcl_hrd_parameters_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->vcl_hrd_parameters_present_flag, 1);
        if (pVuiParams->vcl_hrd_parameters_present_flag)
        {
            EncodeHrdParams(entropyEncoder, *pVuiParams);
        }

        if (pVuiParams->nal_hrd_parameters_present_flag || pVuiParams->vcl_hrd_parameters_present_flag)
        {
            // low_delay_hrd_flag u(1)
            entropyEncoder.CodeFixedBits(0x0, 1);
        }

        // pic_struct_present_flag u(1)
        entropyEncoder.CodeFixedBits(0x0, 1);

        // bitstream_restriction_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->bitstream_restriction_flag, 1);

        //if( bitstream_restriction_flag ) {
        if (pVuiParams->bitstream_restriction_flag)
        {
            // motion_vectors_over_pic_boundaries_flag u(1)
            entropyEncoder.CodeFixedBits(0x1, 1);

            // max_bytes_per_pic_denom ue(v)
            entropyEncoder.CodeUe(0);

            // max_bits_per_mb_denom ue(v)
            entropyEncoder.CodeUe(0);

            // log2_max_mv_length_horizontal ue(v)
            entropyEncoder.CodeUe(16);

            // log2_max_mv_length_vertical ue(v)
            entropyEncoder.CodeUe(16);

            // max_num_reorder_frames 0 ue(v)
            entropyEncoder.CodeUe(pVuiParams->max_num_reorder_frames);

            // max_dec_frame_buffering 0 ue(v)
            entropyEncoder.CodeUe(pVuiParams->max_dec_frame_buffering);
        // }
        }
    } // VUI coding
    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    return;
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodePps
*
*   @brief
*       Encode PPS(pic_parameter_set_rbsp( ) { C Descriptor)
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcHeaderEncoder::EncodePps(
    const mmlib_enc_avc_pps_param& ppsParams,   ///< [in] PPS parameters
    uint8*                         pBuffer,     ///< [out] pointer to the buffer to receive PPS data.
    uint32*                        pSize        ///< [in, out] If pBuffer == NULL, pass out size of the PPS data.
                                                ///<           If pBuffer != NULL, pass in the size of the buffer and pass out the size of the SPS data
)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x68, 8);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    // pic_parameter_set_id
    entropyEncoder.CodeUe(ppsParams.pic_parameter_set_id);

    // seq_parameter_set_id
    entropyEncoder.CodeUe(ppsParams.seq_parameter_set_id);

    // entropy_coding_mode_flag
    entropyEncoder.CodeFixedBits(ppsParams.cabac_enable, 1);

    // bottom_field_pic_order_in_frame_present_flag
    entropyEncoder.CodeFixedBits(0x0, 1);

    // num_slice_groups_minus1
    entropyEncoder.CodeUe(0);

    // num_ref_idx_l0_default_active_minus1
    entropyEncoder.CodeUe(ppsParams.num_ref_idx_l0_default_active_minus1);

    // num_ref_idx_l1_default_active_minus1
    entropyEncoder.CodeUe(ppsParams.num_ref_idx_l1_default_active_minus1);

    // weighted_pred_flag
    entropyEncoder.CodeFixedBits(0, 1);

    // weighted_bipred_idc
    uint32 weightedBipredIdc = (ppsParams.weighted_bi_pred_mode == MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_IMPLICIT) ? 2 : 0;
    entropyEncoder.CodeFixedBits(weightedBipredIdc, 2);

    // pic_init_qp_minus26
    entropyEncoder.CodeSe(0);

    // pic_init_qs_minus26
    entropyEncoder.CodeSe(0);

    // chroma_qp_index_offset
    entropyEncoder.CodeSe(ppsParams.chroma_qp_index_offset);

    // deblocking_filter_control_present_flag
    entropyEncoder.CodeFixedBits(ppsParams.deblocking_filter_control_present_flag, 1);

    // constrained_intra_pred_flag
    entropyEncoder.CodeFixedBits(ppsParams.constrained_intra_pred_flag, 1);

    // redundant_pic_cnt_present_flag
    entropyEncoder.CodeFixedBits(ppsParams.redundant_pic_cnt_present_flag, 1);

    //if (more_rbsp_data()) {
    if (ppsParams.transform_8x8_mode_flag || (ppsParams.second_chroma_qp_index_offset != ppsParams.chroma_qp_index_offset))
    {
        // transform_8x8_mode_flag 1 u(1)
        entropyEncoder.CodeFixedBits(ppsParams.transform_8x8_mode_flag, 1);

        // pic_scaling_matrix_present_flag
        entropyEncoder.CodeFixedBits(0, 1);

        //second_chroma_qp_index_offset 1 se(v)
        entropyEncoder.CodeSe(ppsParams.second_chroma_qp_index_offset);
    }

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    return;
}



/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodeHrdParams
*
*   @brief
*       The helper function to encode HRD parameters in VUI
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcHeaderEncoder::EncodeHrdParams(
    EncEntropyEncoder&             entropyEncoder,     ///< [in] entropy encoder object
    const mmlib_enc_avc_vui_param& vuiParams           ///< [in] VUI params (contains HRD params)
)
{
    // cpb_cnt_minus1 0 | 5 ue(v)
    entropyEncoder.CodeUe(vuiParams.cpb_cnt_minus1);
    // bit_rate_scale 0 | 5 u(4)
    entropyEncoder.CodeFixedBits(vuiParams.bit_rate_scale, 4);
    // cpb_size_scale 0 | 5 u(4)
    entropyEncoder.CodeFixedBits(vuiParams.cpb_size_scale, 4);
    ASSERT_MESSAGE(vuiParams.cpb_cnt_minus1 < 32, L"cpb_cnt_minus1 must be < 32");
    for (uint32 i = 0; i <= vuiParams.cpb_cnt_minus1; i++)
    {
        //bit_rate_value_minus1[SchedSelIdx] 0 | 5 ue(v)
        entropyEncoder.CodeUe(vuiParams.bit_rate_value_minus1[i]);
        //cpb_size_value_minus1[SchedSelIdx] 0 | 5 ue(v)
        entropyEncoder.CodeUe(vuiParams.cpb_size_value_minus1[i]);
        // cbr_flag[SchedSelIdx] 0 | 5 u(1)
        entropyEncoder.CodeFixedBits(vuiParams.cbr_flag[i], 1);
    }
    // initial_cpb_removal_delay_length_minus1 0 | 5 u(5)
    entropyEncoder.CodeFixedBits(vuiParams.initial_cpb_removal_delay_length_minus1, 5);
    // cpb_removal_delay_length_minus1 0 | 5 u(5)
    entropyEncoder.CodeFixedBits(vuiParams.cpb_removal_delay_length_minus1, 5);
    //  dpb_output_delay_length_minus1 0 | 5 u(5)
    entropyEncoder.CodeFixedBits(vuiParams.dpb_output_delay_length_minus1, 5);
    // time_offset_length 0 | 5 u(5)
    entropyEncoder.CodeFixedBits(vuiParams.time_offset_length, 5);
}


/**
***************************************************************************************************
*   EncAvcHeaderEncoder::EncodeRefListModification
*
*   @brief
*       The helper function to encode reference List modification
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAvcHeaderEncoder::EncodeRefListModification(
    EncEntropyEncoder&                        entropyEncoder,                 ///< [in] entropy encoder object
    const mmlib_enc_avc_ref_pic_mod_operation pRefListModification[],         ///< [in] the list modification operations
    uint32                                    numRefListModification          ///< [in] number of entries in pRefListModification
)
{
    //ref_pic_list_modification_flag_l0/l1 2 u(1)
    uint32 refPicListModificatinFlag = (numRefListModification > 0) &&
                                       (pRefListModification[0].operation != MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END);
    entropyEncoder.CodeFixedBits(refPicListModificatinFlag, 1);
    //if (ref_pic_list_modification_flag_l0
    if (refPicListModificatinFlag)
    {
        /*
            do {
                modification_of_pic_nums_idc 2 ue(v)
                if( modification_of_pic_nums_idc = = 0 | |
                modification_of_pic_nums_idc = = 1 )
                abs_diff_pic_num_minus1 2 ue(v)
                else if( modification_of_pic_nums_idc = = 2 )
                long_term_pic_num 2 ue(v)
            } while( modification_of_pic_nums_idc != 3 )
        */
        for (uint32 i = 0; i < numRefListModification; i++)
        {
            bool exitLoop = false;
            switch (pRefListModification[i].operation)
            {
            case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_SUBTRACT:
                entropyEncoder.CodeUe(0);
                entropyEncoder.CodeUe(pRefListModification[i].abs_diff_pic_num_minus1);
                break;
            case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_SHORT_TERM_ADD:
                entropyEncoder.CodeUe(1);
                entropyEncoder.CodeUe(pRefListModification[i].abs_diff_pic_num_minus1);
                break;
            case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_LONG_TERM:
                entropyEncoder.CodeUe(2);
                entropyEncoder.CodeUe(pRefListModification[i].long_term_pic_num);
                break;
            case MMLIB_ENC_AVC_REF_PIC_MODIFICATION_OPERATION_END:
                entropyEncoder.CodeUe(3);
                exitLoop = true;
                break;

            default:
                break;
            }
            if (exitLoop)
            {
                break;
            }
        }
    }
}
