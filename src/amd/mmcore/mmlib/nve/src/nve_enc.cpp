/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

// nve_enc.cpp : Defines the functions related to NVE encoder queue.

#include "mmlib.h"
#include "mmlib_encode.h"
#include "mmlib_nve.h"
#include "../enc/encutility.h"
#include "../enc/encavcconfig.h"
#include "../enc/encavcencoder.h"
#include "../enc/encavcheaderencoder.h"
#include "../enc/enchevcconfig.h"
#include "../enc/enchevcencoder.h"
#include "../enc/enchevcheaderencoder.h"
#include "../enc/encav1config.h"
#include "../enc/encav1encoder.h"
#include "../enc/encav1headerencoder.h"
#include "../enc/enccommandbuilder.h"

using namespace MMLibNVE;

// MMlibNVEEngine member functions

/**************************************************************************************************************
*   MMlibNVEEngine::create_enc_config
*   @brief
*       Create encode config.
***************************************************************************************************************/
mmlib_status MMlibNVEEngine::create_enc_config(mmlib_enc_operation operation)
{
    mmlib_status status = MMLIB_STATUS_FAIL;

    MmlibEncRuntimeSettings runtimeCBs;
    runtimeCBs.pAllocator = &m_initInputInfo.allocator;
    EncUtilClientSettings* pClientSettings = CreateClientSettings(&runtimeCBs);
    if (pClientSettings != nullptr)
    {
        status = MMLIB_STATUS_OUT_OF_MEM;
        EncAvcConfig* pAvcConfig = nullptr;
        EncHevcConfig* pHevcConfig = nullptr;
        EncAv1Config* pAv1Config = nullptr;

        if (operation == MMLIB_ENC_OPERATION_AVC)
        {
            pAvcConfig = GLOBAL_NEW(EncAvcConfig, pClientSettings)(pClientSettings, m_initInputInfo.info.asic_family_id,
                m_initInputInfo.info.asic_revision_id, m_initInputInfo.info.asic_device_id,
                m_initInputInfo.info.nve_hw_info.hardware_major_version, m_initInputInfo.info.nve_hw_info.hardware_minor_version,
                m_initInputInfo.info.nve_hw_info.hardware_revision, m_initInputInfo.info.nve_hw_info.firmware_version);

            if (pAvcConfig != nullptr)
            {
                status = pAvcConfig->IsEncodeSupported() ? MMLIB_STATUS_OK : MMLIB_STATUS_UNSUPPORTED;
                if (status == MMLIB_STATUS_OK)
                {
                    m_encodeConfig.pAvcConfig = pAvcConfig;
                }
            }
        }
        else if (operation == MMLIB_ENC_OPERATION_HEVC)
        {
            pHevcConfig = GLOBAL_NEW(EncHevcConfig, pClientSettings)(pClientSettings, m_initInputInfo.info.asic_family_id,
                m_initInputInfo.info.asic_revision_id, m_initInputInfo.info.asic_device_id,
                m_initInputInfo.info.nve_hw_info.hardware_major_version, m_initInputInfo.info.nve_hw_info.hardware_minor_version,
                m_initInputInfo.info.nve_hw_info.hardware_revision, m_initInputInfo.info.nve_hw_info.firmware_version);

            if (pHevcConfig != nullptr)
            {
                status = pHevcConfig->IsEncodeSupported() ? MMLIB_STATUS_OK : MMLIB_STATUS_UNSUPPORTED;
                if (status == MMLIB_STATUS_OK)
                {
                    m_encodeConfig.pHevcConfig = pHevcConfig;
                }
            }
        }
        else
        {
            pAv1Config = GLOBAL_NEW(EncAv1Config, pClientSettings)(pClientSettings, m_initInputInfo.info.asic_family_id,
                m_initInputInfo.info.asic_revision_id, m_initInputInfo.info.asic_device_id,
                m_initInputInfo.info.nve_hw_info.hardware_major_version, m_initInputInfo.info.nve_hw_info.hardware_minor_version,
                m_initInputInfo.info.nve_hw_info.hardware_revision, m_initInputInfo.info.nve_hw_info.firmware_version);

            if (pAv1Config != nullptr)
            {
                status = pAv1Config->IsEncodeSupported() ? MMLIB_STATUS_OK : MMLIB_STATUS_UNSUPPORTED;
                if (status == MMLIB_STATUS_OK)
                {
                    m_encodeConfig.pAv1Config = pAv1Config;
                }
            }
        }

        if (status != MMLIB_STATUS_OK)
        {
            if (pAvcConfig != nullptr)
            {
                GLOBAL_DELETE(EncAvcConfig, pAvcConfig, pClientSettings);
            }
            if (pHevcConfig != nullptr)
            {
                GLOBAL_DELETE(EncHevcConfig, pHevcConfig, pClientSettings);
            }
            if (pAv1Config != nullptr)
            {
                GLOBAL_DELETE(EncAv1Config, pAv1Config, pClientSettings);
            }
            pClientSettings->Dealloc(pClientSettings);
            pClientSettings = nullptr;
        }
    }
    return status;
}

/**************************************************************************************************************
*   MMlibNVEEngine::destroy_enc_config
*   @brief
*       Destroy encode config.
***************************************************************************************************************/
mmlib_status MMlibNVEEngine::destroy_enc_config()
{
    mmlib_status status = MMLIB_STATUS_OK;
    EncUtilClientSettings* pClientSettings = nullptr;

    EncAvcConfig* pAvcConfig = static_cast<EncAvcConfig*>(m_encodeConfig.pAvcConfig);
    if (pAvcConfig != nullptr)
    {
        pClientSettings = pAvcConfig->GetClientSettings();
        GLOBAL_DELETE(EncAvcConfig, pAvcConfig, pClientSettings);
        pClientSettings->Dealloc(pClientSettings);
        pClientSettings = nullptr;
    }

    EncHevcConfig* pHevcConfig = static_cast<EncHevcConfig*>(m_encodeConfig.pHevcConfig);
    if (pHevcConfig != nullptr)
    {
        pClientSettings = pHevcConfig->GetClientSettings();
        GLOBAL_DELETE(EncHevcConfig, pHevcConfig, pClientSettings);
        pClientSettings->Dealloc(pClientSettings);
        pClientSettings = nullptr;
    }

    EncAv1Config* pAv1Config = static_cast<EncAv1Config*>(m_encodeConfig.pAv1Config);
    if (pAv1Config != nullptr)
    {
        pClientSettings = pAv1Config->GetClientSettings();
        GLOBAL_DELETE(EncAv1Config, pAv1Config, pClientSettings);
        pClientSettings->Dealloc(pClientSettings);
        pClientSettings = nullptr;
    }

    return status;
}

/**************************************************************************************************************
*   MMlibNVEEngine::get_enc_config
*   @brief
*       Get encode config.
***************************************************************************************************************/
mmlib_handle MMlibNVEEngine::get_enc_config(mmlib_enc_operation operation)
{
    mmlib_handle config = nullptr;
    switch (operation)
    {
    case MMLIB_ENC_OPERATION_AVC:
        config = m_encodeConfig.pAvcConfig;
        break;
    case MMLIB_ENC_OPERATION_HEVC:
        config = m_encodeConfig.pHevcConfig;
        break;
    case MMLIB_ENC_OPERATION_AV1:
        config = m_encodeConfig.pAv1Config;
        break;
    default:
        break;
    }
    return config;
}

