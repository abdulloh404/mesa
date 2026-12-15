/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcheaderencoder.h
* @brief header file for HEVC header encoder
***************************************************************************************************
*/

#include "enchevcheaderencoder.h"
#include "encentropyencoder.h"

using namespace MMLibNVE;

EncHevcHeaderEncoder::EncHevcHeaderEncoder(EncUtilClientSettings* pClientSettings)
    :
    BaseClass(pClientSettings)
{
}

EncHevcHeaderEncoder::~EncHevcHeaderEncoder()
{
}

mmlib_status EncHevcHeaderEncoder::EncodeSeiDisplayColourVolume(
    const mmlib_enc_hevc_sei_mastering_display_colour_volume_param& displayColourVolume,
    uint8*                                                          pBuffer,
    uint32*                                                         pSize
)
{
    EncEntropyDwordOutput headerOutput(m_pClientSettings, reinterpret_cast<uint32*>(pBuffer), *pSize / sizeof(uint32));
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutput);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    //Start Code: 0x00000001;
    entropyEncoder.CodeFixedBits(0x00000001, 32);

    entropyEncoder.CodeFixedBits(0, 1);   // forbidden_zero_bit f(1)
    entropyEncoder.CodeFixedBits(39, 6);  // nal_unit_type u(6)
    entropyEncoder.CodeFixedBits(0, 6);   // nuh_layer_id u(6)
    entropyEncoder.CodeFixedBits(1, 3);   // nuh_temporal_id_plus1 u(3)

                                          //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    //last_payload_type_byte
    entropyEncoder.CodeFixedBits(137, 8);

    //last_payload_size_byte
    entropyEncoder.CodeFixedBits(24, 8);

    //mastering_display_colour_volume(payloadSize)
    for (uint32 i = 0; i < NumColourPrimaries; i++)
    {
        //display_primaries_x[ c ]
        entropyEncoder.CodeFixedBits(displayColourVolume.display_primaries_x[i], 16);

        //display_primaries_y[ c ]
        entropyEncoder.CodeFixedBits(displayColourVolume.display_primaries_y[i], 16);
    }

    //white_point_x
    entropyEncoder.CodeFixedBits(displayColourVolume.white_point_x, 16);
    //white_point_y
    entropyEncoder.CodeFixedBits(displayColourVolume.white_point_y, 16);
    //max_display_mastering_luminance
    entropyEncoder.CodeFixedBits(displayColourVolume.max_display_mastering_luminance, 32);
    //min_display_mastering_luminance
    entropyEncoder.CodeFixedBits(displayColourVolume.min_display_mastering_luminance, 32);

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    return MMLIB_STATUS_OK;
}

mmlib_status EncHevcHeaderEncoder::EncodeSeiContentLightLevelInfo(
    const mmlib_enc_hevc_sei_content_light_level_param& contentLightLevelInfo,
    uint8*                                              pBuffer,
    uint32*                                             pSize
)
{
    EncEntropyDwordOutput headerOutput(m_pClientSettings, reinterpret_cast<uint32*>(pBuffer), *pSize / sizeof(uint32));
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutput);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    //Start Code: 0x00000001;
    entropyEncoder.CodeFixedBits(0x00000001, 32);

    entropyEncoder.CodeFixedBits(0, 1);   // forbidden_zero_bit f(1)
    entropyEncoder.CodeFixedBits(39, 6);  // nal_unit_type u(6)
    entropyEncoder.CodeFixedBits(0, 6);   // nuh_layer_id u(6)
    entropyEncoder.CodeFixedBits(1, 3);   // nuh_temporal_id_plus1 u(3)

                                          //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    //last_payload_type_byte
    entropyEncoder.CodeFixedBits(144, 8);

    //last_payload_type_byte
    entropyEncoder.CodeFixedBits(4, 8);

    //max_content_light_level
    entropyEncoder.CodeFixedBits(contentLightLevelInfo.max_content_light_level, 16);
    //max_pic_average_light_level
    entropyEncoder.CodeFixedBits(contentLightLevelInfo.max_pic_average_light_level, 16);


    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    return MMLIB_STATUS_OK;
}

void EncHevcHeaderEncoder::EncodeAud(
    const mmlib_enc_hevc_aud_param& audParams,                      ///< [in] AUD parameters
    uint8*                          pBuffer,                        ///< [out] pointer to the buffer to receive AUD data
    uint32*                         pSize                           ///< [in, out] if pBuffer == NULL, pass out size of the AUD data. If pBuffer != NULL, pass in the size of the buffer and pass out the size of the AUD data
)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    //Start Code: 0x00000001; forbiden zero bit (1 bit) 0x0, nal unit type (6 bit):33 (sps), nul_layer_id (6 bit): 0; nul_temporal_id_plus1 (3 bit): 1;
    entropyEncoder.CodeFixedBits(0x00000001, 32);

    entropyEncoder.CodeFixedBits(0, 1);  // forbidden_zero_bit f(1)

    entropyEncoder.CodeFixedBits(35/*AUD_NUT*/, 6);  // nal_unit_type u(6)
    entropyEncoder.CodeFixedBits(0, 6);  // nuh_layer_id u(6)
    entropyEncoder.CodeFixedBits(audParams.temporal_id + 1, 3);  // nuh_temporal_id_plus1 u(3)

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    // pic_type
    switch (audParams.pic_type)
    {
    case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
    case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
        entropyEncoder.CodeFixedBits(0, 3);  // nuh_temporal_id_plus1 u(3)
        break;

    case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
    case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
        entropyEncoder.CodeFixedBits(1, 3);  // nuh_temporal_id_plus1 u(3)
        break;

    case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
    case MMLIB_ENC_HEVC_PICTURE_TYPE_BSKIP:
        entropyEncoder.CodeFixedBits(2, 3);  // nuh_temporal_id_plus1 u(3)
        break;

    default:
        ASSERT_MESSAGE(false, L"unexpected picture type.");
        entropyEncoder.CodeFixedBits(2, 3);  // nuh_temporal_id_plus1 u(3)
        break;
    }

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = (entropyEncoder.GetBitsOutput() + 7) / 8;

    return;
}

static bool EncodeSliceCopyInstruction(
    EncEntropyEncoder& entropyEncoder,
    SliceHeader::_instruction& instruction,
    uint32& totalBitsCopied
)
{
    uint32 numBitsCopied;
    entropyEncoder.Flush();
    numBitsCopied = entropyEncoder.GetBitsOutput() - totalBitsCopied;
    if (numBitsCopied)
    {
        instruction.sliceHeaderInstruction = SliceHeaderInstruction_Copy;
        instruction.num_bits = numBitsCopied;
        totalBitsCopied = entropyEncoder.GetBitsOutput();
    }
    return numBitsCopied != 0;
}

