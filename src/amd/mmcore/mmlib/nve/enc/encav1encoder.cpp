/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1encoder.cpp
* @brief Contains the implementation for AV1 encoder
***************************************************************************************************
*/

#include "encutility.h"
#include "enccommondefines.h"
#include "nve/nve_enc_fw_if.h"
#include "encav1config.h"
#include "encav1headerencoder.h"
#include "encav1tileconfig.h"
#include "encav1encoder.h"
#include "enccommandpacker.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   IsReferenceProvided
*
*   @brief
*       NVE encode is AOT only, so a reference exists exactly when the caller handed over its
*       picture object. reference_picture_index is a partition-mode field and is not a reliable
*       presence flag here.
*
*   @return
*       bool
*
***************************************************************************************************
*/
static bool IsReferenceProvided(const mmlib_enc_av1_reference_frame_info* pReference)
{
    return (pReference != nullptr) && (pReference->reference_picture_obj != nullptr);
}

/**
***************************************************************************************************
*   EncAv1Encoder::EncAv1Encoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1Encoder::EncAv1Encoder(
    EncUtilClientSettings* pClientSettings,
    EncAv1Config*          pAv1Config           ///< [in] pointer to EncAv1Config class
)
    :
    BaseClass(pClientSettings),
    m_pAv1Config(pAv1Config),
    m_sessionContextParams{},
    m_pCommandPacker(nullptr)
{
}

/**
***************************************************************************************************
*   EncAv1Encoder::~EncAv1Encoder
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1Encoder::~EncAv1Encoder()
{
    if (m_pCommandPacker != nullptr)
    {
        m_pAv1Config->DestroyCommandPacker(m_pCommandPacker);
        m_pCommandPacker = nullptr;
    }
}

/**
***************************************************************************************************
*   EncAv1Encoder::Initialize
*
*   @brief
*       Encode initialization
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::Initialize(
    const mmlib_enc_av1_create_encoder_input* pInput,    ///< [in] pointer to create encoder input struct
    mmlib_enc_av1_create_encoder_output*      pOutput    ///< [out] pointer to create encoder output struct
)
{
    if (pInput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): pInput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_session_context_param == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): pInput->p_session_context_param is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pOutput == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): pOutput is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (m_pAv1Config == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): m_pAv1Config is null pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    if (!m_pAv1Config->IsEncodeSupported())
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): configuration not supported.");
        status = MMLIB_STATUS_UNSUPPORTED;
    }
    else if (pInput->p_session_context_param->enable_preencode ||
             pInput->p_session_context_param->enable_preencode_chroma ||
             pInput->p_session_context_param->enable_two_pass_search_center_mode)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): Preencode/two-pass search center mode is not supported.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_frame_width > m_pAv1Config->GetMaxPictureWidth() ||
             pInput->p_session_context_param->max_frame_width < m_pAv1Config->GetMinPictureWidth())
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): Max frame width is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->max_frame_height > m_pAv1Config->GetMaxPictureHeight() ||
             pInput->p_session_context_param->max_frame_height < m_pAv1Config->GetMinPictureHeight())
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): Max frame height is out of supported range.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else if (pInput->p_session_context_param->enable_alignment_wa != false)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize(): enable_alignment_wa is not supported.");
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    else
    {

        m_sessionContextParams = *pInput->p_session_context_param;

        if (status == MMLIB_STATUS_OK)
        {
            status = m_pAv1Config->CreateCommandPacker(&m_pCommandPacker);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncAv1Encoder::Initialize: Failed to create command packer.");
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
            m_pAv1Config->DestroyCommandPacker(m_pCommandPacker);
            m_pCommandPacker = nullptr;
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncAv1Encoder::AddRateQualityControlIb
*
*   @brief
*       Add rate control IB packages
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::AddRateQualityControlIb(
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
        ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb(): Failed to add layer control IB package.");
        return status;
    }

    // Per session config
    if (pRateQualityConfig->p_session_param != nullptr)
    {
        const mmlib_enc_rate_quality_control_session_param* pSessionParam = pRateQualityConfig->p_session_param;
        status = m_pCommandPacker->AddIbParamRateControlSessionInit(pSessionParam->rate_control_method, pSessionParam->initial_buffer_fullness);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb: Failed to add rate control session init IB package.");
            return status;
        }

        // Create quality params struct with two-pass mode conversion
        mmlib_enc_rate_quality_control_session_param qualityParams = *pSessionParam;
        qualityParams.enable_two_pass_search_center_mode =
            (m_pAv1Config->GetSupportedTwoPassSearchCenterMapModes() == TwoPassSearchCenterMapMode::TwoPassSearchCenterMapMode_None) ?
            false : pSessionParam->enable_two_pass_search_center_mode;

        status = m_pCommandPacker->AddIbParamQualityParams(&qualityParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb: Failed to add quality parameters IB package.");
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
                ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb: Failed to add layer select IB package.");
                return status;
            }

            // Per layer config
            if (perLayerConfigUpdated)
            {
                ASSERT_MESSAGE(pLayerParam->frame_rate_denominator != 0 && pLayerParam->frame_rate_numerator != 0, L"EncAv1Encoder::AddRateQualityControlIb: unexpected frame rate.");

                status = m_pCommandPacker->AddIbParamRateControlLayerInit(pLayerParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb: Failed to add rate control layer init IB package.");
                    return status;
                }
            }

            // Per picture config
            if (perPictureConfigUpdated)
            {
                status = m_pCommandPacker->AddIbParamRateControlPerPictureEx(pPictureParam);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncAv1Encoder::AddRateQualityControlIb: Failed to add rate control per pictureEX IB package.");
                    return status;
                }
            }
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAv1Encoder::BuildRateQualityInitCommand
*
*   @brief
*       Build rate quality init command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::BuildRateQualityInitCommand(
    const mmlib_enc_av1_build_rate_quality_init_command_input* pInput,
    mmlib_enc_av1_build_rate_quality_init_command_output*      pOutput)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }
    if ((pInput->max_num_tile_outputs > 1) && (m_pAv1Config->IsTileOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_tile_outputs == 0)
    {
        ASSERT_MESSAGE(false,
            L"EncAv1Encoder::BuildRateQualityInitCommand(): max_num_tile_outputs must be > 0",
            pInput->max_num_tile_outputs);
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->max_num_temporal_layers > m_pAv1Config->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    ASSERT_MESSAGE(pOutput->p_cmd_buffer != nullptr, L"EncAv1Encoder::BuildRateQualityInitCommand(): pOutput->p_cmd_buffer is nullptr. ");
    ASSERT_MESSAGE(pInput->encode_software_context_buffer_obj != nullptr, L"EncAv1Encoder::BuildRateQualityInitCommand(): pInput->encode_software_context_buffer_obj is nullptr. ");

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    mmlib_status status = m_pCommandPacker->AddIbSessionPackage(pInput->encode_software_context_buffer_obj,
                                                                pInput->initialize);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(0, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 frameWidth = pInput->frame_width;
    uint32 frameHeight = pInput->frame_height;
    uint32 alignedFrameWidth = AlignValue(frameWidth, m_pAv1Config->GetPictureWidthAlignment());
    uint32 alignedFrameHeight = AlignValue(frameHeight, m_pAv1Config->GetPictureHeightAlignment());

    EncCommandPacker::SessionInit sessionInit = {};
    sessionInit.alignedPictureWidth = alignedFrameWidth;
    sessionInit.alignedPictureHeight = alignedFrameHeight;
    sessionInit.pictureWidth = frameWidth;
    sessionInit.pictureHeight = frameHeight;
    sessionInit.paddingWidth = alignedFrameWidth - frameWidth;
    sessionInit.paddingHeight = alignedFrameHeight - frameHeight;
    sessionInit.chromaSubSampling = m_sessionContextParams.chroma_subsampling;
    sessionInit.bitDepth = m_sessionContextParams.bit_depth;
    sessionInit.sliceOutputEnabled = pInput->max_num_tile_outputs > 1;
    sessionInit.displayRemote = m_sessionContextParams.usage == MMLIB_ENC_USAGE_DISPLAY_REMOTE;
    sessionInit.enableSliceInfo = false;
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to add session init IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to add quality preset IB package.");
            return status;
        }
    }

    status = AddRateQualityControlIb(pInput->p_rate_quality_control_config, pInput->max_num_temporal_layers);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to add rate quality control IB packages.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildRateQualityInitCommand(): Failed to finalize task info IB package.");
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
*   EncAv1Encoder::GetHwReferenceFrames
*
*   @brief
*       Get the pair of references programmed to firmware, with the same reference validity as
*       passed to AddIbParamAv1EncodeParameter(). Unused entries are Av1InvalidHwReferenceFrame.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1Encoder::GetHwReferenceFrames(
    const mmlib_enc_av1_build_encode_command_input* pInput,             ///< [in]  encode command input
    uint32*                                         pHwReferenceFrames  ///< [out] Av1NumHwReferenceFrames entries
) const
{
    uint32 referenceFrameIndex[static_cast<uint32>(Av1ReferenceFrame::Max)];
    for (uint32 i = 0; i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
    {
        referenceFrameIndex[i] = IsReferenceProvided(pInput->p_encode_param->references[i]) ?
                                 i :
                                 InvalidReconstructedPictureIndex;
    }

    EncCommandPacker::SelectAv1HwReferenceFrames(m_pClientSettings,
                                                 referenceFrameIndex,
                                                 pInput->p_uncompressed_header_param->primary_reference_frame,
                                                 pHwReferenceFrames);
}

/**
***************************************************************************************************
*   EncAv1Encoder::GetSkipModePresent
*
*   @brief
*       Get the skip_mode_present value to encode. It is kept only when skip mode is allowed per
*       AV1 spec 5.9.22 and the firmware reference pair is SkipModeFrame[]. With header coding
*       disabled the client's value is used whenever two references are provided.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Encoder::GetSkipModePresent(
    const mmlib_enc_av1_build_encode_command_input* pInput     ///< [in] encode command input
) const
{
    const mmlib_enc_av1_uncompressed_header_param* pHeader = pInput->p_uncompressed_header_param;

    if (!pHeader->skip_mode_present)
    {
        return false;
    }

    // The header is written outside mmlib, which cannot see how it coded skip_mode_present; follow
    // the client. Without a second reference firmware has no pair for skip mode, so it is cleared.
    if (pInput->p_encode_param->disable_header_coding)
    {
        uint32 numValidReferences = 0;
        for (uint32 i = static_cast<uint32>(Av1ReferenceFrame::Last); i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
        {
            if (IsReferenceProvided(pInput->p_encode_param->references[i]))
            {
                numValidReferences++;
            }
        }

        return (numValidReferences >= 2);
    }

    bool frameIsIntra = (pHeader->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME) || (pHeader->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME);
    uint32 skipModeFrames[EncAv1HeaderEncoder::Av1NumSkipModeFrames] = {};
    bool skipModeAllowed = EncAv1HeaderEncoder::GetSkipModeFrames(frameIsIntra,
                                                                  pHeader->reference_select == MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND,
                                                                  pInput->p_sequence_header_param->enable_order_hint,
                                                                  pInput->p_sequence_header_param->order_hint_bits_minus1 + 1,
                                                                  pHeader->order_hint,
                                                                  pHeader->ref_frame_idx,
                                                                  pHeader->ref_order_hint,
                                                                  skipModeFrames);

    if (!skipModeAllowed)
    {
        return false;
    }

    // Skip mode is a compound prediction mode; the firmware needs a pair of references for it
    if (!m_pAv1Config->IsCompoundSupported())
    {
        return false;
    }

    uint32 hwReferenceFrames[EncCommandPacker::Av1NumHwReferenceFrames] = {};
    GetHwReferenceFrames(pInput, hwReferenceFrames);

    static_assert(EncCommandPacker::Av1NumHwReferenceFrames == EncAv1HeaderEncoder::Av1NumSkipModeFrames,
                  "Skip mode uses exactly the firmware reference pair");
    return (hwReferenceFrames[0] == skipModeFrames[0]) && (hwReferenceFrames[1] == skipModeFrames[1]);
}

/**
***************************************************************************************************
*   EncAv1Encoder::BuildEncodeCommand
*
*   @brief
*       Build encode command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::BuildEncodeCommand(
    EncAv1HeaderEncoder*                            pHeaderEncoder,
    const mmlib_enc_av1_build_encode_command_input* pInput,
    mmlib_enc_av1_build_encode_command_output*      pOutput)
{
    if (m_pCommandPacker == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Command packer is nullptr.");
        return MMLIB_STATUS_FAIL;
    }

    if (pInput == nullptr || pOutput == nullptr)
    {
        ASSERT_MESSAGE(pInput != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput is nullptr.");
        ASSERT_MESSAGE(pOutput != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pOutput is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_encode_param->max_num_tile_outputs > 1) && (m_pAv1Config->IsTileOutputSupported() == false))
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Max number of tile outputs exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->max_num_tile_outputs == 0)
    {
        ASSERT_MESSAGE(false,
            L"EncAv1Encoder::BuildEncodeCommand(): max_num_tile_outputs must be > 0",
            pInput->p_encode_param->max_num_tile_outputs);
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if ((pInput->p_uncompressed_header_param == nullptr) ||
        (pInput->p_sequence_header_param == nullptr))
    {
        ASSERT_MESSAGE(pInput->p_uncompressed_header_param != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_uncompressed_header_param is nullptr.");
        ASSERT_MESSAGE(pInput->p_sequence_header_param != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_sequence_header_param is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (!pInput->p_encode_param->disable_header_coding && (pHeaderEncoder == nullptr))
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): pHeaderEncoder is nullptr while header coding is enabled.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    // Check if handles are valid
    if ((pInput->p_encode_param->bitstream_buffer_obj == nullptr) ||
        ((pInput->p_encode_param->feedback_buffer_obj == nullptr) && (pInput->p_encode_param->query_buffer_handle == nullptr)) ||
        ((pInput->p_encode_param->feedback_buffer_obj != nullptr) && (pInput->p_encode_param->query_buffer_handle != nullptr)) ||
        (pInput->p_encode_param->encode_software_context_buffer_obj == nullptr) ||
        (pInput->p_encode_param->cdf_default_tables_data_buffer_obj == nullptr) ||
        (pInput->p_encode_param->input_picture_handle == nullptr) ||
        (pInput->p_encode_param->session_level_encode_context_buffer_obj == nullptr) ||
        ((pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj == nullptr) !=
         (pInput->p_encode_param->reconstructed_picture_obj == nullptr)) ||
        ((pInput->p_pre_frame_obus == nullptr) && (pInput->pre_frame_obus_size != 0)) ||
        ((pInput->p_post_frame_obus == nullptr) && (pInput->post_frame_obus_size != 0)))
    {
        ASSERT_MESSAGE(pInput->p_encode_param->bitstream_buffer_obj != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param->bitstream_buffer_obj is nullptr.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj == nullptr) && (pInput->p_encode_param->query_buffer_handle == nullptr)),
                       L"EncAv1Encoder::BuildEncodeCommand(): must provide either feedback_buffer_obj or query_buffer_handle.");
        ASSERT_MESSAGE(!((pInput->p_encode_param->feedback_buffer_obj != nullptr) && (pInput->p_encode_param->query_buffer_handle != nullptr)),
                       L"EncAv1Encoder::BuildEncodeCommand(): cannot provide both feedback_buffer_obj and query_buffer_handle.");
        ASSERT_MESSAGE(pInput->p_encode_param->encode_software_context_buffer_obj != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param->encode_software_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->cdf_default_tables_data_buffer_obj != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param->cdf_default_tables_data_buffer_obj is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->input_picture_handle != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param->input_picture_handle is nullptr.");
        ASSERT_MESSAGE(pInput->p_encode_param->session_level_encode_context_buffer_obj != nullptr, L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_encode_param->session_level_encode_context_buffer_obj is nullptr.");
        ASSERT_MESSAGE(((pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj == nullptr) ==
                        (pInput->p_encode_param->reconstructed_picture_obj == nullptr)),
                       L"EncAv1Encoder::BuildEncodeCommand(): reconstructed picture and its metadata buffer must both be provided, or both omitted.");
        ASSERT_MESSAGE((pInput->p_pre_frame_obus != nullptr) || (pInput->pre_frame_obus_size == 0),
                       L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_pre_frame_obus is nullptr.");
        ASSERT_MESSAGE((pInput->p_post_frame_obus != nullptr) || (pInput->post_frame_obus_size == 0),
                       L"EncAv1Encoder::BuildEncodeCommand(): pInput->p_post_frame_obus is nullptr.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pInput->p_encode_param->p_color_format_conversion_param != nullptr)
    {
        // NVE Encode does not support format conversion.
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Invalid color format conversion param.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Invalid qp_map_dump_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    for (uint32 i = 0; i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
    {
        if (pInput->p_encode_param->references_first_pass[i] != nullptr)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Invalid references_first_pass at index %d",
                i);
            return MMLIB_STATUS_INVALID_PARAM;
        }
    }
    if (pInput->p_encode_param->reconstructed_picture_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Invalid reconstructed_picture_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->reconstructed_picture_metadata_buffer_first_pass_obj != nullptr)
    {
        ASSERT_MESSAGE(false,
            L"EncAv1Encoder::BuildEncodeCommand(): Invalid reconstructed_picture_metadata_buffer_first_pass_obj");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (pInput->p_encode_param->intra_bc_map_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Invalid intra_bc_map_handle");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    // cdef_uv_pri_strength / cdef_uv_sec_strength are ignored: NVE has no chroma CDEF. Firmware signals
    // UV strengths of 0 in the frame header.
    if (pInput->p_encode_param->max_num_temporal_layers > m_pAv1Config->GetMaxSupportedTemporalLayers())
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Max number of temporal layers exceeds supported limit.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_cmd_patch_info patchInfoList[MaxNumEncodeCommandPatchEntries]{};
    m_pCommandPacker->ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    mmlib_status status = m_pCommandPacker->AddIbSessionPackage(pInput->p_encode_param->encode_software_context_buffer_obj,
                                                                pInput->p_encode_param->initialize);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add session IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbTaskInfoPackage(pInput->p_encode_param->task_id,
                                                    pInput->p_encode_param->feedback_buffer_obj != nullptr ?
                                                    pInput->p_encode_param->max_num_tile_outputs : 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add task info IB package.");
        return status;
    }

    uint32 frameWidth = pInput->p_encode_param->frame_width;
    uint32 frameHeight = pInput->p_encode_param->frame_height;
    uint32 alignedFrameWidth = AlignValue(frameWidth, m_pAv1Config->GetPictureWidthAlignment());
    uint32 alignedFrameHeight = AlignValue(frameHeight, m_pAv1Config->GetPictureHeightAlignment());

    EncCommandPacker::SessionInit sessionInit = {};
    sessionInit.alignedPictureWidth = alignedFrameWidth;
    sessionInit.alignedPictureHeight = alignedFrameHeight;
    sessionInit.pictureWidth = frameWidth;
    sessionInit.pictureHeight = frameHeight;
    sessionInit.paddingWidth = alignedFrameWidth - frameWidth;
    sessionInit.paddingHeight = alignedFrameHeight - frameHeight;
    sessionInit.chromaSubSampling = m_sessionContextParams.chroma_subsampling;
    sessionInit.bitDepth = m_sessionContextParams.bit_depth;
    sessionInit.sliceOutputEnabled = pInput->p_encode_param->max_num_tile_outputs > 1;
    sessionInit.displayRemote = m_sessionContextParams.usage == MMLIB_ENC_USAGE_DISPLAY_REMOTE;
    sessionInit.enableSliceInfo = false;
    status = m_pCommandPacker->AddIbParamSessionInit(&sessionInit);

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add session init IB package.");
        return status;
    }

    EncAv1HeaderEncoder::FrameLevelParams frameHeader = {};
    if (m_pAv1Config->IsTileConfigSupported())
    {
        uint32 frameWidthInSBs = (alignedFrameWidth + Av1SBWidth - 1) / Av1SBWidth;
        uint32 frameHeightInSBs = (alignedFrameHeight + Av1SBHeight - 1) / Av1SBHeight;

        if ((pInput->p_encode_param->num_tile_cols == 0) ||
            (pInput->p_encode_param->num_tile_cols > m_pAv1Config->GetMaxTileCols()))
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): num_tile_cols exceeds the supported tile column count.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        if ((pInput->p_encode_param->num_tile_rows == 0) ||
            (pInput->p_encode_param->num_tile_rows > m_pAv1Config->GetMaxTileRows()))
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): num_tile_rows exceeds the supported tile row count.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        TileConfigParams tileConfigParams;
        EncAv1TileConfig tileConfigObj(GetClientSettings(), frameWidthInSBs, frameHeightInSBs);
        EncCommandPacker::Av1TileConfig tileConfig = {};
        tileConfigParams.numTileCols = pInput->p_encode_param->num_tile_cols;
        tileConfigParams.numTileRows = pInput->p_encode_param->num_tile_rows;
        tileConfigObj.GetTileConfigParams(tileConfigParams);

        tileConfig.numTileCols = pInput->p_encode_param->num_tile_cols;
        tileConfig.numTileRows = pInput->p_encode_param->num_tile_rows;
        frameHeader.numTileCols = tileConfig.numTileCols;
        frameHeader.numTileRows = tileConfig.numTileRows;
        frameHeader.uniformTileSpacing = tileConfigParams.bUniformTileSpacing;
        frameHeader.tileSizeBytes = m_pAv1Config->GetTileSizeBytes();
        for (uint32 i = 0; i < tileConfig.numTileCols; i++)
        {
            tileConfig.tileWidth[i] = tileConfigParams.tileWidth[i];
            frameHeader.tileWidth[i] = tileConfig.tileWidth[i];
        }

        for (uint32 i = 0; i < tileConfig.numTileRows; i++)
        {
            tileConfig.tileHeight[i] = tileConfigParams.tileHeight[i];
            frameHeader.tileHeight[i] = tileConfig.tileHeight[i];
        }

        if (m_sessionContextParams.enable_tile_obu)    // code OBU_TILE_GROUP per tile
        {
            tileConfig.numTileGroups = tileConfig.numTileCols * tileConfig.numTileRows;

            for (uint32 j = 0; j < tileConfig.numTileRows; j++)
            {
                for (uint32 i = 0; i < tileConfig.numTileCols; i++)
                {
                    uint32 k = tileConfig.numTileCols * j + i;
                    tileConfig.tileGroups[k].start = k;
                    tileConfig.tileGroups[k].end = k;
                }
            }
        }
        else    // code OBU_FRAME including all tiles
        {
            tileConfig.numTileGroups = 1;
            tileConfig.tileGroups[0].start = 0;
            tileConfig.tileGroups[0].end = tileConfig.numTileCols * tileConfig.numTileRows - 1;
        }

        tileConfig.contextUpdateTileIdMode = Av1ContextUpdateTileIdMode::Av1ContextUpdateTileIdMode_Default;
        tileConfig.contextUpdateTileId = pInput->p_encode_param->context_update_tile_id;
        tileConfig.tileSizeBytes = m_pAv1Config->GetTileSizeBytes();

        status = m_pCommandPacker->AddIbParamAv1TileConfig(tileConfig);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Av1 TileConfig IB package.");
            return status;
        }
    }

    bool supportIntraBc = (m_pAv1Config->GetIntraBcSupport() == Av1IntraBcCapsMode::Av1IntraBcCapsMode_Support_Without_Map);
    bool allowIntraBc = supportIntraBc &&
                        (pInput->p_uncompressed_header_param->allow_intra_bc) &&
                        ((pInput->p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME) ||
                         (pInput->p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME));

    // Use GetSkipModePresent() in the frame header, which also drives disallow_skip_mode below
    mmlib_enc_av1_uncompressed_header_param uncompressedHeaderParam = *pInput->p_uncompressed_header_param;
    uncompressedHeaderParam.skip_mode_present = GetSkipModePresent(pInput);

    if (pHeaderEncoder != nullptr)
    {
        Av1ObuInstructions obuInstructions = {};
        // Set pointers to mmlib structures
        frameHeader.p_uncompressed_header_param = &uncompressedHeaderParam;
        frameHeader.p_encode_param = pInput->p_encode_param;

        // Set derived/computed fields
        frameHeader.isObuFrame = !m_sessionContextParams.enable_tile_obu;
        frameHeader.suppressObuFrameHeader = false;
        frameHeader.allowIntraBc = allowIntraBc;
        frameHeader.enableChromaDeltaQ = m_pAv1Config->IsChromaDeltaQSupported();
        frameHeader.enableTileConfiguration = m_pAv1Config->IsTileConfigSupported();
        frameHeader.enableAutoSegmentation = true; // for NVE, this should always be true

        status = pHeaderEncoder->GenerateObuInstructions(*pInput->p_sequence_header_param,
                                                         frameHeader,
                                                         static_cast<uint8*>(pInput->p_pre_frame_obus),
                                                         pInput->pre_frame_obus_size,
                                                         static_cast<uint8*>(pInput->p_post_frame_obus),
                                                         pInput->post_frame_obus_size,
                                                         &obuInstructions);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to GenerateObuInstructions.");
            return status;
        }

        if (pInput->p_show_existing_frame_param != nullptr)
        {
            Av1ObuInstructions obuInstructionsNext = {};

            // For show_existing_frame, create a modified uncompressed_header with the override values
            mmlib_enc_av1_uncompressed_header_param modifiedHeader = uncompressedHeaderParam;
            modifiedHeader.code_obu_td = pInput->p_show_existing_frame_param->code_obu_td;
            modifiedHeader.frame_to_show_map_idx = pInput->p_show_existing_frame_param->frame_to_show_map_idx;
            modifiedHeader.display_frame_id = pInput->p_show_existing_frame_param->display_frame_id;
            modifiedHeader.frame_type = MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME;
            frameHeader.p_uncompressed_header_param = &modifiedHeader;
            status = pHeaderEncoder->GenerateObuInstructions(*pInput->p_sequence_header_param,
                                                             frameHeader,
                                                             nullptr,
                                                             0,
                                                             nullptr,
                                                             0,
                                                             &obuInstructionsNext);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to GenerateObuInstructions for show existing frame.");
                return status;
            }

            status = pHeaderEncoder->CombineObuInstructions(&obuInstructions, obuInstructionsNext);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to CombineObuInstructions.");
                return status;
            }
        }

        status = m_pCommandPacker->AddIbParamAv1BitstreamInstruction(obuInstructions);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Av1 BitstreamInstruction IB package.");
            return status;
        }
    }

    {
        EncCommandPacker::Av1SpecMisc specMisc = {};

        bool allowScreenContentTools = pInput->p_uncompressed_header_param->allow_screen_content_tools;
        if (pInput->p_sequence_header_param->force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE)
        {
            allowScreenContentTools = false;
        }
        else if (pInput->p_sequence_header_param->force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_ENABLE)
        {
            allowScreenContentTools = true;
        }

        bool disableScreenContentTools = pInput->p_sequence_header_param->force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE ? true : false;
        mmlib_enc_av1_force_integer_mv sequenceForceIntegerMv = disableScreenContentTools ? MMLIB_ENC_AV1_FORCE_INTEGER_MV_SELECT : pInput->p_sequence_header_param->force_integer_mv;
        bool forceIntegerMv = pInput->p_uncompressed_header_param->force_integer_mv;
        if ((sequenceForceIntegerMv == MMLIB_ENC_AV1_FORCE_INTEGER_MV_DISABLE) || !allowScreenContentTools)
        {
            forceIntegerMv = false;
        }
        else if (sequenceForceIntegerMv == MMLIB_ENC_AV1_FORCE_INTEGER_MV_ENABLE)
        {
            forceIntegerMv = true;
        }

        if (allowScreenContentTools)
        {
            specMisc.enablePaletteMode = pInput->p_encode_param->enable_palette_encoding;
            specMisc.motionVectorPrecision = forceIntegerMv ? Av1MotionVectorPrecision::ForceIntegerMotionVector :
                (pInput->p_uncompressed_header_param->allow_high_precision_mv ? Av1MotionVectorPrecision::AllowHighPrecision : Av1MotionVectorPrecision::DisallowHighPrecision);
            specMisc.enableScreenContentAutoDetection = pInput->p_encode_param->enable_screen_content_auto_detection;
            specMisc.screenContentFramePercThreshold = pInput->p_encode_param->screen_content_frame_perc_threshold;
        }
        else
        {
            specMisc.motionVectorPrecision = pInput->p_uncompressed_header_param->allow_high_precision_mv ? Av1MotionVectorPrecision::AllowHighPrecision : Av1MotionVectorPrecision::DisallowHighPrecision;
        }
        specMisc.cdefMode = pInput->p_sequence_header_param->enable_cdef ? Av1CdefMode::EnableDefault : Av1CdefMode::Disable;
        if ((pInput->p_sequence_header_param->enable_cdef) &&
            (pInput->p_uncompressed_header_param->enable_cdef_explicit_settings == true))
        {
            specMisc.cdefMode = Av1CdefMode::EnableExplicit;
        }
        specMisc.disableCdfUpdate = pInput->p_uncompressed_header_param->disable_cdf_update;
        specMisc.disableFrameEndUpdateCdf = pInput->p_uncompressed_header_param->disable_frame_end_update_cdf;
        specMisc.disallowSkipMode = !uncompressedHeaderParam.skip_mode_present;
        specMisc.numTilesPerPicture = pInput->p_encode_param->num_tile_cols * pInput->p_encode_param->num_tile_rows;
        specMisc.tileRowStart = 0xFFFFFFFF; // hardcode to 0xFFFFFFFF for disabling split frame
        specMisc.tileRowEnd = 0xFFFFFFFF; // hardcode to 0xFFFFFFFF for disabling split frame
        specMisc.deltaQYDc = pInput->p_uncompressed_header_param->y_dc_delta_q;
        specMisc.deltaQUDc = pInput->p_uncompressed_header_param->u_dc_delta_q;
        specMisc.deltaQUAc = pInput->p_uncompressed_header_param->u_ac_delta_q;
        specMisc.deltaQVDc = pInput->p_uncompressed_header_param->v_dc_delta_q;
        specMisc.deltaQVAc = pInput->p_uncompressed_header_param->v_ac_delta_q;
        specMisc.allowIntraBc = allowIntraBc;
        specMisc.useRefFrameMvs = pInput->p_uncompressed_header_param->use_ref_frame_mvs;

        status = m_pCommandPacker->AddIbParamAv1SpecMisc(specMisc);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Av1 SpecMisc IB package.");
            return status;
        }
    }

    if (((pInput->p_sequence_header_param->enable_cdef) &&
         (pInput->p_uncompressed_header_param->enable_cdef_explicit_settings == true)) ||
        (pInput->p_uncompressed_header_param->input_loop_filter_param_enabled))
    {
        EncCommandPacker::Av1SpecMiscInst specMiscInst = {};
        specMiscInst.cdefDampingMinus3 = pInput->p_uncompressed_header_param->cdef_damping_minus3;
        for (uint32 i = 0; i < Av1CdefMaxStrengths; i++)
        {
            specMiscInst.cdefYPriStrength[i] = pInput->p_uncompressed_header_param->cdef_y_pri_strength[i];
            specMiscInst.cdefYSecStrength[i] = pInput->p_uncompressed_header_param->cdef_y_sec_strength[i];
        }
        specMiscInst.inputLoopFilterParamEnabled = pInput->p_uncompressed_header_param->input_loop_filter_param_enabled;
        specMiscInst.loopFilterLevel[0] = pInput->p_uncompressed_header_param->loop_filter_level[0];
        specMiscInst.loopFilterLevel[1] = pInput->p_uncompressed_header_param->loop_filter_level[1];
        specMiscInst.loopFilterLevel[2] = pInput->p_uncompressed_header_param->loop_filter_level[2];
        specMiscInst.loopFilterLevel[3] = pInput->p_uncompressed_header_param->loop_filter_level[3];
        specMiscInst.loopFilterSharpness = pInput->p_uncompressed_header_param->loop_filter_sharpness;
        specMiscInst.interpolationFilterMode = pInput->p_uncompressed_header_param->interpolation_filter;

        status = m_pCommandPacker->AddIbParamAv1SpecMiscInst(specMiscInst);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Av1 SpecMisc IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamEncodeLatency(pInput->p_encode_param->encode_latency);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add encode latency IB package.");
        return status;
    }

    // Preset is independently updateable between pictures; NOT_SET retains firmware state.
    if (pInput->p_encode_param->speed_quality_preset != MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET)
    {
        status = m_pCommandPacker->AddIbOpSetPreset(pInput->p_encode_param->speed_quality_preset);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add quality preset IB package.");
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
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add rate control IB packages.");
            return status;
        }
    }

    // Add IB packages for current picture

    status = m_pCommandPacker->AddIbParamLayerSelect(pInput->p_encode_param->temporal_layer_index);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add layer select IB package.");
        return status;
    }

    {
        IntraRefresh intraRefresh = {};
        intraRefresh.operateMode = pInput->p_encode_param->intra_refresh_mode;
        intraRefresh.offset = pInput->p_encode_param->intra_refresh_offset;
        intraRefresh.regionSize = pInput->p_encode_param->intra_refresh_size;
        status = m_pCommandPacker->AddIbParamIntraRefresh(&intraRefresh);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add intra-refresh IB package.");
            return status;
        }
    }

    // The frame header names primary_reference_frame as the source of this frame's CDFs. If that
    // reference was not provided, the firmware has nothing to load them from, and the default CDF
    // table is only patched when it was asked for, so it would read the default table at address
    // zero. Using the default table instead would disagree with the header, so refuse the frame.
    const uint32 primaryReferenceFrame =
        static_cast<uint32>(pInput->p_uncompressed_header_param->primary_reference_frame);

    if ((primaryReferenceFrame != static_cast<uint32>(MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID)) &&
        ((primaryReferenceFrame >= static_cast<uint32>(MMLIB_ENC_AV1_REFERENCE_FRAME_MAX)) ||
         !IsReferenceProvided(pInput->p_encode_param->references[primaryReferenceFrame])))
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): primary_reference_frame %u was not provided.",
                       primaryReferenceFrame);
        return MMLIB_STATUS_INVALID_PARAM;
    }

    {
        EncCommandPacker::Av1CdfDefaultTableParameters cdfDefaultTableParam = {};
        cdfDefaultTableParam.useCdfDefaultTable = (pInput->p_uncompressed_header_param->primary_reference_frame == MMLIB_ENC_AV1_REFERENCE_FRAME_INVALID);
        status = m_pCommandPacker->AddIbParamCdfDefaultTableParameter(&cdfDefaultTableParam, pInput->p_encode_param->cdf_default_tables_data_buffer_obj);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Cdf default table IB package.");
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
        m_pAv1Config->QueryBitstreamBufferSize(
                m_sessionContextParams.chroma_subsampling,
                m_sessionContextParams.bit_depth,
                AlignValue(alignedFrameWidth, 64),
                AlignValue(alignedFrameHeight, 64),
                bitstreamBufferSize);
    }

    status = m_pCommandPacker->AddIbParamBitstreamBuffer(bitstreamBufferSize, pInput->p_encode_param->bitstream_buffer_obj);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add bitstream buffer IB package.");
        return status;
    }

    uint32 remappedReferenceFrameIndex[static_cast<uint32>(Av1ReferenceFrame::Max)];
    MemSet(remappedReferenceFrameIndex, InvalidReconstructedPictureIndex, sizeof(remappedReferenceFrameIndex));

    AOTContextInfo aotContextInfo{};

    const bool hasReconstructedPicture = (pInput->p_encode_param->reconstructed_picture_obj != nullptr);

    {
        // Cur/REF0/REF1
        ReferenceResourceInfo refFrameInfo[MaxNumReconstructedPicturesUsedPerPicture] = {};
        uint32 numReconPics = 0;

        if (hasReconstructedPicture)
        {
            refFrameInfo[numReconPics].referencePictureObj = pInput->p_encode_param->reconstructed_picture_obj;
            refFrameInfo[numReconPics].frameLevelMetadataBufferObj = pInput->p_encode_param->reconstructed_picture_metadata_buffer_obj;

            numReconPics++;
        }

        for (uint32 i = static_cast<uint32>(Av1ReferenceFrame::Last); i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
        {
            if (IsReferenceProvided(pInput->p_encode_param->references[i]))
            {
                if (numReconPics >= MaxNumReconstructedPicturesUsedPerPicture)
                {
                    ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): more references than the %u reconstructed pictures a frame can use.",
                                   MaxNumReconstructedPicturesUsedPerPicture);
                    return MMLIB_STATUS_INVALID_PARAM;
                }

                if ((pInput->p_encode_param->references[i]->reference_picture_obj == nullptr) ||
                    (pInput->p_encode_param->references[i]->frame_level_metadata_buffer_obj == nullptr))
                {
                    ASSERT_MESSAGE(pInput->p_encode_param->references[i]->reference_picture_obj != nullptr,
                                   L"EncAv1Encoder::BuildEncodeCommand(): reference picture buffer must be provided for references[%d].", i);
                    ASSERT_MESSAGE(pInput->p_encode_param->references[i]->frame_level_metadata_buffer_obj != nullptr,
                                   L"EncAv1Encoder::BuildEncodeCommand(): frame level metadata buffer must be provided for references[%d].", i);
                    return MMLIB_STATUS_INVALID_PARAM;
                }
                refFrameInfo[numReconPics].referencePictureObj = pInput->p_encode_param->references[i]->reference_picture_obj;
                refFrameInfo[numReconPics].frameLevelMetadataBufferObj = pInput->p_encode_param->references[i]->frame_level_metadata_buffer_obj;

                remappedReferenceFrameIndex[i] = numReconPics;
                numReconPics++;
            }
        }

        mmlib_enc_encode_context_param encodeContextParam = {};
        encodeContextParam.operation = MMLIB_ENC_OPERATION_AV1;
        encodeContextParam.picture_width = frameWidth;
        encodeContextParam.picture_height = frameHeight;
        encodeContextParam.chroma_subsampling = m_sessionContextParams.chroma_subsampling;
        encodeContextParam.bit_depth = m_sessionContextParams.bit_depth;
        encodeContextParam.b_picture_enabled = false;
        status = m_pAv1Config->QueryEncodeContextInfo(&encodeContextParam, &aotContextInfo);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to query AOT context info.");
            return status;
        }

        EncodeContextBufferInfoAOT bufferInfo = {};
        bufferInfo.numReconstructedPictures = numReconPics;
        bufferInfo.aotContextInfo = aotContextInfo;
        bufferInfo.pRefFrameInfo = refFrameInfo;
        status = m_pCommandPacker->AddIbParamEncodeContextAOT(&bufferInfo, pInput->p_encode_param->session_level_encode_context_buffer_obj, 0);
    }

    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add encode context buffer IB package.");
        return status;
    }

    if (pInput->p_encode_param->feedback_buffer_obj != nullptr)
    {
        status = m_pCommandPacker->AddIbParamFeedbackBuffer(pInput->p_encode_param->feedback_buffer_obj,
                                                            pInput->p_encode_param->max_num_tile_outputs);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add feedback buffer IB package.");
            return status;
        }
    }
    else if (pInput->p_encode_param->query_buffer_handle != nullptr)
    {
        status = m_pCommandPacker->AddIbParamVulkanQueryBuffer(pInput->p_encode_param->query_buffer_handle);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add Vulkan query buffer IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbParamReconstructedPicture(pInput->p_encode_param->reconstructed_picture_dump_handle != nullptr,
                                                              pInput->p_encode_param->reconstructed_picture_dump_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add reconstructed picture IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamSearchCenterMapBuffer(pInput->p_encode_param->search_center_map_buffer_obj != nullptr,
                                                               pInput->p_encode_param->search_center_map_buffer_obj,
                                                               pInput->p_encode_param->hint_block_width,
                                                               pInput->p_encode_param->hint_block_height,
                                                               pInput->p_encode_param->hint_z_scan_order);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add search center map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamQpMapBuffer(pInput->p_encode_param->qp_map_type,
                                                  pInput->p_encode_param->qp_map_handle,
                                                  m_pAv1Config->GetQpMapFormat() == MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK_BUFFER);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add qp map buffer IB package.");
        return status;
    }

    status = m_pCommandPacker->AddIbParamEncodeStatisticsBuffer(pInput->p_encode_param->encode_statistics_types, pInput->p_encode_param->encode_statistics_handle);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add statistics buffer IB package.");
        return status;
    }

    if (pInput->p_encode_param->qp_map_dump_handle != nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add block QP dump buffer IB package.");
        return status;
    }

    {
        EncCommandPacker::Av1EncodeParameters av1EncodeParams = {};
        av1EncodeParams.frameType = pInput->p_uncompressed_header_param->frame_type;
        av1EncodeParams.isReference = pInput->p_encode_param->is_reference;
        av1EncodeParams.inputFrameBuffer = pInput->p_encode_param->input_picture_handle;
        av1EncodeParams.worstcaseBitstreamSize = bitstreamBufferSize;
        MemSet(av1EncodeParams.referenceFrameIndex, InvalidReconstructedPictureIndex, sizeof(av1EncodeParams.referenceFrameIndex));

        {
            for (uint32 i = static_cast<uint32>(Av1ReferenceFrame::Last); i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
            {
                av1EncodeParams.referenceFrameIndex[i] = remappedReferenceFrameIndex[i];
            }
            av1EncodeParams.reconstructedFrameIndex =
                hasReconstructedPicture ? 0 : ENC__MAX_NUM_RECONSTRUCTED_PICTURES;
            av1EncodeParams.primaryReferenceFrame = pInput->p_uncompressed_header_param->primary_reference_frame;
            av1EncodeParams.allowCompound = pInput->p_uncompressed_header_param->reference_select == MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND;
        }
        av1EncodeParams.inputPictureFormat = inputColorPackingFormat;
        av1EncodeParams.currentOrderHint = pInput->p_uncompressed_header_param->order_hint;
        av1EncodeParams.orderHintBits = pInput->p_sequence_header_param->enable_order_hint ?
                                        (pInput->p_sequence_header_param->order_hint_bits_minus1 + 1) : MaxOrderHintBits;

        status = m_pCommandPacker->AddIbParamAv1EncodeParameter(&av1EncodeParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add encode parameters IB package.");
            return status;
        }
    }

    // if (false) // TODO to add subregion notification
    // {
    //     status = m_pCommandPacker->AddIbSubregionNotificationPackage(&pInput->p_encode_param->sub_region_notification_params);
    //     if (status != MMLIB_STATUS_OK)
    //     {
    //         ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add subregion notification IB package.");
    //         return status;
    //     }
    // }

    if (pInput->p_encode_param->disable_header_coding)
    {
        D3d12EncodeParams d3d12EncodeParams = {};
        for (uint32 i = static_cast<uint32>(Av1ReferenceFrame::Last); i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
        {
            d3d12EncodeParams.av1_referenceIndices[i] = pInput->p_uncompressed_header_param->ref_frame_idx[i];
        }
        status = m_pCommandPacker->AddIbParamD3d12EncodeParameter(&d3d12EncodeParams);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add D3D12 encode parameters IB package.");
            return status;
        }
    }

    status = m_pCommandPacker->AddIbOpEncode();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to add encode operation IB package.");
        return status;
    }

    status = m_pCommandPacker->FinalizeTask();
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncAv1Encoder::BuildEncodeCommand(): Failed to finalize task info IB package.");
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
*   EncAv1Encoder::InitializeFeedbackBuffer
*
*   @brief
*       Initialize FeedbackBuffer by calling CommandPacker
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::InitializeFeedbackBuffer(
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
*   EncAv1Encoder::ReadFeedback
*
*   @brief
*       Parse feedback from feedback buffer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::ReadFeedback(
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
*   EncAv1Encoder::ReadFeedbackWriteIndex
*
*   @brief
*       Read feedback buffer writeIndex
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Encoder::ReadFeedbackWriteIndex(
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
