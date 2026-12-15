/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  EncNveCommandPacker.h
* @brief header file for EncNveCommandPacker independent of codecs.
***************************************************************************************************
*/
#pragma once

#include "enccommandpacker.h"

namespace MMLibNVE
{

class EncNveCommandPacker : public EncCommandPacker
{

public:
    static mmlib_status GetEncodeFrameSize(CodecType codec, mmlib_video_subsample chromasubsampling, mmlib_bit_depth bitDepth,
                                           uint32 width, uint32 height, uint32& size);
    static mmlib_status GetEncodeContextSize(CodecType codecType, const mmlib_enc_encode_context_param* pEncodeContextParam, AOTContextInfo* pInfo);

    static const uint32 GetFeedbackBufferSize(EncUtilClientSettings* pClientSettings, const mmlib_enc_additional_feedback* pAdditionalFeedback, const uint32 numFeedbackSlots);

    static const bool CheckFirmwareInterfaceVersion(EncUtilClientSettings* pClientSettings, uint32 reportedFirmwareVersion);

    // default constructor
    EncNveCommandPacker(EncUtilClientSettings* pClientSettings, CodecType codecType, const mmlib_enc_additional_feedback* pAdditionalFeedback);

    // destructor
    virtual ~EncNveCommandPacker();

    virtual mmlib_status AddIbSessionPackage(mmlib_handle softwareContextBufferObj, bool isFreshSession, const uint32 dataOffset = 0) override;

    virtual mmlib_status AddIbTaskInfoPackage(uint32 taskID, uint32 allowedMaxNumFeedbacks) override;

    virtual mmlib_status AddIbParamSessionInit(const SessionInit* pSessionInit) override;

    virtual mmlib_status AddIbOpSetPreset(mmlib_enc_speed_quality_preset preset) override;

    virtual mmlib_status AddIbOpEncode() override;

    virtual mmlib_status AddIbParamVulkanQueryBuffer(const mmlib_handle queryBufferHandle) override;

    virtual mmlib_status AddIbParamLayerControl(uint32 maxNumTemporalLayers, uint32 numTemporalLayers, bool enablePerTemporalLayerRc) override;

    virtual mmlib_status AddIbParamLayerSelect(uint32 temporalLayerIndex) override;

    virtual mmlib_status AddIbParamRateControlSessionInit(mmlib_enc_rate_control_method rateControlMode, uint32 vbvBufferLevel) override;

    virtual mmlib_status AddIbParamRateControlLayerInit(const mmlib_enc_rate_quality_control_layer_param* pRateControlLayerInit) override;

    virtual mmlib_status AddIbParamRateControlPerPictureEx(const mmlib_enc_rate_quality_control_picture_param* pRateControlPerPicture) override;

    virtual mmlib_status AddIbParamQualityParams(const mmlib_enc_rate_quality_control_session_param* pQualityParameters) override;

    virtual mmlib_status AddIbParamBitstreamInstruction(const uint32* pPreFrameData, uint32 preFrameDataSize, const uint32* pPostFrameData, uint32 postFrameDataSize, const SliceHeader* pSliceHeaderBuffer, const uint32* pSlicePrefixData, uint32 slicePrefixDataSize) override;

    virtual mmlib_status AddIbParamAvcEncodeParameter(const AvcEncodeParameters* pEncodeParameters) override;

    virtual mmlib_status AddIbParamHevcEncodeParameter(const HevcEncodeParameters* pEncodeParameters) override;

    virtual mmlib_status AddIbParamCdfDefaultTableParameter(const Av1CdfDefaultTableParameters* pCdfDefaultTableParameters, mmlib_handle cdfDefaultTablesDataBufferObj) override;

    virtual mmlib_status AddIbParamAv1EncodeParameter(const Av1EncodeParameters* pEncodeParameters) override;

    virtual mmlib_status AddIbParamBitstreamBuffer(uint32 bitstreamRingBufferSize, mmlib_handle bitstreamBufferHandle, const uint32 bitstreamBufferOffset = 0) override;