mmlib_status EncHevcHeaderEncoder::EncodeSliceHeader(
    const mmlib_enc_hevc_sps_param& spsParams,              ///< [in] SPS parameters
    const mmlib_enc_hevc_pps_param& ppsParams,              ///< [in] PPS parameters
    const SliceHeaderParams&        sliceHeaderParams,      ///< [in] slice header parameters
    SliceHeader*                    pSliceHeaderInfo        ///< [out] pointer to retrieve slice header info
)
{
    ASSERT_MESSAGE(pSliceHeaderInfo != nullptr, L"Invalid pointer");

    EncEntropyDwordOutput headerOutput(m_pClientSettings, pSliceHeaderInfo->bitstream_template, MaxSliceHeaderTemplateSizeInDword);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutput);
    uint32 instructionIndex = 0;
    uint32 bitsCopied = 0;
    uint32 numPicTotalCurr = 0;

    const uint32 sliceNalUnitType = sliceHeaderParams.p_slice_header_param->nal_type;
    const bool saoEnabled = spsParams.sample_adaptive_offset_enabled_flag &&
                            (sliceHeaderParams.p_slice_header_param->sao_disabled == false);

    // Validate temporal ID constraints
    if ((sliceNalUnitType == MMLIB_ENC_HEVC_NAL_TYPE_TSA_N) ||
        (sliceNalUnitType == MMLIB_ENC_HEVC_NAL_TYPE_TSA_R))
    {
        ASSERT_MESSAGE(sliceHeaderParams.p_slice_header_param->temporal_id > 0, L"Conflict between Nal type and temporal ID");
    }
    else
    {
        ASSERT_MESSAGE(sliceHeaderParams.p_slice_header_param->temporal_id == 0, L"Conflict between Nal type and temporal ID");
    }

    entropyEncoder.SetEmulationPrevention(false);

    //Nal Unit Header
    //forbiden zero bit (1 bit) 0x0,
    entropyEncoder.CodeFixedBits(0x0, 1);

    //nal unit type (6 bit):
    entropyEncoder.CodeFixedBits(sliceNalUnitType, 6);

    //nul_layer_id (6 bit);
    entropyEncoder.CodeFixedBits(0, 6);

    //nul_temporal_id_plus1 (3 bit);
    entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->temporal_id + 1, 3);

    instructionIndex+=EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

    //first_slice_segment_in_pic_flag
    //write_gen_header_buf(pSM, p_slice_info->first_slice_segment_in_pic_flag, 1);
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_FirstSlice;
    instructionIndex++;

    if ((sliceNalUnitType >= 16) && (sliceNalUnitType <= 23))
    {
        //no_output_of_prior_pics_flag
        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->no_output_of_prior_pics_flag, 1);
    }

    //slice_pic_parameter_set_id
    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->slice_pic_parameter_set_id);

    instructionIndex += EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

    //if(!(p_slice_info->first_slice_segment_in_pic_flag))
    //{
    //    //since, in PPS,   dependent_slice_segments_enabled_flag : 1
    //    if(p_PPS->dependent_slice_segments_enable_flag)
    //    {
    //        //dependent_slice_segment_flag
    //        write_gen_header_buf(pSM, p_slice_info->dependent_slice_segment_flag, 1);
    //    }
    //    // slice_segment_address
    //    write_gen_header_buf(pSM, p_slice_info->slice_segment_address, p_h265_sps_info->ceil_log2_pic_size_in_ctbs_Y);
    //}
    if (ppsParams.dependent_slice_segments_enabled_flag)
    {
        pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_DependentSliceSegmentFlag;
        instructionIndex++;
    }
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_SliceSegmentAddress;
    instructionIndex++;
    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_DependentSliceEnd;
    instructionIndex++;

    //if(!p_slice_info->dependent_slice_segment_flag)
    {
        // num_extra_slice_header_bits = 0 according to spec
        // slice_reserved_flag[ i ]

        // slice_type
        uint32 sliceType = 1; // P;
        switch (sliceHeaderParams.picture_type)
        {
        case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
        case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
            sliceType = 2; // I;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
        case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
            sliceType = 1; // P;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
        case MMLIB_ENC_HEVC_PICTURE_TYPE_BSKIP:
            sliceType = 0; // B;
            break;

        default:
            ASSERT_MESSAGE(false, L"unexpected slice type.");
            return MMLIB_STATUS_INVALID_PARAM;
        }
        entropyEncoder.CodeUe(sliceType);

        // B-skip is coded as a B slice, so it needs every B-slice syntax element as well.
        const bool isBSlice = (sliceType == 0);

        //if (output_flag_present_flag)
        //    pic_output_flag
        if (ppsParams.output_flag_present_flag)
        {
            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->pic_output_flag, 1);
        }

        // if (separate_colour_plane_flag = = 1)
        //     colour_plane_id
        // the above is not coded since we don't support separate_colour_plane_flag == 1

        //if( nal_unit_type != IDR_W_RADL && nal_unit_type != IDR_N_LP )

        if ((sliceNalUnitType != 19 /*IDR_W_RADL*/) && (sliceNalUnitType != 20 /*IDR_N_LP*/))
        {
            // slice_pic_order_cnt_lsb
            uint32 log2MaxPicOrderCntLsb = spsParams.log2_max_pic_order_cnt_lsb_minus4 + 4;
            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->pic_order_cnt_val % (1 << log2MaxPicOrderCntLsb), log2MaxPicOrderCntLsb);

            // short_term_ref_pic_set_sps_flag
            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->short_term_ref_pic_set_sps_flag, 1);
            if (!sliceHeaderParams.p_slice_header_param->short_term_ref_pic_set_sps_flag)
            {
                numPicTotalCurr = EncodeShortTermRps(entropyEncoder,
                                                     (*sliceHeaderParams.p_slice_header_param->p_short_term_ref_pic_set),
                                                     spsParams.num_short_term_ref_pic_sets,
                                                     spsParams.num_short_term_ref_pic_sets);
            }
            else if (spsParams.num_short_term_ref_pic_sets>1)
            {
                entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->short_term_ref_pic_set_idx, CalculateCeilLog2(spsParams.num_short_term_ref_pic_sets));
            }

            // if( long_term_ref_pics_present_flag )
            if (spsParams.long_term_ref_pics_present_flag)
            {
                //if(num_long_term_ref_pics_sps > 0)
                //    num_long_term_sps
                if (sliceHeaderParams.p_slice_header_param->num_long_term_sps > 0)
                {
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_long_term_sps);
                }
                // num_long_term_pics
                entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_long_term_pics);

                //for( i = 0; i < num_long_term_sps + num_long_term_pics; i++ )
                for (uint32 i = 0; i < sliceHeaderParams.p_slice_header_param->num_long_term_sps + sliceHeaderParams.p_slice_header_param->num_long_term_pics; i++)
                {
                    //if(i < num_long_term_sps)
                    //{
                    //    if(num_long_term_ref_pics_sps > 1)
                    //        lt_idx_sps[i] u(v)
                    //}
                    if (i < sliceHeaderParams.p_slice_header_param->num_long_term_sps)
                    {
                        if (sliceHeaderParams.p_slice_header_param->num_long_term_sps > 1)
                        {
                            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->lt_idx_sps[i], CalculateCeilLog2(spsParams.num_long_term_ref_pics_sps));
                        }
                    }
                    //else
                    else {
                        //  poc_lsb_lt[i] u(v)
                        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->poc_lsb_lt[i], spsParams.log2_max_pic_order_cnt_lsb_minus4 +4);
                        //  used_by_curr_pic_lt_flag[i]
                        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->used_by_curr_pic_lt_flag[i], 1);
                        if (sliceHeaderParams.p_slice_header_param->used_by_curr_pic_lt_flag[i])
                        {
                            numPicTotalCurr++;
                        }
                    }


                    //    if(delta_poc_msb_present_flag[i])
                    //        delta_poc_msb_cycle_lt[i]
                    // delta_poc_msb_present_flag[i] u(1)
                    entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->delta_poc_msb_present_flag[i], 1);
                    if (sliceHeaderParams.p_slice_header_param->delta_poc_msb_present_flag[i])
                    {
                        // delta_poc_msb_cycle_lt[i]
                        entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->delta_poc_msb_cycle_lt[i]);
                    }
                }
            }

            // if (sps_temporal_mvp_enabled_flag)
            //    slice_temporal_mvp_enabled_flag                u(1)
            if (spsParams.sps_temporal_mvp_enabled_flag)
            {
                entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->slice_temporal_mvp_enabled_flag ? 1 : 0, 1);
            }
        }

        // SPS: sample_adaptive_offset_enabled_flag

        if (saoEnabled)
        {
            // slice: slice_sao_luma_flag, slice_sao_chroma_flag
            instructionIndex += EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

            //SAO Flag
            pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_SaoEnable;
            instructionIndex++;
        }

        // if( slice_type = = P | | slice_type = = B ) {
        if ((sliceHeaderParams.picture_type != MMLIB_ENC_HEVC_PICTURE_TYPE_IDR) && (sliceHeaderParams.picture_type != MMLIB_ENC_HEVC_PICTURE_TYPE_I))
        {
            // num_ref_idx_active_override_flag : 0
            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->num_ref_idx_active_override_flag, 1);

            /* if (num_ref_idx_active_override_flag) {
                num_ref_i dx_l0_active_minus1 ue(v)
                    if (slice_type = = B)
                        num_ref_idx_l1_active_minus1 ue(v)
            } */
            if (sliceHeaderParams.p_slice_header_param->num_ref_idx_active_override_flag)
            {
                entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_ref_idx_l0_active_minus1);
                if (isBSlice)
                {
                    entropyEncoder.CodeUe(sliceHeaderParams.p_slice_header_param->num_ref_idx_l1_active_minus1);
                }
            }

            //PPS: lists_modification_present_flag : 0
            //if (PPS::lists_modification_present_flag && NumPicTotalCurr > 1)
            if (ppsParams.lists_modification_present_flag && numPicTotalCurr > 1)
            {
                uint32 listEntryBits = CalculateCeilLog2(numPicTotalCurr);
                //*** ref_pic_lists_modification()
                // ref_pic_list_modification_flag_l0 u(1)
                entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->ref_pic_list_modification_flag_l0, 1);
                /* if (ref_pic_list_modification_flag_l0)
                    for (i = 0; i <= num_ref_idx_l0_active_minus1; i++)
                        list_entry_l0[i] */
                if (sliceHeaderParams.p_slice_header_param->ref_pic_list_modification_flag_l0)
                {
                    for (uint32 i = 0; i <= sliceHeaderParams.p_slice_header_param->num_ref_idx_l0_active_minus1; i++)
                    {
                        entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->reference_list0_modifications[i], listEntryBits);
                    }
                }
                if (isBSlice)
                {
                    entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->ref_pic_list_modification_flag_l1, 1);
                    if (sliceHeaderParams.p_slice_header_param->ref_pic_list_modification_flag_l1)
                    {
                        for (uint32 i = 0; i <= sliceHeaderParams.p_slice_header_param->num_ref_idx_l1_active_minus1; i++)
                        {
                            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->reference_list1_modifications[i], listEntryBits);
                        }
                    }
                }
                //*** end of ref_pic_lists_modification()
            }

            // if (slice_type = = B)
            if (isBSlice)
            {
                // mvd_l1_zero_flag u(1)
                entropyEncoder.CodeFixedBits(0, 1);
            }
            //if( cabac_init_present_flag )
            //{
            if (ppsParams.cabac_init_present_flag)
            {
                //cabac_init_flag
                entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->cabac_init_flag, 1);
            }
            //}

            //if( slice_temporal_mvp_enabled_flag ) {
            if (sliceHeaderParams.p_slice_header_param->slice_temporal_mvp_enabled_flag)
            {
                //  if( slice_type  = =  B )
                if (isBSlice)
                {
                    //    collocated_from_l0_flag    u(1)
                    entropyEncoder.CodeFixedBits(0, 1);
                }
                //  if( ( collocated_from_l0_flag  &&  num_ref_idx_l0_active_minus1 > 0 )  | |
                //      ( !collocated_from_l0_flag  &&  num_ref_idx_l1_active_minus1 > 0 ) )
                //    collocated_ref_idx
                //}
                const bool   overrideActive          = sliceHeaderParams.p_slice_header_param->num_ref_idx_active_override_flag;
                const uint32 numRefIdxL0ActiveMinus1 = overrideActive ? sliceHeaderParams.p_slice_header_param->num_ref_idx_l0_active_minus1
                                                                      : ppsParams.num_ref_idx_l0_default_active_minus1;
                const uint32 numRefIdxL1ActiveMinus1 = overrideActive ? sliceHeaderParams.p_slice_header_param->num_ref_idx_l1_active_minus1
                                                                      : ppsParams.num_ref_idx_l1_default_active_minus1;

                if ((isBSlice ? numRefIdxL1ActiveMinus1 : numRefIdxL0ActiveMinus1) > 0)
                {
                    entropyEncoder.CodeUe(0);
                }
            }

            //No B and 1 ref. No above.

            //no weighted prediction at this moment

            //five_minus_max_num_merge_cand. We hard code it.
            constexpr uint32 maxNumMergeCand = 5;
            entropyEncoder.CodeUe(5 - maxNumMergeCand);
        }


        instructionIndex += EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

        //slice_qp_delta
        pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_SliceQpDelta_Hevc;
        instructionIndex++;

        //if(p_PPS->pps_slice_chroma_qp_offsets_present_flag)
        //{
        //    // slice_cb_qp_offset
        //    main_se(pSM, p_SH->slice_cb_qp_offset);
        //    write_gen_header_buf(pSM, pSM->task_context.ue_code, pSM->task_context.ue_codelen);

        //    // slice_cb_qp_offset
        //    main_se(pSM, p_SH->slice_cr_qp_offset);
        //    write_gen_header_buf(pSM, pSM->task_context.ue_code, pSM->task_context.ue_codelen);
        //}
        if (ppsParams.pps_slice_chroma_qp_offsets_present_flag)
        {
            entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->cb_qp_offset);
            entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->cr_qp_offset);
        }

        /*if( deblocking_filter_override_flag ) {
            slice_deblocking_filter_disabled_flag u(1)
            if( !slice_deblocking_filter_disabled_flag ) {
                slice_beta_offset_div2 se(v)
                slice_tc_offset_div2 se(v)
            }
        }*/

        if (ppsParams.deblocking_filter_override_enabled_flag)
        {
            entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->deblocking_filter_disabled, 1);
            if (!sliceHeaderParams.p_slice_header_param->deblocking_filter_disabled)
            {
                entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->beta_offset_div2);
                entropyEncoder.CodeSe(sliceHeaderParams.p_slice_header_param->tc_offset_div2);
            }
        }

        /* if (pps_loop_filter_across_slices_enabled_flag && (slice_sao_luma_flag ||
                slice_sao_chroma_flag ||
                !slice_deblocking_filter_disabled_flag ))
               slice_loop_filter_across_slices_enabled_flag
        */
        if ((ppsParams.pps_loop_filter_across_slices_enabled_flag) &&
            (!sliceHeaderParams.p_slice_header_param->deblocking_filter_disabled || saoEnabled))
        {
            if (saoEnabled)
            {
                instructionIndex += EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

                //ACROSS SLICE Flag
                pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_LoopFilterAcrossSlices;
                instructionIndex++;
            }
            else
            {
                //slice_loop_filter_across_slices_enabled_flag
                entropyEncoder.CodeFixedBits(sliceHeaderParams.p_slice_header_param->loop_filter_across_slices_enabled, 1);
            }
        }
    }

    //tile not enabled

    //slice_segment_header_extension_present_flag  : 0 . No more.


    instructionIndex += EncodeSliceCopyInstruction(entropyEncoder, pSliceHeaderInfo->instructions[instructionIndex], bitsCopied);

    pSliceHeaderInfo->instructions[instructionIndex].sliceHeaderInstruction = SliceHeaderInstruction_End;

    return MMLIB_STATUS_OK;
}