// API functions

/**************************************************************************************************************
*   mmlib_nve_enc_is_operation_supported
*   @brief
*       Check if the encode operation is supported by the NVE engine.
***************************************************************************************************************/
bool mmlib_api_entry mmlib_nve_enc_is_operation_supported(
    const mmlib_handle engine_context_obj,
    mmlib_enc_operation operation
)
{
    bool result = false;
    mmlib_status status = MMLIB_STATUS_OK;

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    if (pEngine != nullptr)
    {
        EncConfig* pConfig = static_cast<EncConfig*>(pEngine->get_enc_config(operation));
        if (pConfig == nullptr)
        {
            status = pEngine->create_enc_config(operation);
            if (status == MMLIB_STATUS_OK)
            {
                pConfig = static_cast<EncConfig*>(pEngine->get_enc_config(operation));
            }
        }

        if (pConfig != nullptr)
        {
            result = pConfig->IsEncodeSupported();
        }
    }

    return result;
}

/**************************************************************************************************************
*   mmlib_nve_enc_query_caps
*   @brief
*       Query the encode capabilities of the NVE engine.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_query_caps(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_query_caps_input* p_input,
    mmlib_enc_query_caps_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncConfig* pConfig = static_cast<EncConfig*>(pEngine->get_enc_config(p_input->operation));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    if (p_input->operation == MMLIB_ENC_OPERATION_AVC)
    {
        EncAvcConfig* pAvcConfig = static_cast<EncAvcConfig*>(pConfig);

        if (p_input->p_additional_feedback != nullptr)
        {
            status = pAvcConfig->EnableAdditionalFeedback(p_input->p_additional_feedback);
            if (status != MMLIB_STATUS_OK)
            {
                GLOBAL_ASSERT_MESSAGE(pAvcConfig->GetClientSettings(), false, L"mmlib_nve_enc_query_caps(): Failed to enable additional feedback");
                return status;
            }
        }

        *p_output->p_avc_caps =
        {
            .require_partitioned_dpb = pAvcConfig->GetRequirePartitionedDpb(),
            .require_opaque_reference_format = pAvcConfig->GetRequireOpaqueReferenceFormat(),
            .software_context_buffer_size = pAvcConfig->GetSoftwareContextBufferSize(),
            .min_bitstream_buffer_address_alignment = pAvcConfig->GetAddressAlignment(),
            .min_bitstream_buffer_size_alignment = pAvcConfig->GetBufferSizeAlignment(),
            .feedback_buffer_size = pAvcConfig->GetFeedbackBufferSize(1),
            .feedback_buffer_address_alignment = pAvcConfig->GetAddressAlignment(),
            .picture_width_alignment = pAvcConfig->GetPictureWidthAlignment(),
            .picture_height_alignment = pAvcConfig->GetPictureHeightAlignment(),
            .min_picture_width = pAvcConfig->GetMinPictureWidth(),
            .min_picture_height = pAvcConfig->GetMinPictureHeight(),
            .max_picture_width = pAvcConfig->GetMaxPictureWidth(),
            .max_picture_height = pAvcConfig->GetMaxPictureHeight(),
            .max_num_l0_references_p_picture = pAvcConfig->GetMaxNumL0ReferencesPPicture(),
            .max_num_l0_references_b_picture = pAvcConfig->GetMaxNumL0ReferencesBPicture(),
            .max_num_l1_references = pAvcConfig->GetMaxNumL1References(),
            .support_deblocking_filter_disable_across_slice_boundary = true,
            .quality_level_count = MaxNumQualityPresets,
            .supported_profiles = pAvcConfig->GetSupportedProfiles(),
            .max_supported_level = MMLIB_ENC_AVC_LEVEL_1_0, // to be initialized
            .supported_rate_control_methods = pAvcConfig->GetSupportedRateControlMethods(),
            .max_num_temporal_layers = pAvcConfig->GetMaxSupportedTemporalLayers(),
            .supported_qp_map_types = pAvcConfig->GetSupportedQpMapTypes(),
            .qp_map_format = pAvcConfig->GetQpMapFormat(),
            .support_transform_8x8_mode = pAvcConfig->IsTransform8x8ModeSupportedInCabac(),
            .support_transform_8x8_mode_in_cavlc = pAvcConfig->IsTransform8x8ModeSupportedInCavlc(),
            .support_preencode = (pAvcConfig->GetSupportedPreencodeModes() != static_cast<uint32>(PreEncodeMode_None)),
            .support_two_pass_search_center_mode = (pAvcConfig->GetSupportedTwoPassSearchCenterMapModes() != static_cast<uint32>(TwoPassSearchCenterMapMode_None)),
            .support_fw_based_qvbr = pAvcConfig->IsFWBasedQVBRSupported(),
            .support_block_qp_dump = pAvcConfig->IsBlockQpDumpSupported(),
            .supported_vbaq_modes = pAvcConfig->GetSupportedVbaqModes(),
            .supported_encode_statistics_types = pAvcConfig->GetSupportedEncodeStatisticsTypes(),
            .supported_color_format_conversions = MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE,
            .support_slice_output = pAvcConfig->IsSliceOutputSupported(),
            .supported_intra_refresh_modes = pAvcConfig->GetSupportedIntraRefreshModes(),
            .support_reconstructed_picture_dump = pAvcConfig->IsReconstructedPictureDumpSupported(),
            .support_reference_picture_injection = pAvcConfig->IsReferencePictureInjectionSupported(),
            .max_mb_throughput = pAvcConfig->GetMaxMbThroughput(),
            .max_bit_rate = pAvcConfig->GetMaxBitRate(),
            .search_center_map_type = pAvcConfig->GetSearchCenterMapType(),
            .require_preprocess = pAvcConfig->IsPreprocessRequired(),
            .supported_picture_formats = pAvcConfig->GetSupportedPictureFormats(),
            .supported_bitdepth = pAvcConfig->GetSupportedBitDepths(),
            .supported_chroma_subsampling = { false }, // to be initialized
            .support_tiled_input = pAvcConfig->IsTiledInputSupported(),
            .supported_slice_control_mode = pAvcConfig->GetSupportedSliceControlModes(),
            .supported_subregion_layout_modes = pAvcConfig->GetSupportedSubregionLayoutModes(),
            .supported_direct_modes = pAvcConfig->GetSupportedDirectModes(),
            .support_initial_qp = pAvcConfig->IsInitialQpSupported(),
            .support_qp_map_int8_input = pAvcConfig->IsQpMapInt8InputSupported(),
            .qp_map_block_size = pAvcConfig->GetQpMapBlockSize(),
        };

        p_output->p_avc_caps->max_supported_level = pAvcConfig->GetMaxSupportedLevel();

        for (uint32 i = 0; i < MMLIB_YUV_NUM_SUB_SAMPLE; i++)
        {
            p_output->p_avc_caps->supported_chroma_subsampling[i] =
                pAvcConfig->IsChromaSubsamplingSupported(static_cast<mmlib_video_subsample>(i));
        }
    }
    else if (p_input->operation == MMLIB_ENC_OPERATION_HEVC)
    {
        EncHevcConfig* pHevcConfig = static_cast<EncHevcConfig*>(pConfig);

        if (p_input->p_additional_feedback != nullptr)
        {
            status = pHevcConfig->EnableAdditionalFeedback(p_input->p_additional_feedback);
            if (status != MMLIB_STATUS_OK)
            {
                GLOBAL_ASSERT_MESSAGE(pHevcConfig->GetClientSettings(), false, L"mmlib_nve_enc_query_caps(): Failed to enable additional feedback");
                return status;
            }
        }

        *p_output->p_hevc_caps =
        {
            .require_partitioned_dpb = pHevcConfig->GetRequirePartitionedDpb(),
            .require_opaque_reference_format = pHevcConfig->GetRequireOpaqueReferenceFormat(),
            .software_context_buffer_size = pHevcConfig->GetSoftwareContextBufferSize(),
            .min_bitstream_buffer_address_alignment = pHevcConfig->GetAddressAlignment(),
            .min_bitstream_buffer_size_alignment = pHevcConfig->GetBufferSizeAlignment(),
            .feedback_buffer_size = pHevcConfig->GetFeedbackBufferSize(1),
            .feedback_buffer_address_alignment = pHevcConfig->GetAddressAlignment(),
            .picture_width_alignment = pHevcConfig->GetPictureWidthAlignment(),
            .picture_height_alignment = pHevcConfig->GetPictureHeightAlignment(),
            .min_picture_width = pHevcConfig->GetMinPictureWidth(),
            .min_picture_height = pHevcConfig->GetMinPictureHeight(),
            .max_picture_width = pHevcConfig->GetMaxPictureWidth(),
            .max_picture_height = pHevcConfig->GetMaxPictureHeight(),
            .max_num_l0_references_p_picture = pHevcConfig->GetMaxNumL0ReferencesPPicture(),
            .max_num_l0_references_b_picture = pHevcConfig->GetMaxNumL0ReferencesBPicture(),
            .max_num_l1_references = pHevcConfig->GetMaxNumL1References(),
            .support_deblocking_filter_disable_across_slice_boundary = true,
            .support_sao = pHevcConfig->IsSaoSupported(),
            .quality_level_count = MaxNumQualityPresets,
            .supported_profiles = pHevcConfig->GetSupportedProfiles(),
            .supported_tiers = pHevcConfig->GetSupportedTiers(),
            .max_supported_level = MMLIB_ENC_HEVC_LEVEL_1, // to be initialized
            .supported_rate_control_methods = pHevcConfig->GetSupportedRateControlMethods(),
            .max_num_temporal_layers = pHevcConfig->GetMaxSupportedTemporalLayers(),
            .supported_qp_map_types = pHevcConfig->GetSupportedQpMapTypes(),
            .qp_map_format = pHevcConfig->GetQpMapFormat(),
            .support_transform_skip = pHevcConfig->IsTransformSkipSupported(),
            .support_amp = pHevcConfig->IsAmpSupported(),
            .require_strong_intra_smoothing = pHevcConfig->IsStrongIntraSmoothingRequired(),
            .support_preencode = (pHevcConfig->GetSupportedPreencodeModes() != static_cast<uint32>(PreEncodeMode_None)),
            .support_two_pass_search_center_mode = (pHevcConfig->GetSupportedTwoPassSearchCenterMapModes() != static_cast<uint32>(TwoPassSearchCenterMapMode_None)),
            .support_fw_based_qvbr = pHevcConfig->IsFWBasedQVBRSupported(),
            .support_block_qp_dump = pHevcConfig->IsBlockQpDumpSupported(),
            .supported_vbaq_modes = pHevcConfig->GetSupportedVbaqModes(),
            .supported_encode_statistics_types = pHevcConfig->GetSupportedEncodeStatisticsTypes(),
            .supported_color_format_conversions = MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE,
            .support_slice_output = pHevcConfig->IsSliceOutputSupported(),
            .supported_intra_refresh_modes = pHevcConfig->GetSupportedIntraRefreshModes(),
            .support_multi_instance_encode = pHevcConfig->IsMultiInstanceEncodeSupported(),
            .support_reconstructed_picture_dump = pHevcConfig->IsReconstructedPictureDumpSupported(),
            .support_reference_picture_injection = pHevcConfig->IsReferencePictureInjectionSupported(),
            .max_mb_throughput = pHevcConfig->GetMaxMbThroughput(),
            .max_bit_rate = pHevcConfig->GetMaxBitRate(),
            .search_center_map_type = pHevcConfig->GetSearchCenterMapType(),
            .support_10bit_qp_range = pHevcConfig->Is10BitQpRangeSupported(),
            .require_preprocess = pHevcConfig->IsPreprocessRequired(),
            .ctb_size = pHevcConfig->GetCtbSize(),
            .supported_picture_formats = pHevcConfig->GetSupportedPictureFormats(),
            .supported_bitdepth = pHevcConfig->GetSupportedBitDepths(),
            .supported_chroma_subsampling = { false }, // to be initialized
            .support_tiled_input = pHevcConfig->IsTiledInputSupported(),
            .supported_slice_control_mode = pHevcConfig->GetSupportedSliceControlModes(),
            .support_multi_ref = true,
            .supported_subregion_layout_modes = pHevcConfig->GetSupportedSubregionLayoutModes(),
            .max_transform_hierarchy_depth_inter = pHevcConfig->GetMaxTransformHierarchyDepth(),
            .max_transform_hierarchy_depth_intra = pHevcConfig->GetMaxTransformHierarchyDepth(),
            .support_initial_qp = pHevcConfig->IsInitialQpSupported(),
            .support_qp_map_int8_input = pHevcConfig->IsQpMapInt8InputSupported(),
            .qp_map_block_size = pHevcConfig->GetQpMapBlockSize(),
        };

        p_output->p_hevc_caps->max_supported_level = pHevcConfig->GetMaxSupportedLevel();


        for (uint32 i = 0; i < MMLIB_YUV_NUM_SUB_SAMPLE; i++)
        {
            p_output->p_hevc_caps->supported_chroma_subsampling[i] =
                pHevcConfig->IsChromaSubsamplingSupported(static_cast<mmlib_video_subsample>(i));
        }
    }
    else if (p_input->operation == MMLIB_ENC_OPERATION_AV1)
    {
        EncAv1Config* pAv1Config = static_cast<EncAv1Config*>(pConfig);

        if (p_input->p_additional_feedback != nullptr)
        {
            status = pAv1Config->EnableAdditionalFeedback(p_input->p_additional_feedback);
            if (status != MMLIB_STATUS_OK)
            {
                GLOBAL_ASSERT_MESSAGE(pAv1Config->GetClientSettings(), false, L"mmlib_nve_enc_query_caps(): Failed to enable additional feedback");
                return status;
            }
        }

        *p_output->p_av1_caps =
        {
            .require_partitioned_dpb = pAv1Config->GetRequirePartitionedDpb(),
            .require_opaque_reference_format = pAv1Config->GetRequireOpaqueReferenceFormat(),
            .software_context_buffer_size = pAv1Config->GetSoftwareContextBufferSize(),
            .min_bitstream_buffer_address_alignment = pAv1Config->GetAddressAlignment(),
            .min_bitstream_buffer_size_alignment = pAv1Config->GetBufferSizeAlignment(),
            .feedback_buffer_size = pAv1Config->GetFeedbackBufferSize(1),
            .feedback_buffer_address_alignment = pAv1Config->GetAddressAlignment(),
            .picture_width_alignment = pAv1Config->GetPictureWidthAlignment(),
            .picture_height_alignment = pAv1Config->GetPictureHeightAlignment(),
            .min_picture_width = pAv1Config->GetMinPictureWidth(),
            .min_picture_height = pAv1Config->GetMinPictureHeight(),
            .max_picture_width = pAv1Config->GetMaxPictureWidth(),
            .max_picture_height = pAv1Config->GetMaxPictureHeight(),
            .supported_profiles = pAv1Config->GetSupportedProfiles(),
            .supported_tiers = pAv1Config->GetSupportedTiers(),
            .max_supported_level = MMLIB_ENC_AV1_LEVEL_2_0, // to be initialized
            .support_chroma_delta_q = pAv1Config->IsChromaDeltaQSupported(),
            .max_num_references = pAv1Config->GetMaxNumReferences(),
            .quality_level_count = MaxNumQualityPresets,
            .supported_rate_control_methods = pAv1Config->GetSupportedRateControlMethods(),
            .max_num_temporal_layers = pAv1Config->GetMaxSupportedTemporalLayers(),
            .supported_qp_map_types = pAv1Config->GetSupportedQpMapTypes(),
            .qp_map_format = pAv1Config->GetQpMapFormat(),
            .support_preencode = (pAv1Config->GetSupportedPreencodeModes() != static_cast<uint32>(PreEncodeMode_None)),
            .support_two_pass_search_center_mode = (pAv1Config->GetSupportedTwoPassSearchCenterMapModes() != static_cast<uint32>(TwoPassSearchCenterMapMode_None)),
            .supported_color_format_conversions = MMLIB_ENC_COLOR_FORMAT_CONVERSION_NONE,
            .max_mb_throughput = pAv1Config->GetMaxMbThroughput(),
            .supported_vbaq_modes = pAv1Config->GetSupportedVbaqModes(),
            .support_fw_based_qvbr = pAv1Config->IsFWBasedQVBRSupported(),
            .support_block_qp_dump = pAv1Config->IsBlockQpDumpSupported(),
            .supported_encode_statistics_types = pAv1Config->GetSupportedEncodeStatisticsTypes(),
            .max_bit_rate = pAv1Config->GetMaxBitRate(),
            .supported_intra_refresh_modes = pAv1Config->GetSupportedIntraRefreshModes(),
            .supported_tile_config_methods = pAv1Config->GetSupportedTileConfigMethods(),
            .max_tile_columns = pAv1Config->GetMaxTileCols(),
            .max_tile_rows = pAv1Config->GetMaxTileRows(),
            .min_tile_width = pAv1Config->GetMinTileWidthInSb(),
            .min_tile_height = pAv1Config->GetMinTileHeightInSb(),
            .support_tile_output = pAv1Config->IsTileOutputSupported(),
            .support_compound = pAv1Config->IsCompoundSupported(),
            .support_multi_instance_encode = pAv1Config->IsMultiInstanceEncodeSupported(),
            .support_reconstructed_picture_dump = pAv1Config->IsReconstructedPictureDumpSupported(),
            .search_center_map_type = pAv1Config->GetSearchCenterMapType(),
            .support_intra_bc = (pAv1Config->GetIntraBcSupport() != Av1IntraBcCapsMode::Av1IntraBcCapsMode_Not_Supported),
            .support_intra_bc_map = (pAv1Config->GetIntraBcSupport() == Av1IntraBcCapsMode::Av1IntraBcCapsMode_Require_Map),
            .support_compound_disabled_multi_ref = pAv1Config->IsCompoundDisabledMultiRefSupported(),
            .require_preprocess = pAv1Config->IsPreprocessRequired(),
            .sb_size = pAv1Config->GetSbSize(),
            .supported_picture_formats = pAv1Config->GetSupportedPictureFormats(),
            .supported_bitdepth = pAv1Config->GetSupportedBitDepths(),
            .supported_chroma_subsampling = { false }, // to be initialized
            .support_tiled_input = pAv1Config->IsTiledInputSupported(),
            .supported_subregion_layout_modes = pAv1Config->GetSupportedSubregionLayoutModes(),
            .supported_tx_modes = {}, // to be initialized
            .support_ref_frame_mvs = pAv1Config->IsRefFrameMvsSupported(),
            .support_initial_qp = pAv1Config->IsInitialQpSupported(),
            .supported_interpolation_filters = pAv1Config->GetSupportedInterpolationFilters(),
            .support_qp_map_int8_input = pAv1Config->IsQpMapInt8InputSupported(),
            .qp_map_block_size = pAv1Config->GetQpMapBlockSize(),
        };

        for (uint32 i = 0; i < 4; i++)
        {
            p_output->p_av1_caps->supported_tx_modes[i] = pAv1Config->GetSupportedTxMode();
        }

        p_output->p_av1_caps->max_supported_level = pAv1Config->GetMaxSupportedLevel();

        for (uint32 i = 0; i < MMLIB_YUV_NUM_SUB_SAMPLE; i++)
        {
            p_output->p_av1_caps->supported_chroma_subsampling[i] =
                pAv1Config->IsChromaSubsamplingSupported(static_cast<mmlib_video_subsample>(i));
        }
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_query_encode_context_sizes
*   @brief
*       Query the encode context sizes of the NVE engine.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_query_encode_context_sizes(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_query_encode_context_sizes_input* p_input,
    mmlib_enc_query_encode_context_sizes_output* p_output
)
{
    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncConfig* pConfig = static_cast<EncConfig*>(pEngine->get_enc_config(p_input->encode_context_param.operation));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    // Validation for unsupported features
    if ((p_input->encode_context_param.enable_preencode) || (p_input->encode_context_param.enable_two_pass_search_center_mode))
    {
        GLOBAL_ASSERT_MESSAGE(pConfig->GetClientSettings(), false, L"mmlib_nve_enc_query_encode_context_sizes(): Preencode/two-pass search center mode is not supported.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return pConfig->QueryEncodeContextSizes(&p_input->encode_context_param, p_output);
}

/**************************************************************************************************************
*   mmlib_nve_enc_get_color_format_conversion_metadata
*   @brief
*       Get color format conversion metadata.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_get_color_format_conversion_metadata(
    const mmlib_handle engine_context_obj,
    mmlib_enc_get_color_format_conversion_metadata_output* p_output
)
{
    return MMLIB_STATUS_UNSUPPORTED;
}

/**************************************************************************************************************
*   mmlib_nve_enc_build_resolve_encoder_metadata_command
*   @brief
*       Build resolve encoder metadata command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_build_resolve_encoder_metadata_command(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_build_resolve_encoder_metadata_command_input* p_input,
    mmlib_enc_build_resolve_encoder_metadata_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (((p_input->hardware_layout_buffer == nullptr) || (p_input->resolved_layout_buffer == nullptr)) &&
        (p_output->p_cmd_buffer != nullptr)))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);

    if (p_output->p_cmd_buffer == nullptr)
    {
        p_output->cmd_data_size = sizeof(uint32) * MaxCommonCommandSizeInDwords;
    }
    else
    {
        MmlibEncRuntimeSettings runtimeCBs;
        runtimeCBs.pAllocator = &pEngine->get_init_input_info().allocator;
        EncUtilClientSettings* pClientSettings = CreateClientSettings(&runtimeCBs);
        if (pClientSettings != nullptr)
        {
            EncCommandBuilder* pCommandBuilder = GLOBAL_NEW(EncCommandBuilder, pClientSettings)(pClientSettings, MaxCommonCommandSizeInDwords, MaxNumCommonCommandPatchEntries);
            if (pCommandBuilder != nullptr)
            {
                status = pCommandBuilder->BuildResolveEncoderMetadataCommand(p_input, p_output);

                GLOBAL_DELETE(EncCommandBuilder, pCommandBuilder, pClientSettings);
                pCommandBuilder = nullptr;
            }

            pClientSettings->Dealloc(pClientSettings);
            pClientSettings = nullptr;
        }
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_build_copy_error_code_command
*   @brief
*       Build copy error code command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_build_copy_error_code_command(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_build_copy_error_code_command_input* p_input,
    mmlib_enc_build_copy_error_code_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        ((p_input->hardware_layout_buffer == nullptr) &&
        (p_output->p_cmd_buffer != nullptr)))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);

    if (p_output->p_cmd_buffer == nullptr)
    {
        p_output->cmd_data_size = sizeof(uint32) * MaxCommonCommandSizeInDwords;
    }
    else
    {
        MmlibEncRuntimeSettings runtimeCBs;
        runtimeCBs.pAllocator = &pEngine->get_init_input_info().allocator;
        EncUtilClientSettings* pClientSettings = CreateClientSettings(&runtimeCBs);
        if (pClientSettings != nullptr)
        {
            EncCommandBuilder* pCommandBuilder = GLOBAL_NEW(EncCommandBuilder, pClientSettings)(pClientSettings, MaxCommonCommandSizeInDwords, MaxNumCommonCommandPatchEntries);
            if (pCommandBuilder != nullptr)
            {
                status = pCommandBuilder->BuildCopyErrorCodeCommand(p_input, p_output);

                GLOBAL_DELETE(EncCommandBuilder, pCommandBuilder, pClientSettings);
                pCommandBuilder = nullptr;
            }

            pClientSettings->Dealloc(pClientSettings);
            pClientSettings = nullptr;
        }
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_create_encoder
*   @brief
*       Create AVC encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_create_encoder(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_avc_create_encoder_input* p_input,
    mmlib_enc_avc_create_encoder_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_session_context_param == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAvcConfig* pConfig = static_cast<EncAvcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AVC));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    status = pConfig->CreateEncoder(p_input, p_output);

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_destroy_encoder
*   @brief
*       Destroy AVC encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_destroy_encoder(
    const mmlib_handle engine_context_obj,
    mmlib_handle encoder_obj
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAvcConfig* pConfig = static_cast<EncAvcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AVC));
    if ((pConfig != nullptr) && (encoder_obj != nullptr))
    {
        status = pConfig->DestroyEncoder(encoder_obj);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_code_header
*   @brief
*       Code AVC header.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_code_header(
    const mmlib_handle engine_context_obj,
    mmlib_enc_avc_code_header_input* p_input,
    mmlib_enc_avc_code_header_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (p_output->p_header_buffer == nullptr)
    {
        p_output->header_data_size = MaxNaluSize;
    }
    else
    {
        MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
        EncAvcConfig* pConfig = static_cast<EncAvcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AVC));
        if (pConfig == nullptr)
        {
            return MMLIB_STATUS_FAIL;
        }

        EncUtilClientSettings* pClientSettings = pConfig->GetClientSettings();
        uint8* pBuffer = static_cast<uint8*>(p_output->p_header_buffer);
        EncAvcHeaderEncoder* pHeaderEncoder = nullptr;

        if (p_input->header_type == MMLIB_ENC_AVC_HEADER_AUD)
        {
            pHeaderEncoder = GLOBAL_NEW(EncAvcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodeAud(p_input->pic_type, pBuffer, &p_output->header_data_size);
        }
        else if (p_input->header_type == MMLIB_ENC_AVC_HEADER_SPS)
        {
            if ((p_input->sps.p_sps_param->bit_depth != MMLIB_BIT_DEPTH_8) && (p_input->sps.p_sps_param->bit_depth != MMLIB_BIT_DEPTH_10))
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_avc_code_header(): Invalid bit_depth %d", p_input->sps.p_sps_param->bit_depth);
                return MMLIB_STATUS_INVALID_PARAM;
            }

            pHeaderEncoder = GLOBAL_NEW(EncAvcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodeSps(*p_input->sps.p_sps_param, p_input->sps.p_vui_param, pBuffer, &p_output->header_data_size);
        }
        else if (p_input->header_type == MMLIB_ENC_AVC_HEADER_PPS)
        {
            pHeaderEncoder = GLOBAL_NEW(EncAvcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodePps(*p_input->p_pps_param, pBuffer, &p_output->header_data_size);
        }
        else
        {
            GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_avc_code_header(): Cannot code header for %x", p_input->header_type);
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (pHeaderEncoder != nullptr)
        {
            GLOBAL_DELETE(EncAvcHeaderEncoder, pHeaderEncoder, pClientSettings);
        }
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_build_rate_quality_init_command
*   @brief
*       Build AVC rate qualtiy init command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_build_rate_quality_init_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_avc_build_rate_quality_init_command_input* p_input,
    mmlib_enc_avc_build_rate_quality_init_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->encode_software_context_buffer_obj == nullptr) ||
        (p_input->p_rate_quality_control_config == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        EncAvcEncoder* pEncoder = static_cast<EncAvcEncoder*>(encoder_obj);
        status = pEncoder->BuildRateQualityInitCommand(p_input, p_output);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_build_encode_command
*   @brief
*       Build AVC encode command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_build_encode_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_avc_build_encode_command_input* p_input,
    mmlib_enc_avc_build_encode_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_encode_param == nullptr) ||
        (p_input->p_slice_header_param == nullptr) ||
        (p_input->p_sps_param == nullptr) ||
        (p_input->p_pps_param == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    EncAvcEncoder* pEncoder = static_cast<EncAvcEncoder*>(encoder_obj);
    EncUtilClientSettings* pClientSettings = pEncoder->GetClientSettings();

    EncAvcHeaderEncoder* pHeaderEncoder = GLOBAL_NEW(EncAvcHeaderEncoder, pClientSettings)(pClientSettings);
    if (pHeaderEncoder == nullptr)
    {
        GLOBAL_ASSERT_MESSAGE(pClientSettings, false,
            L"mmlib_nve_enc_avc_build_encode_command(): Failed to create EncAvcHeaderEncoder");
        return MMLIB_STATUS_OUT_OF_MEM;
    }

    status = pEncoder->BuildEncodeCommand(pHeaderEncoder, p_input, p_output);

    if (pHeaderEncoder != nullptr)
    {
        GLOBAL_DELETE(EncAvcHeaderEncoder, pHeaderEncoder, pClientSettings);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_initialize_feedback_buffer
*   @brief
*       Initialize AVC feedback buffer.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_initialize_feedback_buffer(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncAvcEncoder::InitializeFeedbackBuffer(p_hw_info, p_feedback_buffer, num_feedback_slots);
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_read_feedback_write_index
*   @brief
*       Read AVC feedback write index.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_read_feedback_write_index(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots,
    uint32* p_feedback_write_index
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr) || (p_feedback_write_index == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncAvcEncoder::ReadFeedbackWriteIndex(p_hw_info, p_feedback_buffer, num_feedback_slots, p_feedback_write_index);
}

/**************************************************************************************************************
*   mmlib_nve_enc_avc_read_feedback
*   @brief
*       Read AVC feedback.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_avc_read_feedback(
    const mmlib_enc_avc_read_feedback_input* p_input,
    mmlib_enc_avc_read_feedback_output* p_output
)
{
    if ((p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (p_input->p_hw_info == nullptr)
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    FeedbackInfo feedbackInfo = {};
    mmlib_status status = EncAvcEncoder::ReadFeedback(
        p_input->p_hw_info,
        p_input->p_feedback_buffer,
        p_input->feedback_index,
        &feedbackInfo,
        p_input->num_feedback_slots,
        p_input->feedback_slot_size);

    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    p_output->task_id           = feedbackInfo.taskId;
    p_output->status            = feedbackInfo.status;
    p_output->is_first          = feedbackInfo.isFirst;
    p_output->is_last           = feedbackInfo.isLast;
    p_output->bitstream_offset  = feedbackInfo.bitstreamOffset;
    p_output->bitstream_size    = feedbackInfo.bitstreamSize;
    p_output->filler_data_size  = feedbackInfo.fillerDataSize;
    p_output->truncated         = feedbackInfo.truncated;

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_create_encoder
*   @brief
*       Create HEVC encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_create_encoder(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_hevc_create_encoder_input* p_input,
    mmlib_enc_hevc_create_encoder_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_session_context_param == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncHevcConfig* pConfig = static_cast<EncHevcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_HEVC));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    status = pConfig->CreateEncoder(p_input, p_output);

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_destroy_encoder
*   @brief
*       Destroy HEVC encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_destroy_encoder(
    const mmlib_handle engine_context_obj,
    mmlib_handle encoder_obj
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncHevcConfig* pConfig = static_cast<EncHevcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_HEVC));
    if ((pConfig != nullptr) && (encoder_obj != nullptr))
    {
        status = pConfig->DestroyEncoder(encoder_obj);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_code_header
*   @brief
*       Code HEVC header.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_code_header(
    const mmlib_handle engine_context_obj,
    mmlib_enc_hevc_code_header_input* p_input,
    mmlib_enc_hevc_code_header_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (p_output->p_header_buffer == nullptr)
    {
        p_output->header_data_size = MaxNaluSize;
    }
    else
    {
        MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
        EncHevcConfig* pConfig = static_cast<EncHevcConfig*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_HEVC));
        if (pConfig == nullptr)
        {
            return MMLIB_STATUS_FAIL;
        }

        EncUtilClientSettings* pClientSettings = pConfig->GetClientSettings();
        uint8* pBuffer = static_cast<uint8*>(p_output->p_header_buffer);
        EncHevcHeaderEncoder* pHeaderEncoder = nullptr;

        if (p_input->header_type == MMLIB_ENC_HEVC_HEADER_AUD)
        {
            pHeaderEncoder = GLOBAL_NEW(EncHevcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Failed to create EncHevcHeaderEncoder");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodeAud(*p_input->p_aud_param, pBuffer, &p_output->header_data_size);
        }
        else if (p_input->header_type == MMLIB_ENC_HEVC_HEADER_VPS)
        {
            pHeaderEncoder = GLOBAL_NEW(EncHevcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Failed to create EncHevcHeaderEncoder");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodeVps(*p_input->p_vps_param, pBuffer, &p_output->header_data_size);
        }
        else if (p_input->header_type == MMLIB_ENC_HEVC_HEADER_SPS)
        {
            if ((p_input->sps.p_sps_param->bit_depth != MMLIB_BIT_DEPTH_8) && (p_input->sps.p_sps_param->bit_depth != MMLIB_BIT_DEPTH_10))
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Invalid bit_depth %d", p_input->sps.p_sps_param->bit_depth);
                return MMLIB_STATUS_INVALID_PARAM;
            }

            pHeaderEncoder = GLOBAL_NEW(EncHevcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Failed to create EncHevcHeaderEncoder");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodeSps(*p_input->sps.p_sps_param, p_input->sps.p_vui_param, p_input->p_pps_param->pps_deblocking_filter_disabled_flag, pBuffer, &p_output->header_data_size);
        }
        else if (p_input->header_type == MMLIB_ENC_HEVC_HEADER_PPS)
        {
            pHeaderEncoder = GLOBAL_NEW(EncHevcHeaderEncoder, pClientSettings)(pClientSettings);
            if (pHeaderEncoder == nullptr)
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Failed to create EncHevcHeaderEncoder");
                return MMLIB_STATUS_OUT_OF_MEM;
            }

            pHeaderEncoder->EncodePps(*p_input->p_pps_param, pBuffer, &p_output->header_data_size);
        }
        else
        {
            GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_code_header(): Cannot code header for %x", p_input->header_type);
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (pHeaderEncoder != nullptr)
        {
            GLOBAL_DELETE(EncHevcHeaderEncoder, pHeaderEncoder, pClientSettings);
        }

    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_build_rate_quality_init_command
*   @brief
*       Build HEVC rate qualtiy init command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_build_rate_quality_init_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_hevc_build_rate_quality_init_command_input* p_input,
    mmlib_enc_hevc_build_rate_quality_init_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->encode_software_context_buffer_obj == nullptr) ||
        (p_input->p_rate_quality_control_config == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        EncHevcEncoder* pEncoder = static_cast<EncHevcEncoder*>(encoder_obj);
        status = pEncoder->BuildRateQualityInitCommand(p_input, p_output);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_build_encode_command
*   @brief
*       Build HEVC encode command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_build_encode_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_hevc_build_encode_command_input* p_input,
    mmlib_enc_hevc_build_encode_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_encode_param == nullptr) ||
        (p_input->p_slice_header_param == nullptr) ||
        (p_input->p_sps_param == nullptr) ||
        (p_input->p_pps_param == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    EncHevcEncoder* pEncoder = static_cast<EncHevcEncoder*>(encoder_obj);
    EncUtilClientSettings* pClientSettings = pEncoder->GetClientSettings();

    EncHevcHeaderEncoder* pHeaderEncoder = GLOBAL_NEW(EncHevcHeaderEncoder, pClientSettings)(pClientSettings);
    if (pHeaderEncoder == nullptr)
    {
        GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_hevc_build_encode_command(): Failed to create EncHevcHeaderEncoder");
        return MMLIB_STATUS_OUT_OF_MEM;
    }

    status = pEncoder->BuildEncodeCommand(pHeaderEncoder, p_input, p_output);

    if (pHeaderEncoder != nullptr)
    {
        GLOBAL_DELETE(EncHevcHeaderEncoder, pHeaderEncoder, pClientSettings);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_initialize_feedback_buffer
*   @brief
*       Initialize HEVC feedback buffer.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_initialize_feedback_buffer(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncHevcEncoder::InitializeFeedbackBuffer(p_hw_info, p_feedback_buffer, num_feedback_slots);
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_read_feedback_write_index
*   @brief
*       Read HEVC feedback write index.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_read_feedback_write_index(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots,
    uint32* p_feedback_write_index
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr) || (p_feedback_write_index == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncHevcEncoder::ReadFeedbackWriteIndex(p_hw_info, p_feedback_buffer, num_feedback_slots, p_feedback_write_index);
}

/**************************************************************************************************************
*   mmlib_nve_enc_hevc_read_feedback
*   @brief
*       Read HEVC feedback.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_read_feedback(
    const mmlib_enc_hevc_read_feedback_input* p_input,
    mmlib_enc_hevc_read_feedback_output* p_output
)
{
    if ((p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (p_input->p_hw_info == nullptr)
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    FeedbackInfo feedbackInfo = {};
    mmlib_status status = EncHevcEncoder::ReadFeedback(
        p_input->p_hw_info,
        p_input->p_feedback_buffer,
        p_input->feedback_index,
        &feedbackInfo,
        p_input->num_feedback_slots,
        p_input->feedback_slot_size);

    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    p_output->task_id           = feedbackInfo.taskId;
    p_output->status            = feedbackInfo.status;
    p_output->is_first          = feedbackInfo.isFirst;
    p_output->is_last           = feedbackInfo.isLast;
    p_output->bitstream_offset  = feedbackInfo.bitstreamOffset;
    p_output->bitstream_size    = feedbackInfo.bitstreamSize;
    p_output->filler_data_size  = feedbackInfo.fillerDataSize;
    p_output->truncated         = feedbackInfo.truncated;

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_query_tile_configuration
*   @brief
*       Query the tile configuration of AV1 encode.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_query_tile_configuration(
    const mmlib_handle engine_context_obj,
    mmlib_enc_av1_query_tile_configuration_input* p_input,
    mmlib_enc_av1_query_tile_configuration_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAv1Config* pConfig = static_cast<EncAv1Config*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AV1));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    QueryTileConfigurationInput capInput = {};
    QueryTileConfigurationOutput capOutput = {};
    capInput.pictureWidth = p_input->picture_width;
    capInput.pictureHeight = p_input->picture_height;
    capInput.numTileCols = p_input->num_tile_cols;
    capInput.numTileRows = p_input->num_tile_rows;
    status = pConfig->QueryTileConfiguration(&capInput, &capOutput);
    if (status == MMLIB_STATUS_OK)
    {
        p_output->min_tile_rows = capOutput.minTileRows;
        p_output->max_tile_rows = capOutput.maxTileRows;
        p_output->min_tile_cols = capOutput.minTileCols;
        p_output->max_tile_cols = capOutput.maxTileCols;
        p_output->min_tile_width = capOutput.minTileWidth;
        p_output->max_tile_width = capOutput.maxTileWidth;
        p_output->min_tile_area = capOutput.minTileArea;
        p_output->max_tile_area = capOutput.maxTileArea;
        p_output->tile_size_bytes_minus1 = capOutput.tileSizeBytesMinus1;
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_get_cdf_default_table_data
*   @brief
*       Get the CDF default table data of AV1 encode.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_get_cdf_default_table_data(
    const mmlib_handle engine_context_obj,
    uint32* p_data_size,
    const void** pp_data
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_data_size == nullptr) || (pp_data == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAv1Config* pConfig = static_cast<EncAv1Config*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AV1));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    status = pConfig->GetCdfDefaultTablesData(p_data_size, pp_data);

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_create_encoder
*   @brief
*       Create AV1 encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_create_encoder(
    const mmlib_handle engine_context_obj,
    const mmlib_enc_av1_create_encoder_input* p_input,
    mmlib_enc_av1_create_encoder_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((engine_context_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_session_context_param == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAv1Config* pConfig = static_cast<EncAv1Config*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AV1));
    if (pConfig == nullptr)
    {
        return MMLIB_STATUS_FAIL;
    }

    status = pConfig->CreateEncoder(p_input, p_output);

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_destroy_encoder
*   @brief
*       Destroy AV1 encoder.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_destroy_encoder(
    const mmlib_handle engine_context_obj,
    mmlib_handle encoder_obj
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;

    MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
    EncAv1Config* pConfig = static_cast<EncAv1Config*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AV1));
    if ((pConfig != nullptr) && (encoder_obj != nullptr))
    {
        status = pConfig->DestroyEncoder(encoder_obj);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_code_header
*   @brief
*       Code AV1 header.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_code_header(
    const mmlib_handle engine_context_obj,
    mmlib_enc_av1_code_header_input* p_input,
    mmlib_enc_av1_code_header_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if (engine_context_obj == nullptr || p_input == nullptr || p_output == nullptr)
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        if (p_output->p_header_buffer == nullptr)
        {
            p_output->header_data_size = MaxNaluSize;
        }
        else
        {
            MMlibNVEEngine* pEngine = static_cast<MMlibNVEEngine*>(engine_context_obj);
            EncAv1Config* pAv1Config = static_cast<EncAv1Config*>(pEngine->get_enc_config(MMLIB_ENC_OPERATION_AV1));
            if (pAv1Config == nullptr)
            {
                return MMLIB_STATUS_FAIL;
            }

            EncUtilClientSettings* pClientSettings = pAv1Config->GetClientSettings();
            uint8* pBuffer = static_cast<uint8*>(p_output->p_header_buffer);

            if (p_input->header_type == MMLIB_ENC_AV1_HEADER_SEQUENCE_HEADER)
            {
                if (p_input->p_sequence_header_param == nullptr)
                {
                    GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_av1_code_header(): Sequence header param is null");
                    return MMLIB_STATUS_INVALID_PARAM;
                }

                if ((p_input->p_sequence_header_param->bit_depth != MMLIB_BIT_DEPTH_8) && (p_input->p_sequence_header_param->bit_depth != MMLIB_BIT_DEPTH_10))
                {
                    GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_av1_code_header(): Invalid bit_depth %d", p_input->p_sequence_header_param->bit_depth);
                    return MMLIB_STATUS_INVALID_PARAM;
                }

                EncAv1HeaderEncoder* pHeaderEncoder = GLOBAL_NEW(EncAv1HeaderEncoder, pClientSettings)(pClientSettings);
                if (pHeaderEncoder == nullptr)
                {
                    return MMLIB_STATUS_OUT_OF_MEM;
                }

                uint8 seqHeaderBuffer[MaxNaluSize] = {};
                uint32 seqHeaderBufferSize = sizeof(seqHeaderBuffer);
                pHeaderEncoder->EncodeSequenceHeader(*p_input->p_sequence_header_param, seqHeaderBuffer, &seqHeaderBufferSize);

                uint8 cllBuffer[MaxNaluSize] = {};
                uint32 cllBufferSize = sizeof(cllBuffer);
                if (p_input->p_metadata_param != nullptr &&
                    p_input->p_metadata_param->cll_param.cll_config_mode == MMLIB_ENC_AV1_METADATA_CONFIG_MODE_ENABLE)
                {
                    pHeaderEncoder->EncodeHdrColorLightLevel(p_input->p_metadata_param->cll_param, cllBuffer, &cllBufferSize);
                }
                else
                {
                    cllBufferSize = 0;
                }

                uint8 mdcvBuffer[MaxNaluSize] = {};
                uint32 mdcvBufferSize = sizeof(mdcvBuffer);
                if (p_input->p_metadata_param != nullptr &&
                    p_input->p_metadata_param->mdcv_param.mdcv_config_mode == MMLIB_ENC_AV1_METADATA_CONFIG_MODE_ENABLE)
                {
                    pHeaderEncoder->EncodeHdrMasteringDisplayColorVolume(p_input->p_metadata_param->mdcv_param, mdcvBuffer, &mdcvBufferSize);
                }
                else
                {
                    mdcvBufferSize = 0;
                }

                uint32 totalSize = seqHeaderBufferSize + cllBufferSize + mdcvBufferSize;
                if (p_output->header_data_size < totalSize)
                {
                    GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_av1_code_header(): Header output buffer size %d is smaller than required size %d",
                        p_output->header_data_size, totalSize);
                    status = MMLIB_STATUS_BUFFER_INSUFFICIENT;
                }
                else
                {
                    uint32 offset = 0;
                    if (seqHeaderBufferSize > 0)
                    {
                        pClientSettings->MemoryCpy(pBuffer, seqHeaderBuffer, seqHeaderBufferSize);
                        offset += seqHeaderBufferSize;
                    }
                    if (cllBufferSize > 0)
                    {
                        pClientSettings->MemoryCpy(pBuffer + offset, cllBuffer, cllBufferSize);
                        offset += cllBufferSize;
                    }
                    if (mdcvBufferSize > 0)
                    {
                        pClientSettings->MemoryCpy(pBuffer + offset, mdcvBuffer, mdcvBufferSize);
                        offset += mdcvBufferSize;
                    }

                    p_output->header_data_size = totalSize;
                }

                if (pHeaderEncoder != nullptr)
                {
                    GLOBAL_DELETE(EncAv1HeaderEncoder, pHeaderEncoder, pClientSettings);
                }
            }
            else
            {
                GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_av1_code_header(): Cannot code header for %x", p_input->header_type);
                status = MMLIB_STATUS_INVALID_PARAM;
            }
        }
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_build_rate_quality_init_command
*   @brief
*       Build AV1 rate qualtiy init command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_build_rate_quality_init_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_av1_build_rate_quality_init_command_input* p_input,
    mmlib_enc_av1_build_rate_quality_init_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->encode_software_context_buffer_obj == nullptr) ||
        (p_input->p_rate_quality_control_config == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        EncAv1Encoder* pEncoder = static_cast<EncAv1Encoder*>(encoder_obj);
        status = pEncoder->BuildRateQualityInitCommand(p_input, p_output);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_build_encode_command
*   @brief
*       Build AV1 encode command.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_build_encode_command(
    const mmlib_handle encoder_obj,
    mmlib_enc_av1_build_encode_command_input* p_input,
    mmlib_enc_av1_build_encode_command_output* p_output
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((encoder_obj == nullptr) || (p_input == nullptr) || (p_output == nullptr) ||
        (p_input->p_encode_param == nullptr) ||
        (p_input->p_uncompressed_header_param == nullptr) ||
        (p_input->p_sequence_header_param == nullptr) ||
        (p_output->p_cmd_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    EncAv1Encoder* pEncoder = static_cast<EncAv1Encoder*>(encoder_obj);
    EncUtilClientSettings* pClientSettings = pEncoder->GetClientSettings();

    EncAv1HeaderEncoder* pHeaderEncoder = nullptr;
    if (!p_input->p_encode_param->disable_header_coding)
    {
        pHeaderEncoder = GLOBAL_NEW(EncAv1HeaderEncoder, pClientSettings)(pClientSettings);
        if (pHeaderEncoder == nullptr)
        {
            GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"mmlib_nve_enc_av1_build_encode_command(): Failed to create EncAv1HeaderEncoder.");
            return MMLIB_STATUS_OUT_OF_MEM;
        }
    }

    status = pEncoder->BuildEncodeCommand(pHeaderEncoder, p_input, p_output);

    if (pHeaderEncoder != nullptr)
    {
        GLOBAL_DELETE(EncAv1HeaderEncoder, pHeaderEncoder, pClientSettings);
    }

    return status;
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_initialize_feedback_buffer
*   @brief
*       Initialize AV1 feedback buffer.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_initialize_feedback_buffer(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncAv1Encoder::InitializeFeedbackBuffer(p_hw_info, p_feedback_buffer, num_feedback_slots);
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_read_feedback_write_index
*   @brief
*       Read AV1 feedback write index.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_read_feedback_write_index(
    const mmlib_hw_info* p_hw_info,
    void* p_feedback_buffer,
    uint32 num_feedback_slots,
    uint32* p_feedback_write_index
)
{
    if ((p_hw_info == nullptr) || (p_feedback_buffer == nullptr) || (p_feedback_write_index == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return EncAv1Encoder::ReadFeedbackWriteIndex(p_hw_info, p_feedback_buffer, num_feedback_slots, p_feedback_write_index);
}

/**************************************************************************************************************
*   mmlib_nve_enc_av1_read_feedback
*   @brief
*       Read AV1 feedback.
***************************************************************************************************************/
mmlib_status mmlib_api_entry mmlib_nve_enc_av1_read_feedback(
    const mmlib_enc_av1_read_feedback_input* p_input,
    mmlib_enc_av1_read_feedback_output* p_output
)
{
    if ((p_input == nullptr) || (p_output == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (p_input->p_hw_info == nullptr)
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    FeedbackInfo feedbackInfo = {};
    mmlib_status status = EncAv1Encoder::ReadFeedback(
        p_input->p_hw_info,
        p_input->p_feedback_buffer,
        p_input->feedback_index,
        &feedbackInfo,
        p_input->num_feedback_slots,
        p_input->feedback_slot_size);

    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    p_output->task_id           = feedbackInfo.taskId;
    p_output->status            = feedbackInfo.status;
    p_output->is_first          = feedbackInfo.isFirst;
    p_output->is_last           = feedbackInfo.isLast;
    p_output->bitstream_offset  = feedbackInfo.bitstreamOffset;
    p_output->bitstream_size    = feedbackInfo.bitstreamSize;
    p_output->filler_data_size  = feedbackInfo.fillerDataSize;
    p_output->truncated         = feedbackInfo.truncated;

    return status;
}
