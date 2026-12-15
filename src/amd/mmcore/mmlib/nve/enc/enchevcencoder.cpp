/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcencoder.cpp
* @brief Contains the implementation for HEVC encoder
***************************************************************************************************
*/

#include "enchevcconfig.h"
#include "enchevcencoder.h"
#include "enchevcheaderencoder.h"
#include "enccommandpacker.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncHevcEncoder::EncHevcEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncHevcEncoder::EncHevcEncoder(
    EncUtilClientSettings* pClientSettings,
    EncHevcConfig*         pHevcConfig            ///< [in] pointer to EncHevcConfig class
)
    :
    BaseClass(pClientSettings),
    m_pHevcConfig(pHevcConfig),
    m_sessionContextParams{},
    m_pCommandPacker(nullptr)
{
}

/**
***************************************************************************************************
*   EncHevcEncoder::~EncHevcEncoder
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncHevcEncoder::~EncHevcEncoder()
{
    if (m_pCommandPacker != nullptr)
    {
        m_pHevcConfig->DestroyCommandPacker(m_pCommandPacker);
        m_pCommandPacker = nullptr;
    }
}

/**
***************************************************************************************************
*   EncHevcEncoder::Initialize
*
*   @brief
*       Encode initialization
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::Initialize(
    const mmlib_enc_hevc_create_encoder_input* pInput,   ///< [in] pointer to create encoder input struct
    mmlib_enc_hevc_create_encoder_output*      pOutput   ///< [out] pointer to create encoder output struct
)
{
    if (pInput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): pInput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_session_context_param == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): pInput->p_session_context_param is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pOutput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): pOutput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (m_pHevcConfig == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): m_pHevcConfig is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    if (!m_pHevcConfig->IsEncodeSupported())
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): configuration is not supported.");
        status = MMLIB_STATUS_UNSUPPORTED;
    }
    else if (pInput->p_session_context_param->enable_preencode ||
             pInput->p_session_context_param->enable_preencode_chroma ||
             pInput->p_session_context_param->enable_two_pass_search_center_mode)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): Preencode/two-pass search center mode is not supported.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_picture_width > m_pHevcConfig->GetMaxPictureWidth() ||
             pInput->p_session_context_param->max_picture_width < m_pHevcConfig->GetMinPictureWidth())
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): Max frame width is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_picture_height > m_pHevcConfig->GetMaxPictureHeight() ||
             pInput->p_session_context_param->max_picture_height < m_pHevcConfig->GetMinPictureHeight())
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): Max frame height is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else
    {

        bool bSupportedColorFormat = false;
        if (pInput->p_session_context_param->chroma_subsampling == MMLIB_YUV_420)
        {
            if ((pInput->p_session_context_param->bit_depth == MMLIB_BIT_DEPTH_8) &&
                ((m_pHevcConfig->GetSupportedProfiles() & HevcProfile::HevcProfile_Main) != 0))
            {
                bSupportedColorFormat = true;
            }
            else if ((pInput->p_session_context_param->bit_depth == MMLIB_BIT_DEPTH_10) &&
                ((m_pHevcConfig->GetSupportedProfiles() & HevcProfile::HevcProfile_Main_10) != 0))
            {
                bSupportedColorFormat = true;
            }
        }
        else if (pInput->p_session_context_param->chroma_subsampling == MMLIB_YUV_444)
        {
            if ((pInput->p_session_context_param->bit_depth == MMLIB_BIT_DEPTH_8) &&
                ((m_pHevcConfig->GetSupportedProfiles() & HevcProfile::HevcProfile_Main_444) != 0))
            {
                bSupportedColorFormat = true;
            }
            else if ((pInput->p_session_context_param->bit_depth == MMLIB_BIT_DEPTH_10) &&
                ((m_pHevcConfig->GetSupportedProfiles() & HevcProfile::HevcProfile_Main_444_10) != 0))
            {
                bSupportedColorFormat = true;
            }
        }
        if (bSupportedColorFormat == false)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize(): Unsupported color format.");
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (status == MMLIB_STATUS_OK)
        {
            m_sessionContextParams = *pInput->p_session_context_param;
        }

        if (status == MMLIB_STATUS_OK)
        {
            status = m_pHevcConfig->CreateCommandPacker(&m_pCommandPacker);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncHevcEncoder::Initialize: Failed to create command packer.");
            }
        }

        if (status == MMLIB_STATUS_OK)
        {
            pOutput->max_cmd_data_size = sizeof(uint32) * MaxEncodeCommandSizeInDwords;
            pOutput->max_num_patching_entries = MaxNumEncodeCommandPatchEntries;
            pOutput->encoder_obj = this;
        }
    }

    if (status != MMLIB_STATUS_OK)
    {
        if (m_pCommandPacker != nullptr)
        {
            m_pHevcConfig->DestroyCommandPacker(m_pCommandPacker);
            m_pCommandPacker = nullptr;
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncHevcEncoder::InitializeFeedbackBuffer
*
*   @brief
*       Initialize feedback buffer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::InitializeFeedbackBuffer(
    const mmlib_hw_info* pHwInfo,
    void* pFeedbackBuffer,
    uint32 numFeedbackSlots)
{
    if ((pHwInfo == nullptr) || (pFeedbackBuffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    EncCommandPacker::InitializeFeedbackBuffer(pHwInfo, pFeedbackBuffer, numFeedbackSlots);

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncHevcEncoder::ReadFeedbackWriteIndex
*
*   @brief
*       Read feedback buffer writeIndex
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::ReadFeedbackWriteIndex(
    const mmlib_hw_info* pHwInfo,
    void* pFeedbackBuffer,
    uint32 numFeedbackSlots,
    uint32* pWriteIndex)
{
    if ((pHwInfo == nullptr) || (pFeedbackBuffer == nullptr) || (pWriteIndex == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    *pWriteIndex = EncCommandPacker::ReadFeedbackWriteIndex(pHwInfo, pFeedbackBuffer, numFeedbackSlots);

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncHevcEncoder::ReadFeedback
*
*   @brief
*       Parse feedback from feedback buffer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::ReadFeedback(
    const mmlib_hw_info* pHwInfo,
    void* pFeedbackBuffer,
    uint32 feedbackSlotIndex,
    FeedbackInfo* pFeedbackInfo,
    uint32 numFeedbackSlots,
    uint32 feedbackSlotSize)
{
    if ((pHwInfo == nullptr) || (pFeedbackBuffer == nullptr) || (pFeedbackInfo == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((numFeedbackSlots > 1) && (feedbackSlotSize == 0))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    EncCommandPacker::ReadFeedback(pHwInfo, pFeedbackBuffer, feedbackSlotIndex, pFeedbackInfo, numFeedbackSlots, feedbackSlotSize);

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncHevcEncoder::AddRateQualityControlIb
*
*   @brief
*       Add rate control IB packages
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::AddRateQualityControlIb(
    const mmlib_enc_rate_quality_control_config* pRateQualityConfig,
    uint32 maxNumTemporalLayers)
{
    mmlib_status status = MMLIB_STATUS_OK;

    // Layer control
    status = m_pCommandPacker->AddIbParamLayerControl(
        maxNumTemporalLayers,
        pRateQualityConfig->num_temporal_layers,
        pRateQualityConfig->enable_per_temporal_layer_rc);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb(): Failed to add layer control IB package.");
        return status;
    }

    // Per session config
    if (pRateQualityConfig->p_session_param != nullptr)
    {
        const mmlib_enc_rate_quality_control_session_param* pSessionParam = pRateQualityConfig->p_session_param;
        status = m_pCommandPacker->AddIbParamRateControlSessionInit(pSessionParam->rate_control_method, pSessionParam->initial_buffer_fullness);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb: Failed to add rate control session init IB package.");
            return status;
        }

        // Create quality params struct with two-pass mode conversion
        mmlib_enc_rate_quality_control_session_param qualityParams = *pSessionParam;
        qualityParams.enable_two_pass_search_center_mode =
            (m_pHevcConfig->GetSupportedTwoPassSearchCenterMapModes() == TwoPassSearchCenterMapMode::TwoPassSearchCenterMapMode_None) ?
            false : pSessionParam->enable_two_pass_search_center_mode;

        status = m_pCommandPacker->AddIbParamQualityParams(&qualityParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb: Failed to add quality parameters IB package.");
            return status;
        }
    }

    for (uint32 layerIndex = 0; layerIndex < pRateQualityConfig->num_temporal_layers; layerIndex++)
    {
        const mmlib_enc_rate_quality_control_layer_param* pLayerParam =
            FindTemporalLayerParam(pRateQualityConfig->pp_layer_param, pRateQualityConfig->num_layer_configurations, layerIndex);
        const mmlib_enc_rate_quality_control_picture_param* pPictureParam =
            FindTemporalLayerParam(pRateQualityConfig->pp_picture_param, pRateQualityConfig->num_picture_configurations, layerIndex);
        bool perLayerConfigUpdated = (pLayerParam != nullptr);
        bool perPictureConfigUpdated = (pPictureParam != nullptr);

        if (perLayerConfigUpdated || perPictureConfigUpdated)
        {
            status = m_pCommandPacker->AddIbParamLayerSelect(layerIndex);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb: Failed to add layer select IB package.");
                return status;
            }

            // Per layer config
            if (perLayerConfigUpdated)
            {
                ASSERT_MESSAGE(pLayerParam->frame_rate_denominator != 0 && pLayerParam->frame_rate_numerator != 0, L"EncHevcEncoder::AddRateQualityControlIb: unexpected frame rate.");

                status = m_pCommandPacker->AddIbParamRateControlLayerInit(pLayerParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb: Failed to add rate control layer init IB package.");
                    return status;
                }
            }

            // Per picture config
            if (perPictureConfigUpdated)
            {
                status = m_pCommandPacker->AddIbParamRateControlPerPictureEx(pPictureParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncHevcEncoder::AddRateQualityControlIb: Failed to add rate control per pictureEX IB package.");
                    return status;
                }
            }
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncHevcEncoder::BuildRateQualityInitCommand
*
*   @brief
*       Build rate quality init command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::BuildRateQualityInitCommand(
    const mmlib_enc_hevc_build_rate_quality_init_command_input* pInput,
    mmlib_enc_hevc_build_rate_quality_init_command_output*      pOutput
)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }
    if ((pInput->max_num_slice_outputs > 1) && (m_pHevcConfig->IsSliceOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_slice_outputs == 0)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): max_num_slice_outputs must be > 0",
            pInput->max_num_slice_outputs);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_temporal_layers > m_pHevcConfig->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    ASSERT_MESSAGE(pOutput->p_cmd_buffer != nullptr, L"EncHevcEncoder::BuildRateQualityInitCommand(): pOutput->p_cmd_buffer is nullptr. ");
    ASSERT_MESSAGE(pInput->encode_software_context_buffer_obj != nullptr, L"EncHevcEncoder::BuildRateQualityInitCommand(): pInput->encode_software_context_buffer_obj is nullptr. ");

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    mmlib_status status = m_pCommandPacker->AddIbSessionPackage(pInput->encode_software_context_buffer_obj,
                                                                pInput->initialize);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(0, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 pictureWidth = pInput->picture_width;
    uint32 pictureHeight = pInput->picture_height;
    uint32 alignedPictureWidth = pInput->pic_width_in_luma_samples;
    uint32 alignedPictureHeight = pInput->pic_height_in_luma_samples;

    if (alignedPictureWidth % m_pHevcConfig->GetPictureWidthAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncHevcEncoder::BuildRateQualityInitCommand(): picWidthInLumaSamples does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    if (alignedPictureHeight % m_pHevcConfig->GetPictureHeightAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncHevcEncoder::BuildRateQualityInitCommand(): picHeightInLumaSamples does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    EncCommandPacker::SessionInit sessionInit = {};
    sessionInit.alignedPictureWidth = alignedPictureWidth;
    sessionInit.alignedPictureHeight = alignedPictureHeight;
    sessionInit.pictureWidth = pictureWidth;
    sessionInit.pictureHeight = pictureHeight;
    sessionInit.paddingWidth = alignedPictureWidth - pictureWidth;
    sessionInit.paddingHeight = alignedPictureHeight - pictureHeight;
    sessionInit.chromaSubSampling = m_sessionContextParams.chroma_subsampling;
    sessionInit.bitDepth = m_sessionContextParams.bit_depth;
    sessionInit.sliceOutputEnabled = pInput->max_num_slice_outputs > 1;
    sessionInit.displayRemote = m_sessionContextParams.usage == MMLIB_ENC_USAGE_DISPLAY_REMOTE;
    sessionInit.enableSliceInfo = pInput->enable_slice_info_feedback && (m_pHevcConfig->GetSupportedSubregionBufferModes() != 0);
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to add session init IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to add Set Encode Mode IB package.");
            return status;
        }
    }

    status = AddRateQualityControlIb(pInput->p_rate_quality_control_config, pInput->max_num_temporal_layers);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to add rate quality control IB packages.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildRateQualityInitCommand(): Failed to finalize task info IB package.");
        return status;
    }

    pOutput->cmd_data_size = m_pCommandPacker->GetCommandDataSize();
    uint32 numPatches = m_pCommandPacker->GetNumCommandPatches();
    if (numPatches > 0)
    {
        status = patchCommandBuffer(patchInfoList, numPatches, static_cast<uint32*>(pOutput->p_cmd_buffer));
    }

    return status;
}

/**
***************************************************************************************************
*   EncHevcEncoder::BuildEncodeCommand
*
*   @brief
*       Build encode command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncHevcEncoder::BuildEncodeCommand(
    EncHevcHeaderEncoder*                            pHeaderEncoder,
    const mmlib_enc_hevc_build_encode_command_input* pInput,
    mmlib_enc_hevc_build_encode_command_output*      pOutput)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(m_pCommandPacker != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }

    // Check if required parameter pointers are valid
    if ((pHeaderEncoder == nullptr) || (pInput == nullptr) || (pOutput == nullptr))
    {
        ASSERT_MESSAGE(pHeaderEncoder != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pHeaderEncoder is nullptr.");
        ASSERT_MESSAGE(pInput != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput is nullptr.");
        ASSERT_MESSAGE(pOutput != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pOutput is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_encode_param == nullptr) ||
        (pInput->p_slice_header_param == nullptr) ||
        (pInput->p_sps_param == nullptr) ||
        (pInput->p_pps_param == nullptr))
    {
        ASSERT_MESSAGE(pInput->p_encode_param != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_encode_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_slice_header_param != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_slice_header_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_sps_param != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_sps_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_pps_param != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_pps_param is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_encode_param->max_num_slice_outputs > 1) && (m_pHevcConfig->IsSliceOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->max_num_slice_outputs == 0)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): max_num_slice_outputs must be > 0",
            pInput->p_encode_param->max_num_slice_outputs);
        return MMLIB_STATUS_INVALID_PARAM;
    }

    // Check if handles are valid
    if ((pInput->p_encode_param->bitstream_buffer_obj == nullptr) ||
        ((pInput->p_encode_param->feedback_buffer_obj == nullptr) && (pInput->p_encode_param->query_buffer_handle == nullptr)) ||
        ((pInput->p_encode_param->feedback_buffer_obj != nullptr) && (pInput->p_encode_param->query_buffer_handle != nullptr)) ||
        (pInput->p_encode_param->encode_software_context_buffer_obj == nullptr) ||
        (pInput->p_encode_param->input_picture_handle == nullptr) ||
        (pInput->p_encode_param->session_level_encode_context_buffer_obj == nullptr) ||
        ((pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj == nullptr) !=
         (pInput->p_encode_param->reconstructed_picture_obj == nullptr)) ||
        ((pInput->p_pre_frame_nalus == nullptr) && (pInput->pre_frame_nalus_size != 0)) ||
        ((pInput->p_post_frame_nalus == nullptr) && (pInput->post_frame_nalus_size != 0)))
    {
        ASSERT_MESSAGE(pInput->p_encode_param->bitstream_buffer_obj != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_encode_param->bitstream_buffer_obj is nullptr.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj == nullptr) && (pInput->p_encode_param->query_buffer_handle == nullptr)),
                       L"EncHevcEncoder::BuildEncodeCommand(): must provide either feedback_buffer_obj or query_buffer_handle.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj != nullptr) && (pInput->p_encode_param->query_buffer_handle != nullptr)),
                       L"EncHevcEncoder::BuildEncodeCommand(): cannot provide both feedback_buffer_obj and query_buffer_handle.");
        ASSERT_MESSAGE(pInput->p_encode_param->encode_software_context_buffer_obj != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_encode_param->encode_software_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->input_picture_handle != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_encode_param->input_picture_handle is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->session_level_encode_context_buffer_obj != nullptr, L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_encode_param->session_level_encode_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(((pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj == nullptr) ==
                        (pInput->p_encode_param->reconstructed_picture_obj == nullptr)),
                       L"EncHevcEncoder::BuildEncodeCommand(): reconstructed picture and its metadata buffer must both be provided, or both omitted.");
        ASSERT_MESSAGE((pInput->p_pre_frame_nalus != nullptr) || (pInput->pre_frame_nalus_size == 0),
                       L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_pre_frame_nalus is nullptr.");
        ASSERT_MESSAGE((pInput->p_post_frame_nalus != nullptr) || (pInput->post_frame_nalus_size == 0),
                       L"EncHevcEncoder::BuildEncodeCommand(): pInput->p_post_frame_nalus is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->p_color_format_conversion_param != nullptr)
    {
        // NVE Encode does not support format conversion.
        ASSERT_MESSAGE(false,
            L"EncHevcEncoder::BuildEncodeCommand(): Invalid color format conversion param.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid qp_map_dump_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reference_picture_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid reference_picture_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->num_list0_reference_pictures > EncHevcEncoder::MaxL0ReferencePictures)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid num_list0_reference_pictures %d",
            pInput->p_encode_param->num_list0_reference_pictures);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->num_list1_reference_pictures > EncHevcEncoder::MaxL1ReferencePictures)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid num_list0_reference_pictures %d",
            pInput->p_encode_param->num_list1_reference_pictures);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if ((pInput->p_encode_param->pp_list0_reference_pictures_first_pass != nullptr) ||
        (pInput->p_encode_param->pp_list1_reference_pictures_first_pass != nullptr))
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid list0/1_reference_pictures_first_pass");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reconstructed_picture_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Invalid reconstructed_picture_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reconstructed_picture_metadata_buffer_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false,
            L"EncHevcEncoder::BuildEncodeCommand(): Invalid reconstructed_picture_metadata_buffer_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->max_num_temporal_layers > m_pHevcConfig->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    mmlib_status status = m_pCommandPacker->AddIbSessionPackage(pInput->p_encode_param->encode_software_context_buffer_obj,
                                                                pInput->p_encode_param->initialize);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(pInput->p_encode_param->task_id,
                                                    pInput->p_encode_param->feedback_buffer_obj != nullptr ?
                                                    pInput->p_encode_param->max_num_slice_outputs : 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 pictureWidth = pInput->p_encode_param->picture_width;
    uint32 pictureHeight = pInput->p_encode_param->picture_height;
    uint32 alignedPictureWidth = pInput->p_encode_param->pic_width_in_luma_samples;
    uint32 alignedPictureHeight = pInput->p_encode_param->pic_height_in_luma_samples;

    if (alignedPictureWidth % m_pHevcConfig->GetPictureWidthAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncHevcEncoder::BuildEncodeCommand(): picWidthInLumaSamples does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    if (alignedPictureHeight % m_pHevcConfig->GetPictureHeightAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncHevcEncoder::BuildEncodeCommand(): picHeightInLumaSamples does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    EncCommandPacker::SessionInit sessionInit = {};
    sessionInit.alignedPictureWidth = alignedPictureWidth;
    sessionInit.alignedPictureHeight = alignedPictureHeight;
    sessionInit.pictureWidth = pictureWidth;
    sessionInit.pictureHeight = pictureHeight;
    sessionInit.paddingWidth = alignedPictureWidth - pictureWidth;
    sessionInit.paddingHeight = alignedPictureHeight - pictureHeight;
    sessionInit.chromaSubSampling = m_sessionContextParams.chroma_subsampling;
    sessionInit.bitDepth = m_sessionContextParams.bit_depth;
    sessionInit.sliceOutputEnabled = pInput->p_encode_param->max_num_slice_outputs > 1;
    sessionInit.displayRemote = m_sessionContextParams.usage == MMLIB_ENC_USAGE_DISPLAY_REMOTE;
    sessionInit.enableSliceInfo = pInput->p_encode_param->enable_slice_info_feedback && (m_pHevcConfig->GetSupportedSubregionBufferModes() != 0);
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add session init IB package.");
        return status;
    }

    {
        EncCommandPacker::HevcSpecMisc specMisc = {};
        specMisc.log2MinLumaCodingBlockSizeMinus3 = pInput->p_sps_param->log2_min_luma_coding_block_size_minus3;
        specMisc.ampEnabled = pInput->p_sps_param->amp_enabled_flag;
        specMisc.strongIntraSmoothingEnabled = pInput->p_sps_param->strong_intra_smoothing_enabled_flag;
        specMisc.constrainedIntraPredFlag = pInput->p_pps_param->constrained_intra_pred_flag;
        specMisc.cabacInitFlag = pInput->p_slice_header_param->cabac_init_flag;
        switch (pInput->p_encode_param->motion_estimation_precision)
        {
        case MMLIB_ENC_MOTION_ESTIMATION_PRECISION_FULL:
            specMisc.halfPelEnabled = false;
            specMisc.quarterPelEnabled = false;
            break;
        case MMLIB_ENC_MOTION_ESTIMATION_PRECISION_HALF:
            specMisc.halfPelEnabled = true;
            specMisc.quarterPelEnabled = false;
            break;
        case MMLIB_ENC_MOTION_ESTIMATION_PRECISION_QUARTER:
        default:
            specMisc.halfPelEnabled = true;
            specMisc.quarterPelEnabled = true;
            break;
        }
        specMisc.disableTransformSkip = pInput->p_pps_param->transform_skip_enabled_flag ? false : true;
        specMisc.cuQpDeltaEnabledFlag = pInput->p_pps_param->cu_qp_delta_enabled_flag;
        specMisc.diffCuQpDeltaDepth = pInput->p_pps_param->diff_cu_qp_delta_depth;
        specMisc.pcmEnabledFlag = pInput->p_sps_param->pcm_enabled_flag;
        specMisc.temporalMvpEnabled = pInput->p_sps_param->sps_temporal_mvp_enabled_flag;

        specMisc.deblockingFilterDisabled = pInput->p_slice_header_param->deblocking_filter_disabled;
        specMisc.betaOffsetDiv2 = pInput->p_slice_header_param->beta_offset_div2;
        specMisc.loopFilterAcrossSlicesEnabled = pInput->p_slice_header_param->loop_filter_across_slices_enabled;
        specMisc.tcOffsetDiv2 = pInput->p_slice_header_param->tc_offset_div2;
        if (pInput->p_pps_param->pps_slice_chroma_qp_offsets_present_flag)
        {
            specMisc.cbQpOffset = pInput->p_slice_header_param->cb_qp_offset;
            specMisc.crQpOffset = pInput->p_slice_header_param->cr_qp_offset;
        }
        specMisc.ppsCbQpOffset = pInput->p_pps_param->pps_cb_qp_offset;
        specMisc.ppsCrQpOffset = pInput->p_pps_param->pps_cr_qp_offset;
        specMisc.disableSao = (pInput->p_sps_param->sample_adaptive_offset_enabled_flag == false) ||
                              pInput->p_slice_header_param->sao_disabled;

        status = m_pCommandPacker->AddIbParamHevcSpecMisc(&specMisc);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add HEVC spec misc IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamEncodeLatency(pInput->p_encode_param->encode_latency);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add Encode Latency IB package.");
        return status;
    }

    // slice control settings
    HevcSliceInfo sliceInfo = {};
    sliceInfo.sliceControlMode = pInput->p_encode_param->slice_control_mode;
    if (sliceInfo.sliceControlMode == MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB)
    {
        for (uint32 i = 0; i < pInput->p_encode_param->num_slice_segments; i++)
        {
            sliceInfo.sliceSegmentInfo[i].numCtbsPerSegment = pInput->p_encode_param->slice_segment_info[i].num_ctbs_per_segment;
            sliceInfo.sliceSegmentInfo[i].isIndependent = pInput->p_encode_param->slice_segment_info[i].is_independent;
        }
        sliceInfo.numSliceSegments = pInput->p_encode_param->num_slice_segments;
    }
    else
    {
        sliceInfo.numCtbsPerSlice = pInput->p_encode_param->slice_size;
        sliceInfo.numCtbsPerSliceSegment = pInput->p_encode_param->slice_segment_size;
    }
    status = m_pCommandPacker->AddIbParamHevcSliceControl(&sliceInfo);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add HEVC Slice Control IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->p_encode_param->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->p_encode_param->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add Set Encode Mode IB package.");
            return status;
        }
    }

    mmlib_enc_picture_format inputColorPackingFormat = MMLIB_ENC_PICTURE_FORMAT_NV12;
    // Color format programming
    {
        if ((m_sessionContextParams.bit_depth == MMLIB_BIT_DEPTH_10) &&
            (m_sessionContextParams.chroma_subsampling == MMLIB_YUV_420))
        {
            inputColorPackingFormat = MMLIB_ENC_PICTURE_FORMAT_P010;
        }
        else if ((m_sessionContextParams.bit_depth == MMLIB_BIT_DEPTH_8) &&
            (m_sessionContextParams.chroma_subsampling == MMLIB_YUV_444))
        {
            inputColorPackingFormat = MMLIB_ENC_PICTURE_FORMAT_AYUV;
        }
        else if ((m_sessionContextParams.bit_depth == MMLIB_BIT_DEPTH_10) &&
            (m_sessionContextParams.chroma_subsampling == MMLIB_YUV_444))
        {
            inputColorPackingFormat = MMLIB_ENC_PICTURE_FORMAT_Y410;
        }
    }

    if (pInput->p_encode_param->p_rate_quality_control_config != nullptr)
    {
        status = AddRateQualityControlIb(pInput->p_encode_param->p_rate_quality_control_config, pInput->p_encode_param->max_num_temporal_layers);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add rate control IB packages.");
            return status;
        }
    }

    // Add IB packages for current picture
    status = m_pCommandPacker->AddIbParamLayerSelect(pInput->p_slice_header_param->temporal_id);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add layer select IB package.");
        return status;
    }

    {
        EncHevcHeaderEncoder::SliceHeaderParams headerParams =
        {
            .picture_type = pInput->p_encode_param->picture_type,
            .p_slice_header_param = pInput->p_slice_header_param
        };

        SliceHeader sliceHeader = {};
        status = pHeaderEncoder->EncodeSliceHeader(*pInput->p_sps_param, *pInput->p_pps_param, headerParams, &sliceHeader);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to encode slice header.");
            return status;
        }

        uint32* pPreFrameDataInDwords = nullptr;
        uint32* pPostFrameDataInDwords = nullptr;
        if ((pInput->p_pre_frame_nalus != nullptr) && (pInput->pre_frame_nalus_size > 0))
        {
            const uint8* pDataInBytes = static_cast<const uint8*>(pInput->p_pre_frame_nalus);
            uint32 alignedSizeInBytes = AlignValue(pInput->pre_frame_nalus_size, sizeof(uint32));
            pPreFrameDataInDwords = static_cast<uint32*>(MEM_ALLOC(alignedSizeInBytes));
            if (pPreFrameDataInDwords == nullptr)
            {
                ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to allocate memory for pre-frame NALU.");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            // Convert to DWORD array in little-endian format
            for (uint32 index = 0; index < alignedSizeInBytes / sizeof(uint32); index++)
            {
                pPreFrameDataInDwords[index] = (pDataInBytes[index * sizeof(uint32)] << 24) | (pDataInBytes[index * sizeof(uint32) + 1] << 16) |
                    (pDataInBytes[index * sizeof(uint32) + 2] << 8) | (pDataInBytes[index * sizeof(uint32) + 3]);
            }
        }

        if ((pInput->p_post_frame_nalus != nullptr) && (pInput->post_frame_nalus_size > 0))
        {
            const uint8* pDataInBytes = static_cast<const uint8*>(pInput->p_post_frame_nalus);

            uint32 alignedSizeInBytes = AlignValue(pInput->post_frame_nalus_size, sizeof(uint32));
            pPostFrameDataInDwords = static_cast<uint32*>(MEM_ALLOC(alignedSizeInBytes));
            if (pPostFrameDataInDwords == nullptr)
            {
                ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to allocate memory for post-frame NALU.");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            // Convert to DWORD array in little-endian format
            for (uint32 index = 0; index < alignedSizeInBytes / sizeof(uint32); index++)
            {
                pPostFrameDataInDwords[index] = (pDataInBytes[index * sizeof(uint32)] << 24) | (pDataInBytes[index * sizeof(uint32) + 1] << 16) |
                    (pDataInBytes[index * sizeof(uint32) + 2] << 8) | (pDataInBytes[index * sizeof(uint32) + 3]);
            }
        }
        status = m_pCommandPacker->AddIbParamBitstreamInstruction(pPreFrameDataInDwords, pInput->pre_frame_nalus_size, pPostFrameDataInDwords, pInput->post_frame_nalus_size, &sliceHeader, nullptr, 0);

        if ((pInput->p_pre_frame_nalus != nullptr) && (pInput->pre_frame_nalus_size > 0))
        {
            MEM_DEALLOC(pPreFrameDataInDwords);
        }
        if ((pInput->p_post_frame_nalus != nullptr) && (pInput->post_frame_nalus_size > 0))
        {
            MEM_DEALLOC(pPostFrameDataInDwords);
        }

        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add direct output NALU IB package for pre-frame NALU.");
            return status;
        }
    }

    {
        IntraRefresh intraRefresh = {};
        intraRefresh.operateMode = pInput->p_encode_param->intra_refresh_mode;
        intraRefresh.offset = pInput->p_encode_param->intra_refresh_offset;
        intraRefresh.regionSize = pInput->p_encode_param->intra_refresh_size;
        status = m_pCommandPacker->AddIbParamIntraRefresh(&intraRefresh);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add intra-refresh IB package.");
            return status;
        }
    }

    uint32 bitstreamBufferSize = 0;

    // Bound the HW/FW bitstream output by the actual allocated bitstream buffer size when the
    // caller provides it. If bitstream_buffer_size is 0, fall back to the internally derived size.
    // This ensures the FW knows the real buffer size, can prevent HW from writing beyond it, and
    // will truncate + report truncation in the feedback buffer if the encoded size exceeds it.
    if (pInput->p_encode_param->bitstream_buffer_size != 0)
    {
        bitstreamBufferSize = pInput->p_encode_param->bitstream_buffer_size;
    }
    else
    {
        m_pHevcConfig->QueryBitstreamBufferSize(
                m_sessionContextParams.chroma_subsampling,
                m_sessionContextParams.bit_depth,
                AlignValue(alignedPictureWidth, 64),
                AlignValue(alignedPictureHeight, 64),
                bitstreamBufferSize,
                pInput->p_sps_param->pcm_enabled_flag);
    }

    status = m_pCommandPacker->AddIbParamBitstreamBuffer(bitstreamBufferSize, pInput->p_encode_param->bitstream_buffer_obj);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add bitstream buffer IB package.");
        return status;
    }

    struct ReferencePictureIndexRemapInfo
    {
        uint32 remappedReconstructedPictureIndex;
        uint32 remappedList0ReferencePicture0Index;
        uint32 remappedList0ReferencePicture1Index;
        uint32 remappedList1ReferencePicture0Index;
    };
    ReferencePictureIndexRemapInfo remapInfo{ InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex };

    AOTContextInfo aotContextInfo{};

    {
        // HEVC currently only supports 2 reconstructed pictures (1 L0 + current pic)
        constexpr uint32 MaxReconstructedPictures = 3;

        uint32 numReconPics = 0;
        ReferenceResourceInfo refFrameInfo[MaxReconstructedPictures] = {};

        if (pInput->p_encode_param->reconstructed_picture_obj != nullptr)
        {
            refFrameInfo[numReconPics].referencePictureObj = pInput->p_encode_param->reconstructed_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj;
            refFrameInfo[numReconPics].isLongterm = pInput->p_encode_param->is_long_term_reference;

            remapInfo.remappedReconstructedPictureIndex = numReconPics;
            numReconPics++;
        }
        else
        {
            remapInfo.remappedReconstructedPictureIndex = ENC__MAX_NUM_RECONSTRUCTED_PICTURES;
        }

        if (pInput->p_encode_param->num_list0_reference_pictures > 0)
        {
            const mmlib_enc_hevc_reference_picture_info* refPicInfo = pInput->p_encode_param->pp_list0_reference_pictures[0];
            if ((refPicInfo->reference_picture_obj == nullptr) || (refPicInfo->frame_level_metadata_buffer_obj == nullptr))
            {
                ASSERT_MESSAGE(refPicInfo->reference_picture_obj != nullptr,
                               L"EncHevcEncoder::BuildEncodeCommand(): reference picture buffer must be provided for list0ReferencePictures[0].");
                ASSERT_MESSAGE(refPicInfo->frame_level_metadata_buffer_obj != nullptr,
                               L"EncHevcEncoder::BuildEncodeCommand(): frame level metadata buffer must be provided for list0ReferencePictures[0].");
                return MMLIB_STATUS_INVALID_PARAM;
            }
            refFrameInfo[numReconPics].referencePictureObj = refPicInfo->reference_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = refPicInfo->frame_level_metadata_buffer_obj;
            refFrameInfo[numReconPics].isLongterm = refPicInfo->is_long_term;

            remapInfo.remappedList0ReferencePicture0Index = numReconPics;
            numReconPics++;
        }

        if (pInput->p_encode_param->num_list0_reference_pictures > 1)
        {
            const mmlib_enc_hevc_reference_picture_info* refPicInfo = pInput->p_encode_param->pp_list0_reference_pictures[1];
            if ((refPicInfo->reference_picture_obj == nullptr) || (refPicInfo->frame_level_metadata_buffer_obj == nullptr))
            {
                ASSERT_MESSAGE(refPicInfo->reference_picture_obj != nullptr,
                    L"EncHevcEncoder::BuildEncodeCommand(): reference picture buffer must be provided for list0ReferencePictures[1].");
                ASSERT_MESSAGE(refPicInfo->frame_level_metadata_buffer_obj != nullptr,
                    L"EncHevcEncoder::BuildEncodeCommand(): frame level metadata buffer must be provided for list0ReferencePictures[1].");
                return MMLIB_STATUS_INVALID_PARAM;
            }
            refFrameInfo[numReconPics].referencePictureObj = refPicInfo->reference_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = refPicInfo->frame_level_metadata_buffer_obj;
            refFrameInfo[numReconPics].isLongterm = refPicInfo->is_long_term;

            remapInfo.remappedList0ReferencePicture1Index = numReconPics;
            numReconPics++;
        }

        if (pInput->p_encode_param->num_list1_reference_pictures > 0)
        {
            const mmlib_enc_hevc_reference_picture_info* refPicInfo = pInput->p_encode_param->pp_list1_reference_pictures[0];
            if ((refPicInfo->reference_picture_obj == nullptr) || (refPicInfo->frame_level_metadata_buffer_obj == nullptr))
            {
                ASSERT_MESSAGE(refPicInfo->reference_picture_obj != nullptr,
                    L"EncHevcEncoder::BuildEncodeCommand(): reference picture buffer must be provided for list1ReferencePictures[0].");
                ASSERT_MESSAGE(refPicInfo->frame_level_metadata_buffer_obj != nullptr,
                    L"EncHevcEncoder::BuildEncodeCommand(): frame level metadata buffer must be provided for list1ReferencePictures[0].");
                return MMLIB_STATUS_INVALID_PARAM;
            }
            refFrameInfo[numReconPics].referencePictureObj = refPicInfo->reference_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = refPicInfo->frame_level_metadata_buffer_obj;
            refFrameInfo[numReconPics].isLongterm = refPicInfo->is_long_term;

            remapInfo.remappedList1ReferencePicture0Index = numReconPics;
            numReconPics++;
        }

        mmlib_enc_encode_context_param encodeContextParam = {};
        encodeContextParam.operation = MMLIB_ENC_OPERATION_HEVC;
        encodeContextParam.picture_width = pInput->p_encode_param->picture_width;
        encodeContextParam.picture_height = pInput->p_encode_param->picture_height;
        encodeContextParam.chroma_subsampling = m_sessionContextParams.chroma_subsampling;
        encodeContextParam.bit_depth = m_sessionContextParams.bit_depth;
        encodeContextParam.b_picture_enabled = false;
        status = m_pHevcConfig->QueryEncodeContextInfo(&encodeContextParam, &aotContextInfo);

        EncodeContextBufferInfoAOT bufferInfo{};
        bufferInfo.numReconstructedPictures = numReconPics;
        bufferInfo.aotContextInfo = aotContextInfo;
        bufferInfo.pRefFrameInfo = refFrameInfo;
        status = m_pCommandPacker->AddIbParamEncodeContextAOT(&bufferInfo, pInput->p_encode_param->session_level_encode_context_buffer_obj, 0);
    }

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"Failed to add encode context IB package.");
        return status;
    }

    if (pInput->p_encode_param->feedback_buffer_obj != nullptr)
    {
        status = m_pCommandPacker->AddIbParamFeedbackBuffer(pInput->p_encode_param->feedback_buffer_obj,
                                                            pInput->p_encode_param->max_num_slice_outputs);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add feedback buffer IB package.");
            return status;
        }
    }
    else if (pInput->p_encode_param->query_buffer_handle != nullptr)
    {
        status = m_pCommandPacker->AddIbParamVulkanQueryBuffer(pInput->p_encode_param->query_buffer_handle);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EnHevcEncoder::BuildEncodeCommand(): Failed to add Vulkan query buffer IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamReconstructedPicture(pInput->p_encode_param->reconstructed_picture_dump_handle != nullptr,
                                                              pInput->p_encode_param->reconstructed_picture_dump_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add reconstructed picture IB package.");
        return status;
    }

    if (pInput->p_encode_param->reference_picture_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): reference_picture_handle is not supported.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    status = m_pCommandPacker->AddIbParamSearchCenterMapBuffer(pInput->p_encode_param->search_center_map_buffer_obj != nullptr,
                                                               pInput->p_encode_param->search_center_map_buffer_obj,
                                                               pInput->p_encode_param->hint_block_width,
                                                               pInput->p_encode_param->hint_block_height,
                                                               pInput->p_encode_param->hint_z_scan_order);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add search center map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamQpMapBuffer(pInput->p_encode_param->qp_map_type,
                                                  pInput->p_encode_param->qp_map_handle,
                                                  m_pHevcConfig->GetQpMapFormat() == MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK_BUFFER);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add QP map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamEncodeStatisticsBuffer(pInput->p_encode_param->encode_statistics_types, pInput->p_encode_param->encode_statistics_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add statistics buffer IB package.");
        return status;
    }

    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): qp_map_dump_handle is not supported.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    {
        EncCommandPacker::HevcEncodeParameters hevcEncodeParams = {};
        hevcEncodeParams.pictureType = pInput->p_encode_param->picture_type;
        hevcEncodeParams.inputPictureBuffer = pInput->p_encode_param->input_picture_handle;
        hevcEncodeParams.worstcaseBitstreamSize = bitstreamBufferSize;
        hevcEncodeParams.list0ReferencePicture0Index = remapInfo.remappedList0ReferencePicture0Index;
        hevcEncodeParams.list0ReferencePicture1Index = remapInfo.remappedList0ReferencePicture1Index;
        hevcEncodeParams.list1ReferencePicture0Index = remapInfo.remappedList1ReferencePicture0Index;
        hevcEncodeParams.reconstructedPictureIndex = remapInfo.remappedReconstructedPictureIndex;
        hevcEncodeParams.inputPictureFormat = inputColorPackingFormat;
        hevcEncodeParams.inputPictureOrderCnt = pInput->p_slice_header_param->pic_order_cnt_val;
        hevcEncodeParams.isReference = pInput->p_encode_param->is_reference_flag;
        hevcEncodeParams.isLongTermReference = pInput->p_encode_param->is_long_term_reference;

        status = m_pCommandPacker->AddIbParamHevcEncodeParameter(&hevcEncodeParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add HEVC encode parameter IB package.");
            return status;
        }
    }

    // TODO: add subregion notification

    status = m_pCommandPacker->AddIbOpEncode();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to add Encode IB package.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncHevcEncoder::BuildEncodeCommand(): Failed to finalize command packer.");
        return status;
    }

    pOutput->cmd_data_size = m_pCommandPacker->GetCommandDataSize();
    pOutput->aud_data_size = 0;
    pOutput->vps_data_size = 0;
    pOutput->sps_data_size = 0;
    pOutput->pps_data_size = 0;
    pOutput->sei_mdcv_data_size = 0;
    pOutput->sei_cll_data_size = 0;
    uint32 numPatches = m_pCommandPacker->GetNumCommandPatches();
    if (numPatches > 0)
    {
        status = patchCommandBuffer(patchInfoList, numPatches, static_cast<uint32*>(pOutput->p_cmd_buffer));
    }

    return status;
}