    virtual mmlib_status AddIbParamSearchCenterMapBuffer(bool enabled, mmlib_handle searchCenterMapbufferHandle,
                                                         uint32 hintBlockWidth, uint32 hintBlockHeight,
                                                         uint32 hintZScanOrder) override;

    virtual mmlib_status AddIbParamQpMapBuffer(mmlib_enc_qp_map_type qpMapType, mmlib_handle pQPMapBuffer, bool usedAsMemoryBuffer) override;

    virtual mmlib_status AddIbParamEncodeStatisticsBuffer(uint32 types, mmlib_handle encodeStatisticsBufferHandle) override;

    virtual mmlib_status AddIbParamFeedbackBuffer(mmlib_handle feedbackBufferHandle, uint32 numFeedbackSlots) override;

    virtual mmlib_status AddIbParamEncodeLatency(uint32 encodeLatency) override;

    virtual mmlib_status AddIbParamAvcSliceControl(const H264SliceInfo* pSliceInfo) override;

    virtual mmlib_status AddIbParamHevcSliceControl(const HevcSliceInfo* pSliceInfo) override;

    virtual mmlib_status AddIbParamAvcSpecMisc(const AvcSpecMisc* pSpecMisc) override;

    virtual mmlib_status AddIbParamHevcSpecMisc(const HevcSpecMisc* pSpecMisc) override;

    virtual mmlib_status AddIbParamAv1SpecMisc(const Av1SpecMisc& specMisc) override;

    virtual mmlib_status AddIbParamAv1SpecMiscInst(const Av1SpecMiscInst& specMiscInst) override;

    virtual mmlib_status AddIbParamAv1TileConfig(const Av1TileConfig& tileConfig) override;

    virtual mmlib_status AddIbParamAv1BitstreamInstruction(const Av1ObuInstructions& obuInstructions) override;


    virtual mmlib_status AddIbParamIntraRefresh(const IntraRefresh* pIntraRefresh) override;

    virtual mmlib_status AddIbParamEncodeContextAOT(const EncodeContextBufferInfoAOT* pEncodeContextBufferInfoAOT, mmlib_handle encodeContextBufferHandle, uint32 encodeContextBufferOffset) override;

    virtual mmlib_status AddIbParamReconstructedPicture(bool enabled, mmlib_handle reconstructedPictureBuffer) override;

    /// Add metadata buffer IB package
    virtual mmlib_status AddIbParamMetadataBuffer(mmlib_handle metadataBufferHandle, uint32 metadataBufferOffset) override;

    virtual mmlib_status AddIbParamD3d12EncodeParameter(const D3d12EncodeParams* pD3d12EncodeParameters) override;

    /// Finalize/update the task info package
    virtual mmlib_status FinalizeTask() override;

    // Static methods for feedback operations without encoder instance
    static void InitializeFeedbackBuffer(void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static uint32 ReadFeedbackWriteIndex(void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static void ReadFeedback(void* pFeedbackRing, uint32 feedbackSlotIndex, FeedbackInfo* feedbackInfo, uint32 numFeedbackSlots, uint32 feedbackSlotSize);

protected:
    uint32                    m_offsetCurrentTaskInfo;                ///< offset in IB buffer to current task info package
    mmlib_video_subsample         m_chromaSubSampling;               ///< chroma subsampling set at session init
    mmlib_bit_depth               m_bitDepth;                       ///< bit depth set at session init

private:
    static mmlib_status ConvertCodecType(CodecType codecType, uint32* fwCodecType);
    static mmlib_status ConvertChromaSubSampling(mmlib_video_subsample chromaSubSampling, uint32* fwChromaSubSampling);
    static mmlib_status ConvertColorBitDepth(mmlib_bit_depth bitDepth, uint32* fwColorBitDepth);

    DISALLOW_COPY_AND_ASSIGN(EncNveCommandPacker);

};

} // End of namespace MMLibNVE