void EncHevcHeaderEncoder::EncodeVps(
    const mmlib_enc_hevc_vps_param& vpsParams,
    uint8*                          pBuffer,
    uint32*                         pSize)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x4001, 16);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    //VPS: vps_video_parameter_set_id
    entropyEncoder.CodeFixedBits(vpsParams.vps_video_parameter_set_id, 4);

    //VPS: vps_reserved_three_2bits
    entropyEncoder.CodeFixedBits(0x3, 2);

    //VPS: vps_max_layers_minus1
    entropyEncoder.CodeFixedBits(0, 6);

    //VPS: vps_max_sub_layers_minus1
    entropyEncoder.CodeFixedBits(vpsParams.vps_max_sub_layers_minus1, 3);

    //VPS: vps_temporal_id_nesting_flag
    // Note that we always set this to 1 since our temporal reference pattern always enables up-switching.
    entropyEncoder.CodeFixedBits(vpsParams.vps_temporal_id_nesting_flag, 1);

    //VPS: vps_reserved_0xffff_16bits
    entropyEncoder.CodeFixedBits(0xffff, 16);

    //*** profile_tier_level( vps_max_sub_layers_minus1 ) ***
    EncodeProfileTierLevel(entropyEncoder,
                           true,
                           vpsParams.tier == MMLIB_ENC_HEVC_TIER_HIGH,
                           vpsParams.profile,
                           vpsParams.level,
                           vpsParams.vps_max_sub_layers_minus1);

    //vps_sub_layer_ordering_info_present_flag
    entropyEncoder.CodeFixedBits(vpsParams.vps_sub_layer_ordering_info_present_flag, 1);

    //i = p_SPS->sps_sub_layer_ordering_info_present_flag ? 0 : p_SPS->sps_max_sub_layers_minus1;
    uint32 i = vpsParams.vps_sub_layer_ordering_info_present_flag ? 0 : vpsParams.vps_max_sub_layers_minus1;
    //for(i; i <= p_SPS->sps_max_sub_layers_minus1; i++)
    for (; i<= vpsParams.vps_max_sub_layers_minus1;i++)
    {
        //vps_max_dec_pic_buffering_minus1[ i ]
        entropyEncoder.CodeUe(vpsParams.vps_max_dec_pic_buffering_minus1[i]);

        //vps_max_num_reorder_pics[ i ]
        entropyEncoder.CodeUe(vpsParams.vps_max_num_reorder_pics[i]);

        //vps_max_latency_increase_plus1[ i ]
        entropyEncoder.CodeUe(vpsParams.vps_max_latency_increase_plus1[i]);
    }

    // vps_max_layer_id
    entropyEncoder.CodeFixedBits(0x0, 6);

    // vps_num_layer_sets_minus1
    entropyEncoder.CodeUe(0x0);

    //vps_timing_info_present_flag
    entropyEncoder.CodeFixedBits(vpsParams.vps_timing_info_present_flag, 1);
    //if( vps_timing_info_present_flag )
    if (vpsParams.vps_timing_info_present_flag)
    {
        // vps_num_units_in_tick u(32)
        entropyEncoder.CodeFixedBits(vpsParams.vps_num_units_in_tick, 32);
        // vps_time_scale u(32)
        entropyEncoder.CodeFixedBits(vpsParams.vps_time_scale, 32);
        //vps_poc_proportional_to_timing_flag  u(1)
        entropyEncoder.CodeFixedBits(vpsParams.vps_poc_proportional_to_timing_flag, 1);
        //if (vps_poc_proportional_to_timing_flag)
        if (vpsParams.vps_poc_proportional_to_timing_flag)
        {
            //  vps_numticks_poc_diff_one_minus1 ue
            entropyEncoder.CodeUe(vpsParams.vps_num_ticks_poc_diff_one_minus1);
        }
        // vps_num_hrd_parameters ue(v) — mandatory per spec whenever vps_timing_info_present_flag
        if (vpsParams.p_hrd_param != nullptr)
        {
            entropyEncoder.CodeUe(1);
            //for (i = 0; i < vps_num_hrd_parameters; i++)
            // hrd_layer_set_idx[i] ue(v)
            entropyEncoder.CodeUe(0);
            //if (i > 0)
            //    cprms_present_flag[i] u(1)

            // hrd_parameters( cprms_present_flag[ i ], vps_max_sub_layers_minus1 )
            EncodeHrdParams(entropyEncoder, *vpsParams.p_hrd_param, true, vpsParams.vps_max_sub_layers_minus1);
        }
        else
        {
            entropyEncoder.CodeUe(0);
        }
    }

    //vps_extension_flag
    entropyEncoder.CodeFixedBits(0x0, 1);

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;
}

