/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enccommandpacker.h
* @brief header file for EncCommandPacker independent of codecs.
***************************************************************************************************
*/
#pragma once

#include "mmlib_encode.h"
#include "enccommandbuilder.h"

#define GET_PATCH_INFO(packageStruct,packageVariable)  ((uint32*)(&packageStruct->packageVariable)), \
                                                        (sizeof(packageStruct->packageVariable))

namespace MMLibNVE
{

class EncCommandPacker : public EncCommandBuilder
{
public:
    // IB Packaging Parameter Defines
    struct SessionInit
    {
        uint32                          alignedPictureWidth;
        uint32                          alignedPictureHeight;
        uint32                          pictureWidth;
        uint32                          pictureHeight;
        uint32                          paddingWidth;
        uint32                          paddingHeight;
        bool                            sliceOutputEnabled;
        bool                            displayRemote;
        bool                            enableSliceInfo;
        mmlib_video_subsample           chromaSubSampling;
        mmlib_bit_depth                 bitDepth;
    };

    struct AvcSpecMisc
    {
        uint32                          constrainedIntraPredFlag;
        bool                            halfPelEnabled;
        bool                            quarterPelEnabled;
        bool                            enableCabac;
        uint32                          cabacInitIdc;
        uint32                          profile;
        uint32                          level;
        bool                            bPictureEnabled;
        uint32                          weightedBiPredIdc;
        bool                            allowTransform8x8Mode;
        bool                            directSpatialMvPredFlag;
        // Deblocking Filter
        bool                            deblockingFilterDisabled;
        int32                           betaOffsetDiv2;
        int32                           alphaC0OffsetDiv2;
        int32                           cbQpOffset;
        int32                           crQpOffset;
    };

    struct HevcSpecMisc
    {
        uint32                          log2MinLumaCodingBlockSizeMinus3;
        bool                            ampEnabled;
        bool                            strongIntraSmoothingEnabled;
        uint32                          constrainedIntraPredFlag;
        uint32                          cabacInitFlag;
        bool                            halfPelEnabled;
        bool                            quarterPelEnabled;
        bool                            disableTransformSkip;
        bool                            cuQpDeltaEnabledFlag;
        uint32                          diffCuQpDeltaDepth;
        bool                            pcmEnabledFlag;
        bool                            temporalMvpEnabled;
        // Loop Filter
        bool                            deblockingFilterDisabled;
        int32                           betaOffsetDiv2;
        uint32                          loopFilterAcrossSlicesEnabled;
        int32                           tcOffsetDiv2;
        int32                           cbQpOffset;
        int32                           crQpOffset;
        bool                            disableSao;
        int32                           ppsCbQpOffset;
        int32                           ppsCrQpOffset;
    };

    struct Av1SpecMisc
    {
        bool                            enablePaletteMode;
        Av1MotionVectorPrecision        motionVectorPrecision;
        bool                            enableScreenContentAutoDetection;
        uint32                          screenContentFramePercThreshold;
        Av1CdefMode                     cdefMode;
        bool                            disableCdfUpdate;
        bool                            disableFrameEndUpdateCdf;
        bool                            disallowSkipMode;
        uint32                          numTilesPerPicture;
        int32                           deltaQYDc;
        int32                           deltaQUDc;
        int32                           deltaQUAc;
        int32                           deltaQVDc;
        int32                           deltaQVAc;
        uint32                          tileRowStart;
        uint32                          tileRowEnd;
        bool                            allowIntraBc;
        bool                            useRefFrameMvs;
    };

    // for instrumental use
    struct Av1SpecMiscInst
    {
        uint32                              cdefDampingMinus3;                              ///< cdef_damping_minus_3, range: 0-3
        uint32                              cdefYPriStrength[Av1CdefMaxStrengths];          ///< cdef_y_pri_strength array
        uint32                              cdefYSecStrength[Av1CdefMaxStrengths];          ///< cdef_y_sec_strength array
        mmlib_enc_av1_interpolation_filter  interpolationFilterMode;
        bool                                inputLoopFilterParamEnabled;
        uint32                              loopFilterLevel[4];
        uint32                              loopFilterSharpness;
    };

    struct Av1TileGroup
    {
        uint32                          start;
        uint32                          end;
    };

    struct Av1TileConfig
    {
        uint32                          numTileCols;
        uint32                          numTileRows;
        uint32                          tileWidth[Av1TileConfigMaxTileCols];
        uint32                          tileHeight[Av1TileConfigMaxTileRows];
        uint32                          numTileGroups;
        Av1TileGroup                    tileGroups[Av1TileConfigMaxTileCols * Av1TileConfigMaxTileRows];
        Av1ContextUpdateTileIdMode      contextUpdateTileIdMode;
        uint32                          contextUpdateTileId;
        uint32                          tileSizeBytes;
    };

