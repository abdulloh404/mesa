/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  config.cpp
* @brief implementation for codec agnostic configuration
***************************************************************************************************
*/

#include "encutility.h"
#include "encconfig.h"
#include "enccommandpacker.h"
#if MMLIB_BUILD_NVE
#include "encnvecommandpacker.h"
#endif

using namespace MMLibNVE;

#define  SUPPORTED_RATECONTROL_METHODS              (static_cast<uint32>(MMLIB_ENC_RATE_CONTROL_METHOD_NONE) | \
                                                     static_cast<uint32>(MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR) | \
                                                     static_cast<uint32>(MMLIB_ENC_RATE_CONTROL_METHOD_CBR))

#define  SUPPORTED_PREENCODE_MODES                  (static_cast<uint32>(PreEncodeMode::PreEncodeMode_None))

#define  SUPPORTED_VBAQ_MODES                       (MMLIB_ENC_VBAQ_MODE_NONE | \
                                                     MMLIB_ENC_VBAQ_MODE_AUTO | \
                                                     MMLIB_ENC_VBAQ_MODE_FRAME_ADAPTIVE)

#define  SUPPORTED_QPMAP_TYPES                      (MMLIB_ENC_QP_MAP_TYPE_NONE | \
                                                     MMLIB_ENC_QP_MAP_TYPE_DELTA | \
                                                     MMLIB_ENC_QP_MAP_TYPE_ABSOLUTE)

#define SUPPORTED_ENCODE_STATISTICS_TYPES           (MMLIB_ENC_ENCODE_STATISTICS_TYPE_NONE)

#define SUPPORTED_INTRA_REFRESH_MODES               (MMLIB_ENC_INTRA_REFRESH_MODE_DISABLED)

#define MAX_BIT_RATE                                1000000000      // too high bitrate may affect performance


/*
const EncConfig::HWCaps EncConfig::CommonHWCapsTable[] =
{
    ///< NVE
    {
    }
};
*/


/**
***************************************************************************************************
*   EncConfig::EncConfig
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncConfig::EncConfig(
    EncUtilClientSettings* pClientSettings,
    uint32                 asicFamilyId,
    uint32                 asicRevisionId,
    uint32                 asicDeviceId,
    uint32                 hardwareMajorVersion,
    uint32                 hardwareMinorVersion,
    uint32                 hardwareRevision,
    uint32                 firmwareVersion,
    CodecType              codecType
   )
    :
    BaseClass(pClientSettings),
    m_codecType(codecType),
    m_additionalFeedback{},
    m_asicFamilyId(asicFamilyId),
    m_asicRevisionId(asicRevisionId),
    m_asicDeviceId(asicDeviceId),
    m_hardwareMajorVersion(hardwareMajorVersion),
    m_hardwareMinorVersion(hardwareMinorVersion),
    m_hardwareRevision(hardwareRevision),
    m_firmwareVersion(firmwareVersion)
{
    m_hwCapType = CalcHWCapType(asicRevisionId, asicDeviceId, hardwareMajorVersion, hardwareMinorVersion);
    CalcCapsTableIdx();
}


/**
***************************************************************************************************
*   EncConfig::~EncConfig
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncConfig::~EncConfig()
{
}


/**
***************************************************************************************************
*   EncConfig::IsEncodeSupported
*
*   @brief
*       checks whether encoding is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsEncodeSupported() const
{
    bool supported = false;
    if (m_hwCapType != HWCapTypes_Unknown)
    {
        supported = CheckFirmwareVersion(m_firmwareVersion);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsEncodeSupported(): Unknown Hardware!");
    }
    return supported;
}


/**
***************************************************************************************************
*  EncConfig::IsBlockQpDumpSupported
* @brief
*   Checks whether block QP dump is supported
*
* @return
*   bool
*
* ***************************************************************************************************
*/
bool EncConfig::IsBlockQpDumpSupported() const
{
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsBlockQpDumpSupported(): Unknown Hardware!");
    }

    return false;
}

/**
***************************************************************************************************
*  EncConfig::IsReconstructedPictureDumpSupported
* @brief
*   Checks whether reconstructed picture dump is supported
*
* @return
*   bool
*
* ***************************************************************************************************
*/
bool EncConfig::IsReconstructedPictureDumpSupported() const
{
    bool reconstructedPictureDump = false;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        reconstructedPictureDump = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsReconstructedPictureDumpSupported(): Unknown Hardware!");
    }
    return reconstructedPictureDump;
}