void EncHevcHeaderEncoder::EncodeSps(
    const mmlib_enc_hevc_sps_param& spsParams,
    const mmlib_enc_hevc_vui_param* pVuiParams,
    bool                            ppsDeblockingFilterDisabledFlag,
    uint8*                          pBuffer,
    uint32*                         pSize)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    //Start Code: 0x00000001; forbiden zero bit (1 bit) 0x0, nal unit type (6 bit):33 (sps), nul_layer_id (6 bit): 0; nul_temporal_id_plus1 (3 bit): 1;
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x4201, 16);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);

    //SPS: sps_video_parameter_set_id
    entropyEncoder.CodeFixedBits(spsParams.sps_video_parameter_set_id, 4);

    //SPS: sps_max_sub_layers_minus1 (3 bit)
    entropyEncoder.CodeFixedBits(spsParams.sps_max_sub_layers_minus1, 3);

    //SPS: sps_temporal_id_nesting_flag (1 bit)
    entropyEncoder.CodeFixedBits(spsParams.sps_temporal_id_nesting_flag, 1);


    EncodeProfileTierLevel(entropyEncoder,
                           true,
                           spsParams.tier == MMLIB_ENC_HEVC_TIER_HIGH,
                           spsParams.profile,
                           spsParams.level,
                           spsParams.sps_max_sub_layers_minus1);

    // sps_seq_parameter_set_id
    entropyEncoder.CodeUe(spsParams.sps_seq_parameter_set_id);

    // chroma_format_idc: 1 (4:2:0)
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
        // separate_colour_plane_flag(0)
        entropyEncoder.CodeFixedBits(0, 1);
    }
    // pic_width_in_luma_samples
    entropyEncoder.CodeUe(spsParams.pic_width_in_luma_samples);

    // pic_height_in_luma_samples
    entropyEncoder.CodeUe(spsParams.pic_height_in_luma_samples);

    uint32 conformance_window_flag =
        (spsParams.conf_win_top_offset > 0) ||
        (spsParams.conf_win_bottom_offset > 0) ||
        (spsParams.conf_win_left_offset > 0) ||
        (spsParams.conf_win_right_offset > 0) ? 1 : 0;

    // conformance_window_flag
    entropyEncoder.CodeFixedBits(conformance_window_flag, 1);

    if (conformance_window_flag == 1)
    {
        //conf_win_left_offset
        entropyEncoder.CodeUe(spsParams.conf_win_left_offset);

        //conf_win_right_offset
        entropyEncoder.CodeUe(spsParams.conf_win_right_offset);

        //conf_win_top_offset
        entropyEncoder.CodeUe(spsParams.conf_win_top_offset);

        //conf_win_bottom_offset
        entropyEncoder.CodeUe(spsParams.conf_win_bottom_offset);
    }

    //bit_depth_luma_minus8
    entropyEncoder.CodeUe(spsParams.bit_depth - 8);

    //bit_depth_chroma_minus8
    entropyEncoder.CodeUe(spsParams.bit_depth - 8);

    //log2_max_pic_order_cnt_lsb_minus4
    entropyEncoder.CodeUe(spsParams.log2_max_pic_order_cnt_lsb_minus4);

    //sps_sub_layer_ordering_info_present_flag: 0
    entropyEncoder.CodeFixedBits(spsParams.sps_sub_layer_ordering_info_present_flag, 1);

    /*  for( i = ( sps_sub_layer_ordering_info_present_flag ? 0 : sps_max_sub_layers_minus1 );
    i  <=  sps_max_sub_layers_minus1; i++ ) {
    */
    uint32 i = spsParams.sps_sub_layer_ordering_info_present_flag ? 0 : spsParams.sps_max_sub_layers_minus1;
    for(;i <= spsParams.sps_max_sub_layers_minus1; i++)
    {
        //sps_max_dec_pic_buffering_minus1[ i ]
        entropyEncoder.CodeUe(spsParams.sps_max_dec_pic_buffering_minus1[i]);

        //sps_max_num_reorder_pics[ i ]
        entropyEncoder.CodeUe(spsParams.sps_max_num_reorder_pics[i]);

        //sps_max_latency_increase_plus1[ i ]
        entropyEncoder.CodeUe(spsParams.sps_max_latency_increase_plus1[i]);
    }

    // log2_min_luma_coding_block_size_minus3
    entropyEncoder.CodeUe(spsParams.log2_min_luma_coding_block_size_minus3);

    // log2_diff_max_min_luma_coding_block_size ;
    entropyEncoder.CodeUe(spsParams.log2_diff_max_min_luma_coding_block_size);

    // log2_min_transform_block_size_minus2 //In Current HEVC encoder, min tranform size is always as follows (different from GL):
    entropyEncoder.CodeUe(spsParams.log2_min_luma_coding_block_size_minus3);

    // log2_diff_max_min_transform_block_size //In Current HEVC Encoder, max transform size is always 32, the same as cu because current max CU size
    //is always 64.
    entropyEncoder.CodeUe(spsParams.log2_diff_max_min_luma_coding_block_size);

    // max_transform_hierarchy_depth_inter
    entropyEncoder.CodeUe(spsParams.max_transform_hierarchy_depth_intra);

    // max_transform_hierarchy_depth_intra
    entropyEncoder.CodeUe(spsParams.max_transform_hierarchy_depth_inter);

    //scaling_list_enabled_flag : 0
    /*
    if( scaling_list_enabled_flag ) {
    sps_scaling_list_data_present_flag
    if( sps_scaling_list_data_present_flag )
    scaling_list_data( )
    }
    */
    //Not get Scaling list at this moment.
    entropyEncoder.CodeFixedBits(0x0, 1);

    //amp_enabled_flag
    entropyEncoder.CodeFixedBits(spsParams.amp_enabled_flag, 1);

    //sample_adaptive_offset_enabled_flag
    entropyEncoder.CodeFixedBits(spsParams.sample_adaptive_offset_enabled_flag, 1);

    //pcm_enabled_flag
    entropyEncoder.CodeFixedBits(spsParams.pcm_enabled_flag, 1);

    if (spsParams.pcm_enabled_flag)
    {
        // pcm_sample_bit_depth_luma_minus1
        entropyEncoder.CodeFixedBits(spsParams.bit_depth - 1, 4);

        // pcm_sample_bit_depth_chroma_minus1
        entropyEncoder.CodeFixedBits(spsParams.bit_depth - 1, 4);

        // log2_min_pcm_luma_coding_block_size_minus3
        entropyEncoder.CodeUe(((spsParams.log2_diff_max_min_luma_coding_block_size + spsParams.log2_min_luma_coding_block_size_minus3) < 2 ? (spsParams.log2_diff_max_min_luma_coding_block_size + spsParams.log2_min_luma_coding_block_size_minus3) : 2));

        // log2_diff_max_min_pcm_luma_coding_block_size
        entropyEncoder.CodeUe(0);

        // pcm_loop_filter_disabled_flag
        entropyEncoder.CodeFixedBits((spsParams.sample_adaptive_offset_enabled_flag == false) && ppsDeblockingFilterDisabledFlag, 1);
    }

    // num_short_term_ref_pic_sets
    entropyEncoder.CodeUe(spsParams.num_short_term_ref_pic_sets);

    for (uint32 indexRps = 0; indexRps < spsParams.num_short_term_ref_pic_sets; indexRps++)
    {
        // st_ref_pic_set( stRpsIdx )
        EncodeShortTermRps(entropyEncoder, spsParams.short_term_ref_pic_set[indexRps], indexRps, spsParams.num_short_term_ref_pic_sets);
    }

    entropyEncoder.CodeFixedBits(spsParams.long_term_ref_pics_present_flag,  1);
    if (spsParams.long_term_ref_pics_present_flag)
    {
        // num_long_term_ref_pics_sps
        entropyEncoder.CodeUe(spsParams.num_long_term_ref_pics_sps);
        //for (i = 0; i < num_long_term_ref_pics_sps; i++) {
        for (i = 0; i < spsParams.num_long_term_ref_pics_sps; i++)
        {
            //    lt_ref_pic_poc_lsb_sps[i]                 (v)
            entropyEncoder.CodeUe(spsParams.lt_ref_pic_poc_lsb_sps[i]);
            // used_by_curr_pic_lt_sps_flag[i] u(1)
            entropyEncoder.CodeFixedBits(spsParams.used_by_curr_pic_lt_sps_flag[i], 1);
            //}
        }
    }

    //sps_temporal_mvp_enabled_flag
    entropyEncoder.CodeFixedBits(spsParams.sps_temporal_mvp_enabled_flag ? 1 : 0, 1);

    //strong_intra_smoothing_enabled_flag
    //NVE always applies strong intra smoothing, so the SPS must advertise it as
    //enabled regardless of what the caller requested. Coding the caller's value here would leave
    //the bitstream describing something other than what the HW actually encoded.
    entropyEncoder.CodeFixedBits(1, 1);

    // vui_parameters_present_flag
    entropyEncoder.CodeFixedBits(pVuiParams != nullptr, 1);
    if (pVuiParams != nullptr)
    {
        // aspect_ratio_info_present_flag u(1)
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

            // colour_description_present_flag u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->color_description_present_flag, 1);
            if (pVuiParams->color_description_present_flag)
            {
                // colour_primaries u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->color_primaries, 8);

                // transfer_characteristics 0 u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->transfer_characteristics, 8);

                // matrix_coefficients 0 u(8)
                entropyEncoder.CodeFixedBits(pVuiParams->matrix_coefficients, 8);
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

        // neutral_chroma_indication_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->neutral_chroma_indication_flag, 1);

        // field_seq_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->field_seq_flag, 1);

        // frame_field_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->frame_field_info_present_flag, 1);

        // default_display_window_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->default_display_window_flag, 1);
        if (pVuiParams->default_display_window_flag)
        {
            // def_disp_win_left_offset ue(v)
            entropyEncoder.CodeUe(pVuiParams->def_disp_win_left_offset);

            // def_disp_win_right_offset ue(v)
            entropyEncoder.CodeUe(pVuiParams->def_disp_win_right_offset);

            // def_disp_win_top_offset ue(v)
            entropyEncoder.CodeUe(pVuiParams->def_disp_win_top_offset);

            // def_disp_win_bottom_offset ue(v)
            entropyEncoder.CodeUe(pVuiParams->def_disp_win_bottom_offset);
        }

        // vui_timing_info_present_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->vui_timing_info_present_flag, 1);
        if (pVuiParams->vui_timing_info_present_flag)
        {
            // vui_num_units_in_tick u(32)
            entropyEncoder.CodeFixedBits(pVuiParams->vui_num_units_in_tick, 32);

            // vui_time_scale u(32)
            entropyEncoder.CodeFixedBits(pVuiParams->vui_time_scale, 32);

            // vui_poc_proportional_to_timing_flag u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->vui_poc_proportional_to_timing_flag, 1);

            if (pVuiParams->vui_poc_proportional_to_timing_flag)
            {
                // vui_num_ticks_poc_diff_one_minus1 ue(v)
                entropyEncoder.CodeUe(pVuiParams->vui_num_ticks_poc_diff_one_minus1);
            }

            // vui_hrd_parameters_present_flag u(1)
            entropyEncoder.CodeFixedBits(pVuiParams->p_hrd_param != nullptr, 1);
            if (pVuiParams->p_hrd_param != nullptr)
            {
                EncodeHrdParams(entropyEncoder, *pVuiParams->p_hrd_param, true, spsParams.sps_max_sub_layers_minus1);
            }
        }

        // bitstream_restriction_flag u(1)
        entropyEncoder.CodeFixedBits(pVuiParams->bitstream_restriction_flag, 1);
        if (pVuiParams->bitstream_restriction_flag)
        {
            /*
                tiles_fixed_structure_flag u(1)
                motion_vectors_over_pic_boundaries_flag u(1)
                restricted_ref_pic_lists_flag u(1)
                min_spatial_segmentation_idc ue(v)
                max_bytes_per_pic_denom ue(v)
                max_bits_per_min_cu_denom ue(v)
                log2_max_mv_length_horizontal ue(v)
                log2_max_mv_length_vertical ue(v)
            */
            entropyEncoder.CodeFixedBits(pVuiParams->tiles_fixed_structure_flag, 1);
            entropyEncoder.CodeFixedBits(pVuiParams->motion_vectors_over_pic_boundaries_flag, 1);
            entropyEncoder.CodeFixedBits(pVuiParams->restricted_ref_pic_lists_flag, 1);
            entropyEncoder.CodeUe(pVuiParams->min_spatial_segmentation_idc);
            entropyEncoder.CodeUe(pVuiParams->max_bytes_per_pic_denom);
            entropyEncoder.CodeUe(pVuiParams->max_bits_per_min_cu_denom);
            entropyEncoder.CodeUe(pVuiParams->log2_max_mv_length_horizontal);
            entropyEncoder.CodeUe(pVuiParams->log2_max_mv_length_vertical);
        }
    }

    /*
    sps_extension_flag : 0   //only for future use of h.265 spec
    if( sps_extension_flag )
    while( more_rbsp_data( ) )
    sps_extension_data_flag
    */
    entropyEncoder.CodeFixedBits(0, 1);

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;
}