    // DeblockFilter
    struct AvcDeblockingFilter
    {
        bool                            deblockingFilterDisabled;
        int32                           betaOffsetDiv2;
        int32                           alphaC0OffsetDiv2;
        int32                           cbQpOffset;
        int32                           crQpOffset;
    };

    // DeblockFilter
    struct HEVCLoopFilter
    {
        bool deblockingFilterDisabled;
        int32  betaOffsetDiv2;

        uint32 loopFilterAcrossSlicesEnabled;
        int32  tcOffsetDiv2;
        int32  cbQpOffset;
        int32  crQpOffset;
        bool   disableSao;
    };

    struct AvcEncodeParameters
    {
        mmlib_enc_avc_picture_type              pictureType;
        mmlib_handle                            inputPictureBuffer;
        uint32                                  worstcaseBitstreamSize;
        uint32                                  inputPictureOrderCnt;                   // The absolute picture order count (i.e. PicOrderCnt() in the H.264 spec) of the input picture
        uint32                                  reconstructedPictureIndex;
        uint32                                  list0ReferencePicture0Index;            // the index of the list0 reference picture0
        mmlib_enc_avc_reference_picture_info    list0ReferencePicture0Info;             // the picture info of list0 reference picture0
        uint32                                  list0ReferencePicture1Index;            // the index of the list0 reference picture1
        mmlib_enc_avc_reference_picture_info    list0ReferencePicture1Info;             // the picture info of list0 reference picture1
        uint32                                  list1ReferencePicture0Index;            // the index of the list1 reference picture0
        mmlib_enc_avc_reference_picture_info    list1ReferencePicture0Info;             // the picture info of list1 reference picture0
        bool                                    isReference;                            // the picture is reference picture or not
        bool                                    isLongTermReference;                    // the picture is a LTR
        mmlib_enc_picture_format                inputPictureFormat;                     // the input picture format
    };

    struct HevcEncodeParameters
    {
        mmlib_enc_hevc_picture_type     pictureType;
        mmlib_handle                    inputPictureBuffer;
        uint32                          worstcaseBitstreamSize;
        uint32                          list0ReferencePicture0Index;                    // the index of the list0 reference picture0
        uint32                          list0ReferencePicture1Index;                    // the index of the list0 reference picture1
        uint32                          list1ReferencePicture0Index;                    // the index of the list1 reference picture0
        uint32                          reconstructedPictureIndex;
        mmlib_enc_picture_format        inputPictureFormat;                             // the input picture format
        uint32                          inputPictureOrderCnt;                           // The absolute picture order count (i.e. PicOrderCnt() in the HEVC spec) of the input picture
        bool                            isReference;
        bool                            isLongTermReference;
    };

    struct Av1CdfDefaultTableParameters
    {
        bool                            useCdfDefaultTable;
    };

    struct Av1EncodeParameters
    {
        mmlib_enc_av1_frame_type        frameType;
        mmlib_handle                    inputFrameBuffer;
        uint32                          worstcaseBitstreamSize;
        uint32                          referenceFrameIndex[static_cast<uint32>(Av1ReferenceFrame::Max)];
        uint32                          reconstructedFrameIndex;
        mmlib_enc_av1_reference_frame   primaryReferenceFrame;
        bool                            allowCompound;
        mmlib_enc_picture_format        inputPictureFormat;                             // the input picture format
        uint32                          currentOrderHint;                               // order hint of the current frame
        uint32                          orderHintBits;                                  // OrderHintBits of the order hints
        bool                            isReference;
    };

    // DirectOutputNaluType Defines
    enum class DirectOutputNaluType
    {
        DirectOutputNaluType_Aud                    = 0,
        DirectOutputNaluType_Vps                    = 1,
        DirectOutputNaluType_Sps                    = 2,
        DirectOutputNaluType_Pps                    = 3,
        DirectOutputNaluType_Prefix                 = 4,
        DirectOutputNaluType_EndOfSequence          = 5,
        DirectOutputNaluType_Sei_DisplayColorVolume = 6,
        DirectOutputNaluType_Sei_ContentLightLevel  = 7
    };


    enum class TaskOperation
    {
        TaskOperation_None = 0,
        TaskOperation_CreateSession,
        TaskOperation_DestroySession,
        TaskOperation_Config,
        TaskOperation_Encode,
    };