/**
***************************************************************************************************
*  EncConfig::IsReferencePictureInjectionSupported
* @brief
*   Checks whether reference picture injection is supported
*
* @return
*   bool
*
***************************************************************************************************
*/
bool EncConfig::IsReferencePictureInjectionSupported() const
{
    bool referencePictureInjection = false;
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsReferencePictureInjectionSupported(): Unknown Hardware!");
    }
    return referencePictureInjection;
}

/**
***************************************************************************************************
*  EncConfig::GetMaxBitRate
*
* @brief
*   Get max bitrate
*
* @return
*   uint32
***************************************************************************************************
*/
uint32 EncConfig::GetMaxBitRate() const
{
    uint32 maxBitrate = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxBitrate = MAX_BIT_RATE;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetMaxBitRate(): Unknown Hardware!");
    }
    return maxBitrate;
}

/**
***************************************************************************************************
*   EncConfig::CalcHWCapType
*
*   @brief
*       Calculate HW cap type
*
*   @return
*       HWCapType
*
***************************************************************************************************
*/
EncConfig::HWCapType EncConfig::CalcHWCapType(
    uint32 asicRevisionId,
    uint32 asicDeviceId,
    uint32 hardwareMajorVersion,
    uint32 hardwareMinorVersion)
{
    /*
    HWCapType hwCapType = HWCapTypes_Unknown;
    switch (hardwareMajorVersion)
    {
    case 1:
        hwCapType = HWCapTypes_NVE;
        break;
    default:
        hwCapType = HWCapTypes_Unknown;
        break;
    }
    return hwCapType;
    */
    return HWCapTypes_NVE;
}

/**
***************************************************************************************************
*   EncConfig::CalcCapsTableIdx
*
*   @brief
*       Convert HWCapType into HWCapsTable index.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncConfig::CalcCapsTableIdx()
{
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
        m_commonCapTableIndex = 0;
        break;
    default:
        m_commonCapTableIndex = INVALID_CAPS_INDEX;
        break;
    }
}

/**
***************************************************************************************************
*   EncConfig::EnableAdditionalFeedback
*
*   @brief
*       Enable additional feedback
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncConfig::EnableAdditionalFeedback(const mmlib_enc_additional_feedback* pAdditionalFeedback)
{
    m_additionalFeedback = *pAdditionalFeedback;
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncConfig::CreateCommandPacker
*
*   @brief
*       Create command packer
*
*   @return
*       mmlib_status and EncCommandPacker
*
***************************************************************************************************
*/
mmlib_status EncConfig::CreateCommandPacker(EncCommandPacker** ppCmdPacker) const
{
    if (ppCmdPacker == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncConfig::CreateCommandPacker(): Invalid output pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    *ppCmdPacker = nullptr;

    // Should not happen since the IsEncodeSupported() should return false already
    ASSERT_MESSAGE(m_hwCapType != HWCapTypes_Unknown, L"EncConfig::CreateCommandPacker(): Unknown Hardware!");

    mmlib_status status = MMLIB_STATUS_OK;
    EncCommandPacker* pCommandPacker = nullptr;

    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
#if MMLIB_BUILD_NVE
        pCommandPacker = NEW(EncNveCommandPacker)(m_pClientSettings, m_codecType, &m_additionalFeedback);
        if (pCommandPacker == nullptr)
        {
            status = MMLIB_STATUS_OUT_OF_MEM;
            ASSERT_MESSAGE(false, L"EncConfig::CreateCommandPacker(): out of memory when create EncNveCommandPacker.");
        }
#else
        ASSERT_MESSAGE(false, L"EncConfig::CreateCommandPacker(): Unsupported Hardware!");
        status = MMLIB_STATUS_UNSUPPORTED;
#endif
        break;
    default:
        ASSERT_MESSAGE(false, L"EncConfig::CreateCommandPacker(): Unsupported Hardware!");
        status = MMLIB_STATUS_UNSUPPORTED;
        break;
    }

    if (status == MMLIB_STATUS_OK)
    {
        *ppCmdPacker = pCommandPacker;
    }
    else
    {
        GLOBAL_DELETE(EncCommandPacker, pCommandPacker, m_pClientSettings);
    }

    return status;
}