void EncHevcHeaderEncoder::EncodePps(
    const mmlib_enc_hevc_pps_param& ppsParams,
    uint8*                          pBuffer,
    uint32*                         pSize)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //Start Code and Nal Unit Header
    //Start Code: 0x00000001; forbiden zero bit (1 bit) 0x0, nal unit type (6 bit):33 (sps), nul_layer_id (6 bit): 0; nul_temporal_id_plus1 (3 bit): 1;
    entropyEncoder.CodeFixedBits(0x00000001, 32);
    entropyEncoder.CodeFixedBits(0x4401, 16);

    //Emulation Prevent three byte setting back
    entropyEncoder.ByteAlign();
    entropyEncoder.SetEmulationPrevention(true);


    //PPS: pps_pic_parameter_set_id
    entropyEncoder.CodeUe(ppsParams.pps_pic_parameter_set_id);

    //PPS: pps_seq_parameter_set_id
    entropyEncoder.CodeUe(ppsParams.pps_seq_parameter_set_id);

    //PPS: dependent_slice_segments_enabled_flag
    entropyEncoder.CodeFixedBits(ppsParams.dependent_slice_segments_enabled_flag, 1);

    //PPS: output_flag_present_flag: u(1)
    entropyEncoder.CodeFixedBits(ppsParams.output_flag_present_flag, 1);
    //PPS:  num_extra_slice_header_bits: u(3)
    entropyEncoder.CodeFixedBits(ppsParams.num_extra_slice_header_bits, 3);

    //PPS: sign_data_hiding_enabled_flag u(1)
    entropyEncoder.CodeFixedBits(0, 1);

    //PPS: cabac_init_present_flag
    entropyEncoder.CodeFixedBits(ppsParams.cabac_init_present_flag, 1);

    //PPS: num_ref_idx_l0_default_active_minus1
    entropyEncoder.CodeUe(ppsParams.num_ref_idx_l0_default_active_minus1);

    //PPS: num_ref_idx_l1_default_active_minus1
    entropyEncoder.CodeUe(ppsParams.num_ref_idx_l1_default_active_minus1);

    //PPS: init_qp_minus26
    entropyEncoder.CodeSe(0);

    //PPS: constrained_intra_pred_flag
    entropyEncoder.CodeFixedBits(ppsParams.constrained_intra_pred_flag, 1);

    //PPS: transform_skip_enabled_flag
    entropyEncoder.CodeFixedBits(ppsParams.transform_skip_enabled_flag, 1);

    //PPS: cu_qp_delta_enabled_flag: 1
    entropyEncoder.CodeFixedBits(ppsParams.cu_qp_delta_enabled_flag, 1);

    //if(p_PPS->cu_qp_delta_enabled_flag)
    //{
    if (ppsParams.cu_qp_delta_enabled_flag)
    {
        //    //PPS: diff_cu_qp_delta_depth
        entropyEncoder.CodeUe(ppsParams.diff_cu_qp_delta_depth);
    }

    //PPS: pps_cb_qp_offset
    entropyEncoder.CodeSe(ppsParams.pps_cb_qp_offset);

    //PPS: pps_cr_qp_offset
    entropyEncoder.CodeSe(ppsParams.pps_cr_qp_offset);

    //PPS: pps_slice_chroma_qp_offsets_present_flag
    entropyEncoder.CodeFixedBits(ppsParams.pps_slice_chroma_qp_offsets_present_flag, 1);

    //PPS: weighted_pred_flag :0
    //PPS: weighted_bipred_flag :0
    entropyEncoder.CodeFixedBits(0, 2);

    //PPS: transquant_bypass_enabled_flag
    entropyEncoder.CodeFixedBits(ppsParams.transquant_bypass_enabled_flag, 1);

    //PPS: tiles_enabled_flag :0   //not support
    entropyEncoder.CodeFixedBits(0, 1);

    //PPS: entropy_coding_sync_enabled_flag : 0  at this moment
    entropyEncoder.CodeFixedBits(0, 1);

    //PPS: pps_loop_filter_across_slices_enabled_flag
    entropyEncoder.CodeFixedBits(ppsParams.pps_loop_filter_across_slices_enabled_flag, 1);

    //PPS: deblocking_filter_control_present_flag: 1 //make it as 1 to decided enable/disable deblocking in picture level
    entropyEncoder.CodeFixedBits(ppsParams.deblocking_filter_control_present_flag, 1);

    if (ppsParams.deblocking_filter_control_present_flag)
    {
        //PPS: deblocking_filter_override_enabled_flag : 0 //no slice control deblocking logic in slice header
        entropyEncoder.CodeFixedBits(ppsParams.deblocking_filter_override_enabled_flag, 1);

        //PPS: pps_deblocking_filter_disabled_flag
        entropyEncoder.CodeFixedBits(ppsParams.pps_deblocking_filter_disabled_flag, 1);

        if (!ppsParams.pps_deblocking_filter_disabled_flag)
        {
            //PPS: pps_beta_offset_div2
            entropyEncoder.CodeSe(ppsParams.pps_beta_offset_div2);

            //PPS: pps_tc_offset_div2
            entropyEncoder.CodeSe(ppsParams.pps_tc_offset_div2);
        }
    }
    //PPS: pps_scaling_list_data_present_flag: 0   Not support at this moment, refere AVC for final decision
    entropyEncoder.CodeFixedBits(0, 1);

    //PPS: lists_modification_present_flag : 0
    entropyEncoder.CodeFixedBits(ppsParams.lists_modification_present_flag, 1);

    //PPS: log2_parallel_merge_level_minus2
    entropyEncoder.CodeUe(ppsParams.log2_parallel_merge_level_minus2);

    //PPS: slice_segment_header_extension_present_flag :0
    //PPS: pps_extension_flag : 0
    entropyEncoder.CodeFixedBits(0, 2);

    // RBSP trailing bits
    entropyEncoder.CodeFixedBits(0x1, 1);   // rbsp_stop_one_bit
    entropyEncoder.ByteAlign();             // byte align

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;
}

