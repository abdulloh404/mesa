/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcencoder.cpp
* @brief Contains the implementation for AVC encoder
***************************************************************************************************
*/

#include "encutility.h"
#include "encavcconfig.h"
#include "encavcheaderencoder.h"
#include "encavcencoder.h"
#include "enccommandpacker.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncAvcEncoder::EncAvcEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcEncoder::EncAvcEncoder(
    EncUtilClientSettings* pClientSettings,
    EncAvcConfig*          pAvcConfig            ///< [in] pointer to EncAvcConfig class
)
    :
    BaseClass(pClientSettings),
    m_pAvcConfig(pAvcConfig),
    m_sessionContextParams{},
    m_pCommandPacker(nullptr)
{
}

/**
***************************************************************************************************
*   EncAvcEncoder::~EncAvcEncoder
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAvcEncoder::~EncAvcEncoder()
{
    if (m_pCommandPacker != nullptr)
    {
        m_pAvcConfig->DestroyCommandPacker(m_pCommandPacker);
        m_pCommandPacker = nullptr;
    }
}

/**
***************************************************************************************************
*   EncAvcEncoder::Initialize
*
*   @brief
*       Encode initialization
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::Initialize(
    const mmlib_enc_avc_create_encoder_input* pInput,    ///< [in] pointer to create encoder input struct
    mmlib_enc_avc_create_encoder_output*      pOutput    ///< [out] pointer to create encoder output struct
)
{
    if (pInput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): pInput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_session_context_param == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): pInput->p_session_context_param is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pOutput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): pOutput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (m_pAvcConfig == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): m_pAvcConfig is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    if (!m_pAvcConfig->IsEncodeSupported())
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): configuration not supported.");
        status = MMLIB_STATUS_UNSUPPORTED;
    }
    else if (pInput->p_session_context_param->enable_preencode ||
             pInput->p_session_context_param->enable_preencode_chroma ||
             pInput->p_session_context_param->enable_two_pass_search_center_mode)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Preencode/two-pass search center mode is not supported.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_picture_width > m_pAvcConfig->GetMaxPictureWidth() ||
             pInput->p_session_context_param->max_picture_width < m_pAvcConfig->GetMinPictureWidth())
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Max frame width is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_picture_height > m_pAvcConfig->GetMaxPictureHeight() ||
             pInput->p_session_context_param->max_picture_height < m_pAvcConfig->GetMinPictureHeight())
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Max frame height is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else
    {

        switch (pInput->p_session_context_param->chroma_subsampling)
        {
        case MMLIB_YUV_420:
            break;
        case MMLIB_YUV_444:
            if ((m_pAvcConfig->GetSupportedProfiles() & AvcProfile::AvcProfile_High444) == 0)
            {
                ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Unsupported chromaSubsampling.");
                status = MMLIB_STATUS_INVALID_PARAM;
            }
            break;
        case MMLIB_YUV_422:
        case MMLIB_YUV_400:
        default:
            ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Unsupported chromaSubsampling.");
            status = MMLIB_STATUS_INVALID_PARAM;
            break;
        }

        switch (pInput->p_session_context_param->bit_depth)
        {
        case MMLIB_BIT_DEPTH_8:
            break;
        case MMLIB_BIT_DEPTH_10:
            if ((m_pAvcConfig->GetSupportedProfiles() & AvcProfile::AvcProfile_High10) == 0)
            {
                ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Unsupported bitDepth.");
                status = MMLIB_STATUS_INVALID_PARAM;
            }
            break;
        default:
            ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Unsupported bitDepth.");
            status = MMLIB_STATUS_INVALID_PARAM;
            break;
        }

        if (status == MMLIB_STATUS_OK)
        {
            m_sessionContextParams = *pInput->p_session_context_param;
        }

        if (status == MMLIB_STATUS_OK)
        {
            status = m_pAvcConfig->CreateCommandPacker(&m_pCommandPacker);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncAvcEncoder::Initialize(): Failed to create command packer.");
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
            m_pAvcConfig->DestroyCommandPacker(m_pCommandPacker);
            m_pCommandPacker = nullptr;
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAvcEncoder::InitializeFeedbackBuffer
*
*   @brief
*       Initialize feedback buffer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::InitializeFeedbackBuffer(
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
*   EncAvcEncoder::ReadFeedbackWriteIndex
*
*   @brief
*       Read feedback buffer writeIndex
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::ReadFeedbackWriteIndex(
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
*   EncAvcEncoder::ReadFeedback
*
*   @brief
*       Parse feedback from feedback buffer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::ReadFeedback(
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
*   EncAvcEncoder::AddRateQualityControlIb
*
*   @brief
*       Add rate control IB packages
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::AddRateQualityControlIb(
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
        ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb(): Failed to add layer control IB package.");
        return status;
    }

    // Per session config
    if (pRateQualityConfig->p_session_param != nullptr)
    {
        const mmlib_enc_rate_quality_control_session_param* pSessionParam = pRateQualityConfig->p_session_param;
        status = m_pCommandPacker->AddIbParamRateControlSessionInit(pSessionParam->rate_control_method, pSessionParam->initial_buffer_fullness);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb: Failed to add rate control session init IB package.");
            return status;
        }

        // Create quality params struct with two-pass mode conversion
        mmlib_enc_rate_quality_control_session_param qualityParams = *pSessionParam;
        qualityParams.enable_two_pass_search_center_mode =
            (m_pAvcConfig->GetSupportedTwoPassSearchCenterMapModes() == TwoPassSearchCenterMapMode::TwoPassSearchCenterMapMode_None) ?
            false : pSessionParam->enable_two_pass_search_center_mode;

        status = m_pCommandPacker->AddIbParamQualityParams(&qualityParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb: Failed to add quality parameters IB package.");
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
                ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb: Failed to add layer select IB package.");
                return status;
            }

            // Per layer config
            if (perLayerConfigUpdated)
            {
                ASSERT_MESSAGE(pLayerParam->frame_rate_denominator != 0 && pLayerParam->frame_rate_numerator != 0, L"EncAvcEncoder::AddRateQualityControlIb: unexpected frame rate.");

                status = m_pCommandPacker->AddIbParamRateControlLayerInit(pLayerParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb: Failed to add rate control layer init IB package.");
                    return status;
                }
            }

            // Per picture config
            if (perPictureConfigUpdated)
            {
                status = m_pCommandPacker->AddIbParamRateControlPerPictureEx(pPictureParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncAvcEncoder::AddRateQualityControlIb: Failed to add rate control per pictureEX IB package.");
                    return status;
                }
            }
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAvcEncoder::BuildRateQualityInitCommand
*
*   @brief
*       Build rate quality init command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::BuildRateQualityInitCommand(
    const mmlib_enc_avc_build_rate_quality_init_command_input* pInput,
    mmlib_enc_avc_build_rate_quality_init_command_output*      pOutput)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }
    if ((pInput->max_num_slice_outputs > 1) && (m_pAvcConfig->IsSliceOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_slice_outputs == 0)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): max_num_slice_outputs must be > 0");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_temporal_layers > m_pAvcConfig->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    ASSERT_MESSAGE(pOutput->p_cmd_buffer != nullptr, L"EncAvcEncoder::BuildRateQualityInitCommand(): pOutput->p_cmd_buffer is nullptr. ");
    ASSERT_MESSAGE(pInput->encode_software_context_buffer_obj != nullptr, L"EncAvcEncoder::BuildRateQualityInitCommand(): pInput->encode_software_context_buffer_obj is nullptr. ");

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    mmlib_status status = m_pCommandPacker->AddIbSessionPackage(pInput->encode_software_context_buffer_obj,
                                                                pInput->initialize);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(0, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 pictureWidth = pInput->picture_width;
    uint32 pictureHeight = pInput->picture_height;
    uint32 alignedPictureWidth = (pInput->pic_width_in_mbs_minus1 + 1) * MacroBlockWidth;
    uint32 alignedPictureHeight = (pInput->pic_height_in_map_units_minus1 + 1) * MacroBlockHeight;

    if (alignedPictureWidth % m_pAvcConfig->GetPictureWidthAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncAvcEncoder::BuildRateQualityInitCommand(): picWidthInMbsMinus1 does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    if (alignedPictureHeight % m_pAvcConfig->GetPictureHeightAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncAvcEncoder::BuildRateQualityInitCommand(): picHeightInMapUnitsMinus1 does not meet hardware alignment requirement.");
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
    sessionInit.enableSliceInfo = pInput->enable_slice_info_feedback && (m_pAvcConfig->GetSupportedSubregionBufferModes() != 0);
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to add session init IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to add Set Encode Mode IB package.");
            return status;
        }
    }

    status = AddRateQualityControlIb(pInput->p_rate_quality_control_config, pInput->max_num_temporal_layers);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to add rate quality control IB packages.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildRateQualityInitCommand(): Failed to finalize task info IB package.");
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
*   EncAvcEncoder::BuildEncodeCommand
*
*   @brief
*       Build encode command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAvcEncoder::BuildEncodeCommand(
    EncAvcHeaderEncoder*                            pHeaderEncoder,
    const mmlib_enc_avc_build_encode_command_input* pInput,
    mmlib_enc_avc_build_encode_command_output*      pOutput)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(m_pCommandPacker != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }

    // Check if required parameter pointers are valid
    if ((pHeaderEncoder == nullptr) || (pInput == nullptr) || (pOutput == nullptr))
    {
        ASSERT_MESSAGE(pHeaderEncoder != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pHeaderEncoder is nullptr.");
        ASSERT_MESSAGE(pInput != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput is nullptr.");
        ASSERT_MESSAGE(pOutput != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pOutput is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_encode_param == nullptr) ||
        (pInput->p_slice_header_param == nullptr) ||
        (pInput->p_sps_param == nullptr) ||
        (pInput->p_pps_param == nullptr))
    {
        ASSERT_MESSAGE(pInput->p_encode_param != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_encode_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_slice_header_param != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_slice_header_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_sps_param != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_sps_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_pps_param != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_pps_param is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_encode_param->max_num_slice_outputs > 1) && (m_pAvcConfig->IsSliceOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->max_num_slice_outputs == 0)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): max_num_slice_outputs must be > 0");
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
        ASSERT_MESSAGE(pInput->p_encode_param->bitstream_buffer_obj != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_encode_param->bitstream_buffer_obj is nullptr.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj == nullptr) && (pInput->p_encode_param->query_buffer_handle == nullptr)),
                       L"EncAvcEncoder::BuildEncodeCommand(): must provide either feedback_buffer_obj or query_buffer_handle.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj != nullptr) && (pInput->p_encode_param->query_buffer_handle != nullptr)),
                       L"EncAvcEncoder::BuildEncodeCommand(): cannot provide both feedback_buffer_obj and query_buffer_handle.");
        ASSERT_MESSAGE(pInput->p_encode_param->encode_software_context_buffer_obj != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_encode_param->encode_software_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->input_picture_handle != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_encode_param->input_picture_handle is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->session_level_encode_context_buffer_obj != nullptr, L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_encode_param->session_level_encode_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(((pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj == nullptr) ==
                        (pInput->p_encode_param->reconstructed_picture_obj == nullptr)),
                       L"EncAvcEncoder::BuildEncodeCommand(): reconstructed picture and its metadata buffer must both be provided, or both omitted.");
        ASSERT_MESSAGE((pInput->p_pre_frame_nalus != nullptr) || (pInput->pre_frame_nalus_size == 0),
                       L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_pre_frame_nalus is nullptr.");
        ASSERT_MESSAGE((pInput->p_post_frame_nalus != nullptr) || (pInput->post_frame_nalus_size == 0),
                       L"EncAvcEncoder::BuildEncodeCommand(): pInput->p_post_frame_nalus is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->p_color_format_conversion_param != nullptr)
    {
        // NVE Encode does not support format conversion.
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Invalid color format conversion param.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Invalid qp_map_dump_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reference_picture_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Invalid reference_picture_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->num_list0_reference_pictures > EncAvcEncoder::MaxL0ReferencePictures)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand():  Too many L0 reference pictures %d",
            pInput->p_encode_param->num_list0_reference_pictures);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->num_list1_reference_pictures > EncAvcEncoder::MaxL1ReferencePictures)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand():  Too many L1 reference pictures %d",
            pInput->p_encode_param->num_list1_reference_pictures);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if ((pInput->p_encode_param->pp_list0_reference_pictures_first_pass != nullptr) ||
        (pInput->p_encode_param->pp_list1_reference_pictures_first_pass != nullptr))
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Invalid list0/1_reference_pictures_first_pass");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reconstructed_picture_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Invalid reconstructed_picture_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reconstructed_picture_metadata_buffer_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false,
            L"EncAvcEncoder::BuildEncodeCommand(): Invalid reconstructed_picture_metadata_buffer_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->max_num_temporal_layers > m_pAvcConfig->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    status = m_pCommandPacker->AddIbSessionPackage(pInput->p_encode_param->encode_software_context_buffer_obj,
                                                   pInput->p_encode_param->initialize);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(pInput->p_encode_param->task_id,
                                                    pInput->p_encode_param->feedback_buffer_obj != nullptr ?
                                                    pInput->p_encode_param->max_num_slice_outputs : 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 pictureWidth = pInput->p_encode_param->picture_width;
    uint32 pictureHeight = pInput->p_encode_param->picture_height;
    uint32 alignedPictureWidth = (pInput->p_encode_param->pic_width_in_mbs_minus1 + 1) * MacroBlockWidth;
    uint32 alignedPictureHeight = (pInput->p_encode_param->pic_height_in_map_units_minus1 + 1) * MacroBlockHeight;

    if (alignedPictureWidth % m_pAvcConfig->GetPictureWidthAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncAvcEncoder::BuildEncodeCommand(): picWidthInMbsMinus1 does not meet hardware alignment requirement.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    if (alignedPictureHeight % m_pAvcConfig->GetPictureHeightAlignment() != 0)
    {
        GLOBAL_ASSERT_MESSAGE(m_pClientSettings, false, L"EncAvcEncoder::BuildEncodeCommand(): picHeightInMapUnitsMinus1 does not meet hardware alignment requirement.");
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
    sessionInit.enableSliceInfo = pInput->p_encode_param->enable_slice_info_feedback && (m_pAvcConfig->GetSupportedSubregionBufferModes() != 0);
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add session init IB package.");
        return status;
    }

    {
        EncCommandPacker::AvcSpecMisc specMisc = {};
        specMisc.constrainedIntraPredFlag = pInput->p_pps_param->constrained_intra_pred_flag;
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
        specMisc.enableCabac = pInput->p_pps_param->cabac_enable;
        specMisc.cabacInitIdc = pInput->p_slice_header_param->cabac_init_idc;
        specMisc.profile = EncAvcHeaderEncoder::ConvertAvcProfileToIdc(pInput->p_sps_param->profile);
        specMisc.level = pInput->p_sps_param->level;
        specMisc.bPictureEnabled = m_sessionContextParams.b_picture_enabled;
        if (pInput->p_pps_param->cabac_enable) // CABAC
        {
            specMisc.allowTransform8x8Mode = (m_pAvcConfig->IsTransform8x8ModeSupportedInCabac() ? pInput->p_pps_param->transform_8x8_mode_flag : false);
        }
        else
        {
            specMisc.allowTransform8x8Mode = (m_pAvcConfig->IsTransform8x8ModeSupportedInCavlc() ? pInput->p_pps_param->transform_8x8_mode_flag : false);
        }
        specMisc.weightedBiPredIdc = (pInput->p_pps_param->weighted_bi_pred_mode == MMLIB_ENC_AVC_WEIGHTED_BI_PRED_MODE_IMPLICIT ? 2 : 0);
        // direct8x8_inference_flag is always coded as 1.
        specMisc.directSpatialMvPredFlag = pInput->p_slice_header_param->direct_spatial_mv_pred_flag;

        specMisc.deblockingFilterDisabled = pInput->p_slice_header_param->disable_deblocking_filter_idc;
        specMisc.betaOffsetDiv2 = pInput->p_slice_header_param->slice_beta_offset_div2;
        specMisc.alphaC0OffsetDiv2 = pInput->p_slice_header_param->slice_alpha_c0_offset_div2;
        specMisc.cbQpOffset = pInput->p_pps_param->chroma_qp_index_offset;
        specMisc.crQpOffset = pInput->p_pps_param->second_chroma_qp_index_offset;
        status = m_pCommandPacker->AddIbParamAvcSpecMisc(&specMisc);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Avc SpecMisc IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamEncodeLatency(pInput->p_encode_param->encode_latency);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Encode Latency IB package.");
        return status;
    }

    // slice control settings
    H264SliceInfo sliceInfo = {};
    sliceInfo.sliceControlMode = pInput->p_encode_param->slice_control_mode;
    if (sliceInfo.sliceControlMode == MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB)
    {
        for (uint32 i = 0; i < pInput->p_encode_param->num_slices; i++)
        {
            sliceInfo.sliceSizesArray[i] = pInput->p_encode_param->slice_sizes_array[i];
        }
        sliceInfo.numSlices = pInput->p_encode_param->num_slices;
    }
    else
    {
        sliceInfo.numMbPerSlice = pInput->p_encode_param->slice_size;
    }
    status = m_pCommandPacker->AddIbParamAvcSliceControl(&sliceInfo);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Avc Slice Control IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->p_encode_param->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->p_encode_param->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Set Encode Mode IB package.");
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
        status = AddRateQualityControlIb(pInput->p_encode_param->p_rate_quality_control_config,
                                          pInput->p_encode_param->max_num_temporal_layers);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add rate control IB packages.");
            return status;
        }
    }

    // Add IB packages for current picture
    status = m_pCommandPacker->AddIbParamLayerSelect(pInput->p_slice_header_param->temporal_id);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add layer select IB package.");
        return status;
    }

    {
        EncAvcHeaderEncoder::SliceHeaderParams sliceHeaderParams =
        {
            .picture_type = pInput->p_encode_param->picture_type,
            .p_slice_header_param = pInput->p_slice_header_param
        };

        SliceHeader sliceHeader = {};
        status = pHeaderEncoder->EncodeSliceHeader(*pInput->p_sps_param, *pInput->p_pps_param, sliceHeaderParams, &sliceHeader);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to encode slice header.");
            return status;
        }

        uint32* pPreFrameDataInDwords = nullptr;
        uint32* pPostFrameDataInDwords = nullptr;
        uint32 preFrameDataSize = 0;
        const uint8* pPreFrameDataInBytes = nullptr;

        uint32 slicePrefixData[MaxPrefixNaluSizeInDwords];
        uint32 slicePrefixDataSize = 0;
        if (pInput->p_slice_header_param->code_prefix_nalu)
        {
            slicePrefixDataSize = sizeof(slicePrefixData);
            status = pHeaderEncoder->EncodePrefixNalu(pInput->p_encode_param->picture_type == MMLIB_ENC_AVC_PICTURE_TYPE_IDR,
                                                      pInput->p_slice_header_param->is_reference_flag,
                                                      pInput->p_slice_header_param->temporal_id,
                                                      reinterpret_cast<uint8*>(slicePrefixData), &slicePrefixDataSize);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to encode prefix NALU.");
                return status;
            }
        }

        if ((pInput->p_pre_frame_nalus != nullptr) && (pInput->pre_frame_nalus_size > 0))
        {
            pPreFrameDataInBytes = static_cast<const uint8*>(pInput->p_pre_frame_nalus);
            preFrameDataSize = pInput->pre_frame_nalus_size;
        }

        if (preFrameDataSize > 0)
        {
            uint32 alignedSizeInBytes = AlignValue(preFrameDataSize, sizeof(uint32));
            pPreFrameDataInDwords = static_cast<uint32*>(MEM_ALLOC(alignedSizeInBytes));
            if (pPreFrameDataInDwords == nullptr)
            {
                ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to allocate memory for pre-frame NALU.");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            // Convert to DWORD array in little-endian format
            for (uint32 index = 0; index < alignedSizeInBytes / sizeof(uint32); index++)
            {
                pPreFrameDataInDwords[index] = (pPreFrameDataInBytes[index * sizeof(uint32)] << 24) | (pPreFrameDataInBytes[index * sizeof(uint32) + 1] << 16) |
                    (pPreFrameDataInBytes[index * sizeof(uint32) + 2] << 8) | (pPreFrameDataInBytes[index * sizeof(uint32) + 3]);
            }
        }

        if ((pInput->p_post_frame_nalus != nullptr) && (pInput->post_frame_nalus_size > 0))
        {
            const uint8* pDataInBytes = static_cast<const uint8*>(pInput->p_post_frame_nalus);

            uint32 alignedSizeInBytes = AlignValue(pInput->post_frame_nalus_size, sizeof(uint32));
            pPostFrameDataInDwords = static_cast<uint32*>(MEM_ALLOC(alignedSizeInBytes));
            if (pPostFrameDataInDwords == nullptr)
            {
                if (pPreFrameDataInDwords != nullptr)
                {
                    MEM_DEALLOC(pPreFrameDataInDwords);
                }
                ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to allocate memory for post-frame NALU.");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            // Convert to DWORD array in little-endian format
            for (uint32 index = 0; index < alignedSizeInBytes / sizeof(uint32); index++)
            {
                pPostFrameDataInDwords[index] = (pDataInBytes[index * sizeof(uint32)] << 24) | (pDataInBytes[index * sizeof(uint32) + 1] << 16) |
                    (pDataInBytes[index * sizeof(uint32) + 2] << 8) | (pDataInBytes[index * sizeof(uint32) + 3]);
            }
        }
        status = m_pCommandPacker->AddIbParamBitstreamInstruction(pPreFrameDataInDwords, preFrameDataSize, pPostFrameDataInDwords, pInput->post_frame_nalus_size, &sliceHeader,
                                                                  (slicePrefixDataSize > 0) ? slicePrefixData : nullptr, slicePrefixDataSize);

        if (pPreFrameDataInDwords != nullptr)
        {
            MEM_DEALLOC(pPreFrameDataInDwords);
        }
        if ((pInput->p_post_frame_nalus != nullptr) && (pInput->post_frame_nalus_size > 0))
        {
            MEM_DEALLOC(pPostFrameDataInDwords);
        }

        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add direct output NALU IB package for pre-frame NALU.");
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
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add intra-refresh IB package.");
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
        m_pAvcConfig->QueryBitstreamBufferSize(
                m_sessionContextParams.chroma_subsampling,
                m_sessionContextParams.bit_depth,
                AlignValue(alignedPictureWidth, 64),
                AlignValue(alignedPictureHeight, 64),
                bitstreamBufferSize);
    }

    status = m_pCommandPacker->AddIbParamBitstreamBuffer(bitstreamBufferSize, pInput->p_encode_param->bitstream_buffer_obj);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add bitstream buffer IB package.");
        return status;
    }

    struct ReferencePictureIndexRemapInfo
    {
        uint32 remappedReconstructedPictureIndex;
        uint32 remappedList0ReferencePicture0Index;
        uint32 remappedList0ReferencePicture1Index;
        uint32 remappedList1ReferencePicture0Index;
    };
    ReferencePictureIndexRemapInfo remapInfo { InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex, InvalidReconstructedPictureIndex };

    // The command packer interface does not take arrays, but each reference picture requires similar processing.
    // The two arrays make processing using for-loop cleaner.
    // pRemapIndices contains pointers to remapInfo so that the index into referenceInfos can be reused for populating remapInfo.
    uint32* pRemapIndices[MaxL0ReferencePictures + MaxL1ReferencePictures] =
    {
        pInput->p_encode_param->num_list0_reference_pictures > 0 ? &remapInfo.remappedList0ReferencePicture0Index : nullptr,
        pInput->p_encode_param->num_list0_reference_pictures > 1 ? &remapInfo.remappedList0ReferencePicture1Index : nullptr,
        pInput->p_encode_param->num_list1_reference_pictures > 0 ? &remapInfo.remappedList1ReferencePicture0Index : nullptr,
    };
    const mmlib_enc_avc_reference_picture_info* referenceInfos[MaxL0ReferencePictures + MaxL1ReferencePictures] =
    {
            pInput->p_encode_param->num_list0_reference_pictures > 0 ? pInput->p_encode_param->pp_list0_reference_pictures[0] : nullptr,
            pInput->p_encode_param->num_list0_reference_pictures > 1 ? pInput->p_encode_param->pp_list0_reference_pictures[1] : nullptr,
            pInput->p_encode_param->num_list1_reference_pictures > 0 ? pInput->p_encode_param->pp_list1_reference_pictures[0] : nullptr,
    };
    // Track the number of reconstructed pictures used so far. In AOT case, this will be used to determine the remapped index.
    uint32 numReconPics = 0;

    AOTContextInfo aotContextInfo{};

    {
        ReferenceResourceInfo refFrameInfo[MaxNumReconstructedPicturesUsedPerPicture] = {};

        if (pInput->p_encode_param->reconstructed_picture_obj != nullptr)
        {
            refFrameInfo[numReconPics].referencePictureObj = pInput->p_encode_param->reconstructed_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj;
            refFrameInfo[numReconPics].isLongterm = pInput->p_slice_header_param->long_term_reference_flag;

            remapInfo.remappedReconstructedPictureIndex = numReconPics;
            numReconPics++;
        }
        else
        {
            remapInfo.remappedReconstructedPictureIndex = ENC__MAX_NUM_RECONSTRUCTED_PICTURES;
        }

        for (uint32 i = 0; i < MaxL0ReferencePictures + MaxL1ReferencePictures; i++)
        {
            if (referenceInfos[i] != nullptr)
            {
                ASSERT_MESSAGE(numReconPics < MaxNumReconstructedPicturesUsedPerPicture,
                               L"EncAvcEncoder::BuildEncodeCommand(): Too many reference pictures.");
                if ((referenceInfos[i]->reference_picture_obj == nullptr) || (referenceInfos[i]->frame_level_metadata_buffer_obj == nullptr))
                {
                    ASSERT_MESSAGE(referenceInfos[i]->reference_picture_obj != nullptr,
                                   L"EncAvcEncoder::BuildEncodeCommand(): reference picture buffer must be provided for referenceInfos[%d].", i);
                    ASSERT_MESSAGE(referenceInfos[i]->frame_level_metadata_buffer_obj != nullptr,
                                   L"EncAvcEncoder::BuildEncodeCommand(): frame level metadata buffer must be provided for referenceInfos[%d].", i);
                    return MMLIB_STATUS_INVALID_PARAM;
                }
                refFrameInfo[numReconPics].referencePictureObj = referenceInfos[i]->reference_picture_obj;
                refFrameInfo[numReconPics].frameLevelMetadataBufferObj = referenceInfos[i]->frame_level_metadata_buffer_obj;
                refFrameInfo[numReconPics].isLongterm = referenceInfos[i]->is_long_term;
                *pRemapIndices[i] = numReconPics;

                numReconPics++;
            }
        }

        mmlib_enc_encode_context_param encodeContextParam = {};
        encodeContextParam.operation = MMLIB_ENC_OPERATION_AVC;
        encodeContextParam.picture_width = pInput->p_encode_param->picture_width;
        encodeContextParam.picture_height = pInput->p_encode_param->picture_height;
        encodeContextParam.chroma_subsampling = m_sessionContextParams.chroma_subsampling;
        encodeContextParam.bit_depth = m_sessionContextParams.bit_depth;
        encodeContextParam.b_picture_enabled = m_sessionContextParams.b_picture_enabled;
        status = m_pAvcConfig->QueryEncodeContextInfo(&encodeContextParam, &aotContextInfo);

        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to query AOT context info.");
            return status;
        }

        EncodeContextBufferInfoAOT bufferInfo{};
        bufferInfo.numReconstructedPictures = numReconPics;
        bufferInfo.aotContextInfo = aotContextInfo;
        bufferInfo.pRefFrameInfo = refFrameInfo;
        status = m_pCommandPacker->AddIbParamEncodeContextAOT(&bufferInfo, pInput->p_encode_param->session_level_encode_context_buffer_obj, 0);
    }

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add encode context buffer IB package.");
        return status;
    }

    if (pInput->p_encode_param->feedback_buffer_obj != nullptr)
    {
        status = m_pCommandPacker->AddIbParamFeedbackBuffer(pInput->p_encode_param->feedback_buffer_obj,
                                                            pInput->p_encode_param->max_num_slice_outputs);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add feedback buffer IB package.");
            return status;
        }
    }
    else if (pInput->p_encode_param->query_buffer_handle != nullptr)
    {
        status = m_pCommandPacker->AddIbParamVulkanQueryBuffer(pInput->p_encode_param->query_buffer_handle);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Vulkan query buffer IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamReconstructedPicture(pInput->p_encode_param->reconstructed_picture_dump_handle != nullptr,
                                                              pInput->p_encode_param->reconstructed_picture_dump_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add reconstructed picture IB package.");
        return status;
    }

    if (pInput->p_encode_param->reference_picture_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): reference_picture_handle is not supported.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    status = m_pCommandPacker->AddIbParamSearchCenterMapBuffer(pInput->p_encode_param->search_center_map_buffer_obj != nullptr,
                                                               pInput->p_encode_param->search_center_map_buffer_obj,
                                                               pInput->p_encode_param->hint_block_width,
                                                               pInput->p_encode_param->hint_block_height,
                                                               pInput->p_encode_param->hint_z_scan_order);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add search center map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamQpMapBuffer(pInput->p_encode_param->qp_map_type,
                                                  pInput->p_encode_param->qp_map_handle,
                                                  m_pAvcConfig->GetQpMapFormat() == MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK_BUFFER);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add QP map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamEncodeStatisticsBuffer(pInput->p_encode_param->encode_statistics_types, pInput->p_encode_param->encode_statistics_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add statistics buffer IB package.");
        return status;
    }

    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): qp_map_dump_handle is not supported.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    {
        EncCommandPacker::AvcEncodeParameters encodeParams = {};
        encodeParams.pictureType = pInput->p_encode_param->picture_type;
        encodeParams.inputPictureBuffer = pInput->p_encode_param->input_picture_handle;
        encodeParams.worstcaseBitstreamSize = bitstreamBufferSize;
        encodeParams.inputPictureOrderCnt = pInput->p_slice_header_param->picture_order_count;

        encodeParams.reconstructedPictureIndex = remapInfo.remappedReconstructedPictureIndex;
        encodeParams.list0ReferencePicture0Index = remapInfo.remappedList0ReferencePicture0Index;
        if (remapInfo.remappedList0ReferencePicture0Index != InvalidReconstructedPictureIndex)
        {
            encodeParams.list0ReferencePicture0Info = *pInput->p_encode_param->pp_list0_reference_pictures[0];
        }
        encodeParams.list0ReferencePicture1Index = remapInfo.remappedList0ReferencePicture1Index;
        if (remapInfo.remappedList0ReferencePicture1Index != InvalidReconstructedPictureIndex)
        {
            encodeParams.list0ReferencePicture1Info = *pInput->p_encode_param->pp_list0_reference_pictures[1];
        }
        encodeParams.list1ReferencePicture0Index = remapInfo.remappedList1ReferencePicture0Index;
        if (remapInfo.remappedList1ReferencePicture0Index != InvalidReconstructedPictureIndex)
        {
            encodeParams.list1ReferencePicture0Info = *pInput->p_encode_param->pp_list1_reference_pictures[0];
        }
        encodeParams.isReference = pInput->p_slice_header_param->is_reference_flag;
        encodeParams.isLongTermReference = pInput->p_slice_header_param->long_term_reference_flag;
        encodeParams.inputPictureFormat = inputColorPackingFormat;

        status = m_pCommandPacker->AddIbParamAvcEncodeParameter(&encodeParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add encode parameter IB package.");
            return status;
        }
    }

    // TODO: add subregion notification

    status = m_pCommandPacker->AddIbOpEncode();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to add Encode IB package.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAvcEncoder::BuildEncodeCommand(): Failed to finalize command packer.");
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