    /// default constructor
    EncCommandPacker(EncUtilClientSettings* pClientSettings, CodecType codecType, const mmlib_enc_additional_feedback* pAdditionalFeedback);

    /// destructor
    virtual ~EncCommandPacker();

    /// Add session init IB package. isFreshSession must be true on the first submission of a
    /// session and false on every later one.
    virtual mmlib_status AddIbSessionPackage(mmlib_handle softwareContextBufferObj, bool isFreshSession, const uint32 dataOffset = 0) = 0;

    // Add Task info package
    virtual mmlib_status AddIbTaskInfoPackage(uint32 taskID, uint32 allowedMaxNumFeedbacks) = 0;

    /// Add session init IB package
    virtual mmlib_status AddIbParamSessionInit(const SessionInit* pSessionInit) = 0;

    /// Add layer control IB package
    virtual mmlib_status AddIbParamLayerControl(uint32 maxNumTemporalLayers, uint32 numTemporalLayers, bool enablePerTemporalLayerRc) = 0;

    /// Add layer select IB package
    virtual mmlib_status AddIbParamLayerSelect(uint32 temporalLayerIndex) = 0;

    /// Add quality parameter init IB package
    virtual mmlib_status AddIbParamRateControlSessionInit(mmlib_enc_rate_control_method rateControlMode, uint32 vbvBufferLevel) = 0;

    /// Add rate control init IB package
    virtual mmlib_status AddIbParamRateControlLayerInit(const mmlib_enc_rate_quality_control_layer_param* pRateControlLayerInit) = 0;

    /// Add rate control per picture Ex IB package
    virtual mmlib_status AddIbParamRateControlPerPictureEx(const mmlib_enc_rate_quality_control_picture_param* pRateControlPerPicture) = 0;

    /// Add quality parameter IB package (session param fields from mmlib)
    virtual mmlib_status AddIbParamQualityParams(const mmlib_enc_rate_quality_control_session_param* pQualityParameters) = 0;

    /// Add bitsteam instruction IB package
    virtual mmlib_status AddIbParamBitstreamInstruction(const uint32* pPreFrameData, uint32 preFrameDataSize, const uint32* pPostFrameData, uint32 postFrameDataSize, const SliceHeader* pSliceHeaderBuffer, const uint32* pSlicePrefixData, uint32 slicePrefixDataSize) = 0;

    /// Add encode parameter IB package for AVC encoding
    virtual mmlib_status AddIbParamAvcEncodeParameter(const AvcEncodeParameters* pEncodeParameters) = 0;

    /// Add encode parameter IB package for HEVC encoding
    virtual mmlib_status AddIbParamHevcEncodeParameter(const HevcEncodeParameters* pEncodeParameters) = 0;

    virtual mmlib_status AddIbParamCdfDefaultTableParameter(const Av1CdfDefaultTableParameters* pCdfDefaultTableParameters, mmlib_handle cdfDefaultTablesDataBufferObj)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add encode parameter IB package for AV1 encoding
    virtual mmlib_status AddIbParamAv1EncodeParameter(const Av1EncodeParameters* pEncodeParameters)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add bitstream buffer IB package
    virtual mmlib_status AddIbParamBitstreamBuffer(uint32 bitstreamRingBufferSize, mmlib_handle bitstreamBufferHandle, const uint32 bitstreamBufferOffset = 0) = 0;

    /// Add search center map buffer IB package
    virtual mmlib_status AddIbParamSearchCenterMapBuffer(bool enabled, mmlib_handle searchCenterMapbufferHandle,
                                                         uint32 hintBlockWidth, uint32 hintBlockHeight,
                                                         uint32 hintZScanOrder) = 0;

    /// Add QP map buffer IB package
    virtual mmlib_status AddIbParamQpMapBuffer(mmlib_enc_qp_map_type mapType, mmlib_handle pQPMapBuffer, bool usedAsMemoryBuffer = false) = 0;

    /// Add encode statistics buffer IB package
    virtual mmlib_status AddIbParamEncodeStatisticsBuffer(uint32 types, mmlib_handle encodeStatisticsBufferHandle) = 0;

    /// Add feedback buffer IB package
    virtual mmlib_status AddIbParamFeedbackBuffer(mmlib_handle feedbackBufferHandle, uint32 numFeedbackSlots) = 0;

    /// Add encode latency IB package
    virtual mmlib_status AddIbParamEncodeLatency(uint32 encodeLatency) = 0;

    /// Add Avc slice control IB package
    virtual mmlib_status AddIbParamAvcSliceControl(const H264SliceInfo* pSliceInfo) = 0;