// H.265 7.3.3 Profile, tier and level syntax
// profile_tier_level(profilePresentFlag, maxNumSubLayersMinus1)
void EncHevcHeaderEncoder::EncodeProfileTierLevel(
    EncEntropyEncoder&     entropyEncoder,
    bool                   profilePresentFlag,
    bool                   generalTierFlag,
    mmlib_enc_hevc_profile profileIdc,
    mmlib_enc_hevc_level   levelIdc,
    uint32                 maxNumSubLayersMinus1
)
{
    if (profilePresentFlag)
    {
        //    general_profile_space                             u(2): 0
        entropyEncoder.CodeFixedBits(0x0, 2);

        //    general_tier_flag                                 u(1):
        entropyEncoder.CodeFixedBits(generalTierFlag, 1);


        switch (profileIdc)
        {
        case MMLIB_ENC_HEVC_PROFILE_MAIN:
            //    general_profile_idc	u(5) : MAIN_PROFILE
            entropyEncoder.CodeFixedBits(0x1, 5);

            //    for( j = 0; j < 32; j++ )
            //        general_profile_compatibility_flag[ j ]   u(1)
            //    general_profile_compatibility_flag[ 1 ] = 1
            entropyEncoder.CodeFixedBits(0x40000000, 32);

            //general_progressive_source_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_interlaced_source_flag
            entropyEncoder.CodeFixedBits(0, 1);

            //general_non_packed_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_frame_only_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_reserved_zero_43bits
            //general_inbld_flag
            entropyEncoder.CodeFixedBits(0x00000000, 32);
            entropyEncoder.CodeFixedBits(0x0, 12);

            break;

        case MMLIB_ENC_HEVC_PROFILE_MAIN_10:

            //    general_profile_idc   u(5) : MAIN_PROFILE 10
            entropyEncoder.CodeFixedBits(0x2, 5);
            //    for( j = 0; j < 32; j++ )
            //        general_profile_compatibility_flag[ j ]   u(1)
            //    general_profile_compatibility_flag [2] = 1
            entropyEncoder.CodeFixedBits(0x20000000, 32);



            //general_progressive_source_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_interlaced_source_flag
            entropyEncoder.CodeFixedBits(0, 1);

            //general_non_packed_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_frame_only_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_reserved_zero_43bits
            //general_inbld_flag
            entropyEncoder.CodeFixedBits(0x00000000, 32);
            entropyEncoder.CodeFixedBits(0x0, 12);

            break;

        case MMLIB_ENC_HEVC_PROFILE_MAIN_444:
            //    general_profile_idc   u(5) : Format range extension profiles
            entropyEncoder.CodeFixedBits(0x4, 5);
            //    for( j = 0; j < 32; j++ )
            //        general_profile_compatibility_flag[ j ]   u(1)
            //    general_profile_compatibility_flag[ 4 ] = 1
            entropyEncoder.CodeFixedBits(0x08000000, 32);

            //general_progressive_source_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_interlaced_source_flag
            entropyEncoder.CodeFixedBits(0, 1);

            //general_non_packed_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_frame_only_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_max_12bit_constraint_flag         u(1)
            //general_max_10bit_constraint_flag         u(1)
            //general_max_8bit_constraint_flag          u(1)
            entropyEncoder.CodeFixedBits(0x7, 3);

            //general_max_422chroma_constraint_flag     u(1)
            //general_max_420chroma_constraint_flag     u(1)
            //general_max_monochrome_constraint_flag    u(1)
            //general_intra_constraint_flag             u(1)
            //general_one_picture_only_constraint_flag  u(1)
            entropyEncoder.CodeFixedBits(0x0, 5);

            //general_lower_bit_rate_constraint_flag    u(1)
            entropyEncoder.CodeFixedBits(0x1, 1);

            //general_reserved_zero_34bits
            //general_inbld_flag
            entropyEncoder.CodeFixedBits(0x0, 32);
            entropyEncoder.CodeFixedBits(0x0, 3);

            break;

        case MMLIB_ENC_HEVC_PROFILE_MAIN_444_10:
            //    general_profile_idc   u(5) : Format range extension profiles
            entropyEncoder.CodeFixedBits(0x4, 5);
            //    for( j = 0; j < 32; j++ )
            //        general_profile_compatibility_flag[ j ]   u(1)
            //    general_profile_compatibility_flag[ 4 ] = 1
            entropyEncoder.CodeFixedBits(0x08000000, 32);

            //general_progressive_source_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_interlaced_source_flag
            entropyEncoder.CodeFixedBits(0, 1);

            //general_non_packed_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_frame_only_constraint_flag
            entropyEncoder.CodeFixedBits(1, 1);

            //general_max_12bit_constraint_flag         u(1)
            //general_max_10bit_constraint_flag         u(1)
            entropyEncoder.CodeFixedBits(0x3, 2);

            //general_max_8bit_constraint_flag          u(1)
            //general_max_422chroma_constraint_flag     u(1)
            //general_max_420chroma_constraint_flag     u(1)
            //general_max_monochrome_constraint_flag    u(1)
            //general_intra_constraint_flag             u(1)
            //general_one_picture_only_constraint_flag  u(1)
            entropyEncoder.CodeFixedBits(0x0, 6);

            //general_lower_bit_rate_constraint_flag    u(1)
            entropyEncoder.CodeFixedBits(0x1, 1);

            //general_reserved_zero_34bits
            //general_inbld_flag
            entropyEncoder.CodeFixedBits(0x0, 32);
            entropyEncoder.CodeFixedBits(0x0, 3);

            break;
        default:
            ASSERT_MESSAGE(false, L"Unsupported profile");
            break;
        }
    }  // if (profilePresentFlag)

    //general_level_idc
    entropyEncoder.CodeFixedBits(levelIdc, 8);

    for (uint32 i = 0; i < maxNumSubLayersMinus1; i++)
    {
        //sub_layer_profile_present_flag[i] , sub_layer_level_present_flag[i]
        entropyEncoder.CodeFixedBits(0x0, 2);
    }

    if (maxNumSubLayersMinus1 > 0)
    {
        for (uint32 i = maxNumSubLayersMinus1; i < 8; i++)
        {
            //reserved_zero_2bits[i]
            entropyEncoder.CodeFixedBits(0x0, 2);
        }
    }
}