/**
***************************************************************************************************
*   EncConfig::DestroyCommandPacker
*
*   @brief
*       Destroy command packer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncConfig::DestroyCommandPacker(EncCommandPacker* pCommandPacker) const
{
    GLOBAL_DELETE(EncCommandPacker, pCommandPacker, m_pClientSettings);
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncConfig::QueryEncodeContextSizes
*
*   @brief
*       Query Encode Context Sizes
*
*   @return
*       mmlib_status and mmlib_enc_query_encode_context_sizes_output
*
***************************************************************************************************
*/
mmlib_status EncConfig::QueryEncodeContextSizes(
    const mmlib_enc_encode_context_param*        pEncodeContextParam,                     ///< [in] pointer to mmlib_enc_encode_context_param struct
    mmlib_enc_query_encode_context_sizes_output* pQueryEncodeContextSizesOutput           ///< [out] pointer to mmlib_enc_query_encode_context_sizes_output struct
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((pEncodeContextParam == nullptr) || (pQueryEncodeContextSizesOutput == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    QueryBitstreamBufferSize(
        pEncodeContextParam->chroma_subsampling,
        pEncodeContextParam->bit_depth,
        AlignValue(pEncodeContextParam->picture_width, 64),
        AlignValue(pEncodeContextParam->picture_height, 64),
        pQueryEncodeContextSizesOutput->bitstream_buffer_size,
        pEncodeContextParam->pcm_enabled_flag);

    AOTContextInfo info = {};
    status = QueryEncodeContextInfo(pEncodeContextParam, &info);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    pQueryEncodeContextSizesOutput->session_level_metadata_size = info.sessionLevelMetadata.size;
    pQueryEncodeContextSizesOutput->session_level_encode_context_size = info.sessionLevelEncodeContext.size;
    pQueryEncodeContextSizesOutput->frame_level_metadata_size = info.frameLevelMetadata.size;
    pQueryEncodeContextSizesOutput->reference_picture_buffer_size = info.referencePictureBuffer.size;

    return status;
}


/**
***************************************************************************************************
*   EncConfig::QueryBitstreamBufferSize
*
*   @brief
*       Query Encode Bitstream Buffer Size for NVE Encode
*
*   @return
*       mmlib_status and bitstreamSize
*
***************************************************************************************************
*/
mmlib_status EncConfig::QueryBitstreamBufferSize(
    mmlib_video_subsample chromasubsampling,
    mmlib_bit_depth              bitDepth,
    uint32                       width,
    uint32                       height,
    uint32&                      bitstreamBufferSize,
    bool                         pcmEnabled
) const
{
    mmlib_status status = MMLIB_STATUS_OK;
    uint32 frameSize = 0;

    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
#if MMLIB_BUILD_NVE
        status = EncNveCommandPacker::GetEncodeFrameSize(
            m_codecType, chromasubsampling, bitDepth,
            width, height, frameSize);
#else
        status = MMLIB_STATUS_UNSUPPORTED;
#endif
        break;
    default:
        status = MMLIB_STATUS_UNSUPPORTED;
        break;
    }

    uint32 worstCaseBitstreamBufferSize = GetWorstCaseBitstreamBufferSize();

    bitstreamBufferSize = AlignValue(frameSize, 256);
    if (bitstreamBufferSize > worstCaseBitstreamBufferSize)
    {
        bitstreamBufferSize = worstCaseBitstreamBufferSize;
    }

    // PCM-encoded output can be as large as the raw uncompressed frame.
    // Double the buffer to accommodate the raw PCM sample data plus bitstream overhead
    if (pcmEnabled)
    {
        bitstreamBufferSize *= 2;
    }

    return status;
}


/**
***************************************************************************************************
*   EncConfig::QueryNveContextInfo
*
*   @brief
*       Query Encode Context Info
*
*   @return
*       mmlib_status and AOTContextInfo
*
***************************************************************************************************
*/
mmlib_status EncConfig::QueryEncodeContextInfo(
    const mmlib_enc_encode_context_param* pEncodeContextParam,           ///< [in] pointer to mmlib_enc_encode_context_param struct
    AOTContextInfo*                       pInfo                          ///< [out] pointer to AOTContextInfo struct
) const
{
    mmlib_status status = MMLIB_STATUS_OK;

    if ((pEncodeContextParam == nullptr) || (pInfo == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    switch (m_hwCapType)
    {

    case HWCapTypes_NVE:
#if MMLIB_BUILD_NVE
        status = EncNveCommandPacker::GetEncodeContextSize(m_codecType, pEncodeContextParam, pInfo);
#else
        status = MMLIB_STATUS_UNSUPPORTED;
#endif
        break;
    default:
        status = MMLIB_STATUS_UNSUPPORTED;
        break;
    }

    return status;
}


/**
***************************************************************************************************
*   EncConfig::CheckFirmwareVersion
*
*   @brief
*       Checks whether repoted firmware version matches encode firmware version
*
*   @return
*       bool true if match
*
***************************************************************************************************
*/
bool EncConfig::CheckFirmwareVersion(uint32 reportedFiremwareVersion) const
{
    bool supported = false;
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
#if MMLIB_BUILD_NVE
        supported = EncNveCommandPacker::CheckFirmwareInterfaceVersion(m_pClientSettings, reportedFiremwareVersion);
#else
        supported = false;
#endif
        break;
    default:
        supported = false;
        break;
    }
    ASSERT_MESSAGE(supported, L"EncConfig::CheckFirmwareVersion(): FirmwareVersion mismatch!");
    return supported;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedPictureFormats
*
*   @brief
*       Gets bitmap of all supported picture formats defined in enum PictureFormat
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedPictureFormats() const
{
    uint32 supportedPictureFormats = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedPictureFormats = MMLIB_ENC_PICTURE_FORMAT_NV12 | MMLIB_ENC_PICTURE_FORMAT_P010 | MMLIB_ENC_PICTURE_FORMAT_AYUV | MMLIB_ENC_PICTURE_FORMAT_Y410;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedPictureFormats(): Unknown Hardware!");
    }
    return supportedPictureFormats;
}


/**
***************************************************************************************************
*   EncConfig::GetRequirePartitionedDpb
*
*   @brief
*       Checks whether partitioned DPB is required
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::GetRequirePartitionedDpb() const
{
    bool required = false;
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetRequirePartitionedDpb(): Unknown Hardware!");
    }
    return required;
}

/**
***************************************************************************************************
*   EncConfig::GetRequireOpaqueReferenceFormat
*
*   @brief
*       Checks whether opaque reference format is required.
*       If true, reference/reconstructed picture is in opague format.
*       Otherwise, support standard swizzle
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::GetRequireOpaqueReferenceFormat() const
{
    bool required = false;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        required = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetRequireOpaqueReferenceFormat(): Unknown Hardware!");
    }
    return required;
}

/**
***************************************************************************************************
*   EncConfig::GetWorstCaseBitstreamBufferSize
*
*   @brief
*       Gets worst case bitstream buffer size
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetWorstCaseBitstreamBufferSize() const
{
    return BitstreamSizeLimit;
}

/**
***************************************************************************************************
*   EncConfig::GetSoftwareContextBufferSize
*
*   @brief
*       Gets SoftwareContextBufferSize
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSoftwareContextBufferSize() const
{
    return SoftwareContextBufferSize;
}

/**
***************************************************************************************************
*   EncConfig::GetAddressAlignment
*
*   @brief
*       Gets Address Alignment in bytes
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetAddressAlignment() const
{
    return AddressAlignmentInBytes;
}

/**
***************************************************************************************************
*   EncConfig::GetBufferSizeAlignment
*
*   @brief
*       Gets Buffer size Alignment in bytes
*
*   @return
*        uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetBufferSizeAlignment() const
{
    return BufferSizeAlignmentInBytes;
}

/**
***************************************************************************************************
*   EncConfig::GetFeedbackBufferSize
*
*   @brief
*      Gets feedback buffer size
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetFeedbackBufferSize(uint32 numFeedbackSlots) const
{
    uint32 feedbackSize = 0;
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
#if MMLIB_BUILD_NVE
        feedbackSize = EncNveCommandPacker::GetFeedbackBufferSize(m_pClientSettings, &m_additionalFeedback, numFeedbackSlots);
#else
        ASSERT_MESSAGE(false, L"EncConfig::GetFeedbackBufferSize(): unknown hardware type!");
#endif
        break;
    default:
        ASSERT_MESSAGE(false, L"EncConfig::GetFeedbackBufferSize(): unknown hardware type!");
        break;
    }
    return feedbackSize;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedRateControlMethods
*
*   @brief
*       Gets the bitmap of all supported modes of enum RateControlMethod.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedRateControlMethods() const
{
    uint32 supportedRateControlMethods = static_cast<uint32>(MMLIB_ENC_RATE_CONTROL_METHOD_NONE);
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedRateControlMethods = SUPPORTED_RATECONTROL_METHODS;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedRateControlMethods(): Unknown Hardware!");
    }
    return supportedRateControlMethods;
}

/**
***************************************************************************************************
*   EncConfig::GetMaxSupportedTemporalLayers
*
*   @brief
*       Gets the max supported temporal layers
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetMaxSupportedTemporalLayers() const
{
    uint32 maxSupportedTemporalLayers = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        maxSupportedTemporalLayers = MaxNumTemporalLayers;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetMaxSupportedTemporalLayers(): Unknown Hardware!");
    }
    return maxSupportedTemporalLayers;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedPreencodeModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum PreEncodeMode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedPreencodeModes() const
{
    uint32 supportedPreencodeModes = static_cast<uint32>(PreEncodeMode::PreEncodeMode_None);
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedPreencodeModes = SUPPORTED_PREENCODE_MODES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedPreencodeModes(): Unknown Hardware!");
    }
    return supportedPreencodeModes;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedTwoPassSearchCenterMapModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum TwoPassSearchCenterMapMode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedTwoPassSearchCenterMapModes() const
{
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedTwoPassSearchCenterMapModes(): Unknown Hardware!");
    }
    return static_cast<uint32>(TwoPassSearchCenterMapMode::TwoPassSearchCenterMapMode_None);
}

uint32 EncConfig::GetSupportedVbaqModes() const
{
    uint32 supportedVbaqModes = MMLIB_ENC_VBAQ_MODE_NONE;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedVbaqModes = SUPPORTED_VBAQ_MODES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedVbaqModes(): Unknown Hardware!");
    }
    return supportedVbaqModes;
}

bool EncConfig::IsFWBasedQVBRSupported() const
{
    bool supportFWBasedQVBR = false;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportFWBasedQVBR = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsFWBasedQVBRSupported(): Unknown Hardware!");
    }
    return supportFWBasedQVBR;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedQpMapTypes
*
*   @brief
*       Gets the bitmap of all supported modes of enum QpMapType.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedQpMapTypes() const
{
    uint32 supportedQpMapTypes = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedQpMapTypes = SUPPORTED_QPMAP_TYPES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedQpMapTypes(): Unknown Hardware!");
    }
    return supportedQpMapTypes;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedQpMapFormat
*
*   @brief
*       Gets the supported QpMapFormat
*
*   @return
*       QpMapFormat
*
***************************************************************************************************
*/
mmlib_enc_qp_map_format EncConfig::GetQpMapFormat() const
{
    // Firmware translates the VCN5-compatible 16-bit fixed-point map (or an int8 map, see
    // IsQpMapInt8InputSupported()) into the engine's QP table.
    mmlib_enc_qp_map_format qpMapFormat = MMLIB_ENC_QP_MAP_FORMAT_16BIT_PER_BLOCK;
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedQpMapFormat(): Unknown Hardware!");
    }
    return qpMapFormat;
}

/**
***************************************************************************************************
*   EncConfig::IsQpMapInt8InputSupported
*
*   @brief
*       Whether a QP map of one signed 8-bit integer QP per block (a linear 1-byte-per-pixel image)
*       is accepted in addition to the GetQpMapFormat() layout.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsQpMapInt8InputSupported() const
{
    bool supportQpMapInt8Input = false;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportQpMapInt8Input = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsQpMapInt8InputSupported(): Unknown Hardware!");
    }
    return supportQpMapInt8Input;
}

/**
***************************************************************************************************
*   EncConfig::GetQpMapBlockSize
*
*   @brief
*       Side in pixels of the square block each QP map value covers. Firmware takes one value per
*       16x16 block for every codec, finer than an HEVC CTB or AV1 superblock.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetQpMapBlockSize() const
{
    uint32 qpMapBlockSize = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        qpMapBlockSize = ENC__QP_MAP_BLOCK_SIZE(0);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetQpMapBlockSize(): Unknown Hardware!");
    }
    return qpMapBlockSize;
}


/**
***************************************************************************************************
*   EncConfig::GetSearchCenterMapType
*
*   @brief
*       Gets the supported SearchCenterMapType
*
*   @return
*       SearchCenterMapType
*
***************************************************************************************************
*/
mmlib_enc_search_center_map_type EncConfig::GetSearchCenterMapType() const
{
    mmlib_enc_search_center_map_type searchCenterMapType = MMLIB_ENC_SEARCH_CENTER_MAP_TYPE_NONE;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        searchCenterMapType = MMLIB_ENC_SEARCH_CENTER_MAP_TYPE_NONE;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSearchCenterMapType(): Unknown Hardware!");
    }
    return searchCenterMapType;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedSubregionBufferModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum SubregionBufferMode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedSubregionBufferModes() const
{
    uint32 supportedSubregionBufferModes = 0;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedSubregionBufferModes = static_cast<uint32>(SubregionBufferMode::SubregionBufferMode_None);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedSubregionBufferModes(): Unknown Hardware!");
    }
    return supportedSubregionBufferModes;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedEncodeStatisticsTypes
*
*   @brief
*       Gets the supported encode statistics types
*
*   @return
*       EncodeStatisticsTypes bitmap
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedEncodeStatisticsTypes() const
{
    uint32 supportedEncodeStatisticsTypes = MMLIB_ENC_ENCODE_STATISTICS_TYPE_NONE;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedEncodeStatisticsTypes = SUPPORTED_ENCODE_STATISTICS_TYPES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::GetSupportedEncodeStatisticsTypes(): Unknown Hardware!");
    }
    return supportedEncodeStatisticsTypes;
}