    /// Add Hevc slice control IB package
    virtual mmlib_status AddIbParamHevcSliceControl(const HevcSliceInfo* pSliceInfo) = 0;

    /// Add AVC misc IB package
    virtual mmlib_status AddIbParamAvcSpecMisc(const AvcSpecMisc* pSpecMisc) = 0;

    /// Add HEVC misc IB package
    virtual mmlib_status AddIbParamHevcSpecMisc(const HevcSpecMisc* pSpecMisc) = 0;

    /// Add AV1 misc IB package
    virtual mmlib_status AddIbParamAv1SpecMisc(const Av1SpecMisc& specMisc)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add AV1 misc instrumental IB package
    virtual mmlib_status AddIbParamAv1SpecMiscInst(const Av1SpecMiscInst& specMiscInst)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add AV1 tile config IB package
    virtual mmlib_status AddIbParamAv1TileConfig(const Av1TileConfig& tileConfig)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add AV1 Bitstream Instruction IB package
    virtual mmlib_status AddIbParamAv1BitstreamInstruction(const Av1ObuInstructions& obuInstructions)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_INVALID_PARAM;
    }

    /// Add intra-refresh IB package
    virtual mmlib_status AddIbParamIntraRefresh(const IntraRefresh* pIntraRefresh) = 0;

    /// Add encode context buffer of AOT IB package
    virtual mmlib_status AddIbParamEncodeContextAOT(const EncodeContextBufferInfoAOT* pEncodeContextBufferInfoAOT, mmlib_handle encodeContextBufferHandle, uint32 encodeContextBufferOffset) { return MMLIB_STATUS_UNSUPPORTED; }

    /// Add reconstructed picture output IB package
    virtual mmlib_status AddIbParamReconstructedPicture(bool enabled, mmlib_handle reconstructedPictureBuffer) = 0;

    /// Add IB Op to set preset
    virtual mmlib_status AddIbOpSetPreset(mmlib_enc_speed_quality_preset preset) = 0;

    /// Add Encode operation IB package
    virtual mmlib_status AddIbOpEncode() = 0;

    /// Add metadata buffer IB package
    virtual mmlib_status AddIbParamMetadataBuffer(mmlib_handle metadataBufferHandle, uint32 metadataBufferOffset)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_OK;
    }

    /// Finalize/update the task info package
    virtual mmlib_status FinalizeTask() = 0;

    /// Add vulkan query buffer IB package
    virtual mmlib_status AddIbParamVulkanQueryBuffer(const mmlib_handle queryBufferHandle)
    {
        MMLIB_ENC_NOT_IMPLEMENTED();
        return MMLIB_STATUS_OK;
    }

    virtual mmlib_status AddIbSubregionNotificationPackage(
        const SubRegionNotificationParams *pSubRegionNotificationParams)
    {
        return MMLIB_STATUS_OK;
    }

    /// Add encode parameter IB package for D3D12 encode
    virtual mmlib_status AddIbParamD3d12EncodeParameter(const D3d12EncodeParams* pD3d12EncodeParameters)
    {
        return MMLIB_STATUS_OK;
    }


    static void InitializeFeedbackBuffer(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static uint32 ReadFeedbackWriteIndex(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 numFeedbackSlots);
    static void ReadFeedback(const mmlib_hw_info* pHwInfo, void* pFeedbackBuffer, uint32 feedbackSlotIndex, FeedbackInfo* pFeedbackInfo, uint32 numFeedbackSlots, uint32 feedbackSlotSize);

    // Number of AV1 references firmware uses for motion search / compound prediction
    static constexpr uint32 Av1NumHwReferenceFrames = 2;
    // Marks an unused entry in the AV1 firmware reference pair
    static constexpr uint32 Av1InvalidHwReferenceFrame = 0xFFFFFFFF;

    // Select the (up to) two AV1 references programmed to firmware, as indices into referenceFrameIndex[]
    static void SelectAv1HwReferenceFrames(EncUtilClientSettings* pClientSettings, const uint32* pReferenceFrameIndex, mmlib_enc_av1_reference_frame primaryReferenceFrame, uint32* pHwReferenceFrames);

    // 4k buffer by default
    static constexpr uint32 MaxInstrBufferSizeInDwords = 4096;

    static constexpr uint32 MaxNumResourcePatchEntries = 512;

protected:
    const CodecType                         m_codecType;
    const mmlib_enc_additional_feedback     m_additionalFeedback;

private:
    DISALLOW_COPY_AND_ASSIGN(EncCommandPacker);
};

} // End of namespace MMLibNVE