// 7.3.7 Short-term reference picture set syntax
// st_ref_pic_set(stRpsIdx)
uint32 EncHevcHeaderEncoder::EncodeShortTermRps(
    EncEntropyEncoder&                           entropyEncoder,
    const mmlib_enc_hevc_short_term_ref_pic_set& stRefPicSet,
    uint32                                       indexRps,
    uint32                                       numShortTermRefPicSets
)
{
    uint32 numPicTotalCurr = 0;
    //if(stRpsIdx != 0)
    if (indexRps != 0)
    {
        //  inter_ref_pic_set_prediction_flag
        entropyEncoder.CodeFixedBits(stRefPicSet.inter_ref_pic_set_prediction_flag, 1);
    }

    if (stRefPicSet.inter_ref_pic_set_prediction_flag) // stRefPicSet.inter_ref_pic_set_prediction_flag)
    {
        //if (stRpsIdx = = num_short_term_ref_pic_sets)
        //    delta_idx_minus1
        if (indexRps == numShortTermRefPicSets)
        {
            entropyEncoder.CodeUe(stRefPicSet.delta_idx_minus1);
        }
        // delta_rps_sign u(1)
        entropyEncoder.CodeFixedBits(stRefPicSet.delta_rps_sign, 1);
        //abs_delta_rps_minus1 ue(v)
        entropyEncoder.CodeUe(stRefPicSet.abs_delta_rps_minus1);

        // for( j = 0; j <= NumDeltaPocs[ RefRpsIdx ]; j++ ) {
        // NumDeltaPocs[ stRpsIdx ] = NumNegativePics[ stRpsIdx ] + NumPositivePics[ stRpsIdx ]
        uint32 numDeltaPocs = stRefPicSet.num_negative_pics + stRefPicSet.num_positive_pics;
        for (uint32 i = 0; i < numDeltaPocs; i++)
        {
            // used_by_curr_pic_flag[j] u(1)
            entropyEncoder.CodeFixedBits(stRefPicSet.used_by_curr_pic_flag[i], 1);
            // if (!used_by_curr_pic_flag[j])
            if (!stRefPicSet.used_by_curr_pic_flag[i])
                //    use_delta_flag[j] u(1)
            {
                entropyEncoder.CodeFixedBits(stRefPicSet.use_delta_flag[i],1);
            }
        }
    }
    else
    {
        //num_negative_pics
        entropyEncoder.CodeUe(stRefPicSet.num_negative_pics);

        //num_positive_pics
        entropyEncoder.CodeUe(stRefPicSet.num_positive_pics);

        // for( i = 0; i < num_negative_pics; i++ ) {
        for (uint32 indexEntry = 0; indexEntry < stRefPicSet.num_negative_pics; indexEntry++)
        {
            //delta_poc_s0_minus1[ i ]
            entropyEncoder.CodeUe(stRefPicSet.delta_poc_s0_minus1[indexEntry]);

            //used_by_curr_pic_s0_flag[ i ]
            entropyEncoder.CodeFixedBits(stRefPicSet.used_by_curr_pic_s0_flag[indexEntry], 1);
            if (stRefPicSet.used_by_curr_pic_s0_flag[indexEntry])
            {
                numPicTotalCurr++;
            }
        }

        //for (i = 0; i < num_positive_pics; i++) {
        for (uint32 indexEntry = 0; indexEntry < stRefPicSet.num_positive_pics; indexEntry++)
        {
            //delta_poc_s1_minus1[ i ]
            entropyEncoder.CodeUe(stRefPicSet.delta_poc_s1_minus1[indexEntry]);

            //used_by_curr_pic_s1_flag[ i ]
            entropyEncoder.CodeFixedBits(stRefPicSet.used_by_curr_pic_s1_flag[indexEntry], 1);
            if (stRefPicSet.used_by_curr_pic_s1_flag[indexEntry])
            {
                numPicTotalCurr++;
            }
        }
    }
    return numPicTotalCurr;
}