/**
***************************************************************************************************
*   EncConfig::GetIntraRefreshOperationMode
*
*   @brief
*       Gets the supported intra refresh operation modes
*
*   @return IntraRefreshOperationMode bitmap
*
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedIntraRefreshModes() const
{
    uint32 supportedIntraRefreshModes = MMLIB_ENC_INTRA_REFRESH_MODE_DISABLED;
    if (m_commonCapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedIntraRefreshModes = SUPPORTED_INTRA_REFRESH_MODES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncConfig::IntraRefreshOperationMode(): Unknown Hardware!");
    }

    return supportedIntraRefreshModes;
}

/**
***************************************************************************************************
*   EncConfig::IsPreprocessRequired
*
*   @brief
*       Checks whether input picture preprocessing is required
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsPreprocessRequired() const
{
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsPreprocessRequired(): Unknown Hardware!");
    }

    // Preprocessing is not required for NVE as it does not require preprocess MV map.
    return false;
}

/**
***************************************************************************************************
*   EncConfig::IsBitDepthSupported()
*
*   @brief
*       checks whether bit depth is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsBitDepthSupported(mmlib_bit_depth bitDepth) const
{
    bool supported = false;
    switch (bitDepth)
    {
    case MMLIB_BIT_DEPTH_8:
    case MMLIB_BIT_DEPTH_10:
        supported = true;
        break;
    case MMLIB_BIT_DEPTH_12:
    case MMLIB_BIT_DEPTH_16:
    default:
        supported = false;
        break;
    }
    return supported;
}

/**
***************************************************************************************************
*   EncConfig::GetSupportedBitDepths()
*
*   @brief
*       gets the supported bit depths
*
*   @return
*       uint32 bitmap of (1 << bit_depth) for all supported bit depths defined in enum mmlib_bit_depth
*
***************************************************************************************************
*/
uint32 EncConfig::GetSupportedBitDepths() const
{
    uint32 supportedBitDepths = 0;
    const mmlib_bit_depth bitDepths[] = { MMLIB_BIT_DEPTH_8, MMLIB_BIT_DEPTH_10, MMLIB_BIT_DEPTH_12, MMLIB_BIT_DEPTH_16 };

    for (mmlib_bit_depth bitDepth : bitDepths)
    {
        if (IsBitDepthSupported(bitDepth))
        {
            supportedBitDepths |= (1u << bitDepth);
        }
    }
    return supportedBitDepths;
}

/**
***************************************************************************************************
*  EncConfig::IsChromaSubsamplingSupported()
*  @brief
*      checks whether chroma subsampling is supported
*
* @return
*      bool
*
***************************************************************************************************
*/
bool EncConfig::IsChromaSubsamplingSupported(mmlib_video_subsample subsampling) const
{
    bool supported = false;
    switch (subsampling)
    {
    case MMLIB_YUV_420:
    case MMLIB_YUV_444:
        supported = true;
        break;
    case MMLIB_YUV_422:
    case MMLIB_YUV_400:
    default:
        supported = false;
        break;
    }
    return supported;
}

/**
***************************************************************************************************
*   EncConfig::IsTiledInputSupported
*
*   @brief
*       Checks whether tiled input is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsTiledInputSupported() const
{
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsTiledInputSupported(): Unknown Hardware!");
    }

    return false;
}

/**
***************************************************************************************************
*   EncConfig::IsInitialQpSupported
*
*   @brief
*       Checks whether initial QP is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncConfig::IsInitialQpSupported() const
{
    if (m_commonCapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncConfig::IsInitialQpSupported(): Unknown Hardware!");
    }

    return true;
}