// H.265 E.2.2 hrd_parameters( commonInfPresentFlag, maxNumSubLayersMinus1 )
void EncHevcHeaderEncoder::EncodeHrdParams(
    EncEntropyEncoder&              entropyEncoder,
    const mmlib_enc_hevc_hrd_param& hrdParams,
    bool                            commonInfPresentFlag,
    uint32                          maxSubLayersMinus1
)
{
    if (commonInfPresentFlag)
    {
        //nal_hrd_parameters_present_flag      u(1)
        entropyEncoder.CodeFixedBits(hrdParams.nal_hrd_parameters_present_flag, 1);
        //vcl_hrd_parameters_present_flag      u(1)
        entropyEncoder.CodeFixedBits(hrdParams.vcl_hrd_parameters_present_flag, 1);
        // if (nal_hrd_parameters_present_flag | | vcl_hrd_parameters_present_flag) {
        if (hrdParams.nal_hrd_parameters_present_flag || hrdParams.vcl_hrd_parameters_present_flag)
        {
            // sub_pic_hrd_params_present_flag u(1)
            entropyEncoder.CodeFixedBits(hrdParams.sub_pic_hrd_params_present_flag, 1);
            //if (sub_pic_hrd_params_present_flag) {
            if (hrdParams.sub_pic_hrd_params_present_flag)
            {
                // tick_divisor_minus2  u(8)
                entropyEncoder.CodeFixedBits(hrdParams.tick_divisor_minus2, 8);
                // du_cpb_removal_delay_increment_length_minus1 u(5)
                entropyEncoder.CodeFixedBits(hrdParams.du_cpbremoval_delay_increment_length_minus1, 5);
                // sub_pic_cpb_params_in_pic_timing_sei_flag u(1)
                entropyEncoder.CodeFixedBits(hrdParams.sub_pic_cpb_params_in_pic_timing_sei_flag, 1);
                // dpb_output_delay_du_length_minus1 u(5)
                entropyEncoder.CodeFixedBits(hrdParams.dpb_output_delay_du_length_minus1, 5);
            }
            // bit_rate_scale u(4)
            entropyEncoder.CodeFixedBits(hrdParams.bit_rate_scale, 4);
            // cpb_size_scale u(4)
            entropyEncoder.CodeFixedBits(hrdParams.cpb_size_scale, 4);
            //if (sub_pic_hrd_params_present_flag) {
            if (hrdParams.sub_pic_hrd_params_present_flag)
            {
                // cpb_size_du_scale u(4)
                entropyEncoder.CodeFixedBits(hrdParams.cpb_size_du_scale, 4);
            }
            // initial_cpb_removal_delay_length_minus1 u(5)
            entropyEncoder.CodeFixedBits(hrdParams.initial_cpb_removal_delay_length_minus1, 5);
            // au_cpb_removal_delay_length_minus1 u(5)
            entropyEncoder.CodeFixedBits(hrdParams.au_cpb_removal_delay_length_minus1, 5);
            // dpb_output_delay_length_minus1 u(5)
            entropyEncoder.CodeFixedBits(hrdParams.dpb_output_delay_length_minus1, 5);
        }  // if (hrdParams.nal_hrd_parameters_present_flag || hrdParams.vcl_hrd_parameters_present_flag)
    } // if (commonInfPresentFlag)
    // for( i = 0; i <= maxNumSubLayersMinus1; i++ ) {
    for (uint32 i = 0; i <= maxSubLayersMinus1; i++)
    {
        // fixed_pic_rate_general_flag[i] u(1)
        entropyEncoder.CodeFixedBits(hrdParams.fixed_pic_rate_general_flag[i], 1);
        // When fixed_pic_rate_general_flag=1, fixed_pic_rate_within_cvs is inferred as 1 (H.265 spec E.3.3)
        bool fixedPicRateWithinCvs = static_cast<bool>(hrdParams.fixed_pic_rate_general_flag[i]);
        //if (!fixed_pic_rate_general_flag[i])
        if (!hrdParams.fixed_pic_rate_general_flag[i])
        {
            // fixed_pic_rate_within_cvs_flag[i] u(1)
            entropyEncoder.CodeFixedBits(hrdParams.fixed_pic_rate_within_cvs_flag[i], 1);
            fixedPicRateWithinCvs = static_cast<bool>(hrdParams.fixed_pic_rate_within_cvs_flag[i]);
        }
        //if (fixed_pic_rate_within_cvs_flag[i])
        //    elemental_duration_in_tc_minus1[i] ue(v)
        // else
        if (fixedPicRateWithinCvs)
        {
            entropyEncoder.CodeUe(hrdParams.elemental_duration_in_tc_minus1[i]);
        }
        else
        {
            // low_delay_hrd_flag[i] u(1)
            entropyEncoder.CodeFixedBits(hrdParams.low_delay_hrd_flag[i], 1);
        }
        //if (!low_delay_hrd_flag[i])
        //    cpb_cnt_minus1[i] ue(v)
        // When fixedPicRateWithinCvs=1, low_delay_hrd_flag is inferred=0 (not written), so cpb_cnt_minus1 must always be coded
        if (fixedPicRateWithinCvs || !hrdParams.low_delay_hrd_flag[i])
        {
            entropyEncoder.CodeUe(hrdParams.cpb_cnt_minus1[i]);
        }
        //if (nal_hrd_parameters_present_flag)
        //    sub_layer_hrd_parameters(i)
        if (hrdParams.nal_hrd_parameters_present_flag)
        {
            EncodeSubLayerHrdParameters(entropyEncoder, hrdParams.sub_layer_hrd_parameters_nal[i], hrdParams.cpb_cnt_minus1[i], hrdParams.sub_pic_hrd_params_present_flag);
        }
        //if (vcl_hrd_parameters_present_flag)
        //    sub_layer_hrd_parameters(i)
        if (hrdParams.vcl_hrd_parameters_present_flag)
        {
            EncodeSubLayerHrdParameters(entropyEncoder, hrdParams.sub_layer_hrd_parameters_vcl[i], hrdParams.cpb_cnt_minus1[i], hrdParams.sub_pic_hrd_params_present_flag);
        }
    }
}

void EncHevcHeaderEncoder::EncodeSubLayerHrdParameters(
    EncEntropyEncoder&                        entropyEncoder,
    const mmlib_enc_hevc_sub_layer_hrd_param& subLayerHrdParameters,
    uint32                                    cpbCntMinus1,
    bool                                      subPicHrdParamsPresent
)
{
    //for (i = 0; i < CpbCnt; i++) {
        //bit_rate_value_minus1[i] ue(v)
        //cpb_size_value_minus1[i] ue(v)
        //if (sub_pic_hrd_params_present_flag) {
        //   cpb_size_du_value_minus1[i] ue(v)
        //   bit_rate_du_value_minus1[i] ue(v)
        //}
        // cbr_flag[i] u(1)
    //}
    for (uint32 i = 0; i <= cpbCntMinus1; i++)
    {
        entropyEncoder.CodeUe(subLayerHrdParameters.bit_rate_value_minus1[i]);
        entropyEncoder.CodeUe(subLayerHrdParameters.cpb_size_value_minus1[i]);
        if (subPicHrdParamsPresent)
        {
            entropyEncoder.CodeUe(subLayerHrdParameters.cpb_size_du_value_minus1[i]);
            entropyEncoder.CodeUe(subLayerHrdParameters.bit_rate_du_value_minus1[i]);
        }
        entropyEncoder.CodeFixedBits(subLayerHrdParameters.cbr_flag[i], 1);
    }
}
