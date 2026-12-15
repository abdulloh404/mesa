/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1config.cpp
* @brief Implementation for AV1 Configuration
***************************************************************************************************
*/

#include "encutility.h"
#include "encav1config.h"
#include "encav1cdfdefaulttables.h"
#include "encav1encoder.h"
using namespace MMLibNVE;

#define MB_4K_60                                           (((3840 * 2160) / (16 * 16)) * 60)

#define SUPPORTED_AV1_PROFILES                              (MMLIB_ENC_AV1_PROFILE_MAIN | MMLIB_ENC_AV1_PROFILE_HIGH)
#define SUPPORTED_AV1_TIERS                                 (MMLIB_ENC_AV1_TIER_MAIN | MMLIB_ENC_AV1_TIER_HIGH)

#define MAX_SUPPORTED_AV1_LEVEL                             MMLIB_ENC_AV1_LEVEL_6_0

#define SUPPORTED_AV1_TILE_CONFIG_METHOD                    (MMLIB_ENC_AV1_TILE_CONFIG_METHOD_NUM_TILES | MMLIB_ENC_AV1_TILE_CONFIG_METHOD_COLS_AND_ROWS)

#define AV1_NVE_MIN_PICTURE_WIDTH                           256
#define AV1_NVE_MIN_PICTURE_HEIGHT                          128
#define AV1_NVE_MAX_PICTURE_WIDTH                           4096
#define AV1_NVE_MAX_PICTURE_HEIGHT                          4096
#define AV1_NVE_FRAME_WIDTH_ALIGNMENT                       8
#define AV1_NVE_FRAME_HEIGHT_ALIGNMENT                      8
#define AV1_NVE_MAX_NUMBER_OF_REFERENCE_FRAMES              2

/*
const EncAv1Config::Av1HWCaps EncAv1Config::Av1HWCapsTable[] =
{
    ///< NVE
    },
};
*/

/**
***************************************************************************************************
*   EncAv1Config::EncAv1Config
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1Config::EncAv1Config(
    EncUtilClientSettings* pClientSettings,
    uint32                 asicFamilyId,
    uint32                 asicRevisionId,
    uint32                 asicDeviceId,
    uint32                 hardwareMajorVersion,
    uint32                 hardwareMinorVersion,
    uint32                 hardwareRevision,
    uint32                 firmwareVersion
   )
    :
    EncConfig(pClientSettings, asicFamilyId, asicRevisionId, asicDeviceId, hardwareMajorVersion, hardwareMinorVersion, hardwareRevision, firmwareVersion, CodecType::CodecType_AV1)
{
    CalcCapsTableIdx();
}


/**
***************************************************************************************************
*   EncAv1Config::~EncAv1Config
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1Config::~EncAv1Config()
{
}

/**
***************************************************************************************************
*   EncAv1Config::CalcCapsTableIdx
*
*   @brief
*       Convert HWCapType into HWCapsTable index.
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1Config::CalcCapsTableIdx()
{
    switch (m_hwCapType)
    {
    case HWCapTypes_NVE:
        m_av1CapTableIndex = 0;
        break;
    default:
        m_av1CapTableIndex = INVALID_CAPS_INDEX;
        break;
    }
}

/**
***************************************************************************************************
*   EncAv1Config::CreateEncoder
*
*   @brief
*       Creates AV1 Encoder
*
*   @return
*       mmlib_status and CreateEncoderOutput
*
***************************************************************************************************
*/
mmlib_status EncAv1Config::CreateEncoder(
    const mmlib_enc_av1_create_encoder_input* pCreateEncoderInput, ///< [in] pointer to create encoder input struct
    mmlib_enc_av1_create_encoder_output*      pCreateEncoderOutput ///< [out] pointer to create encoder output struct
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    EncAv1Encoder* pEncoder = NEW(EncAv1Encoder)(m_pClientSettings, this);
    if (pEncoder == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::CreateEncoder(): Out of memory when creating EncAv1Encoder.");
        status = MMLIB_STATUS_OUT_OF_MEM;
    }

    if (status == MMLIB_STATUS_OK)
    {
        status = pEncoder->Initialize(pCreateEncoderInput, pCreateEncoderOutput);
        if (status != MMLIB_STATUS_OK)
        {
            DELETE(EncAv1Encoder, pEncoder);
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAv1Config::DestroyEncoder
*
*   @brief
*       Destroys AV1 Encoder
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Config::DestroyEncoder(
    mmlib_handle hEncoder    ///< [in] handle to encoder object
)
{
    mmlib_status status = MMLIB_STATUS_INVALID_PARAM;
    EncAv1Encoder* pEncoder = static_cast<EncAv1Encoder*>(hEncoder);
    if (pEncoder)
    {
        status = MMLIB_STATUS_OK;
        DELETE(EncAv1Encoder, pEncoder);
    }
    return status;
}

/**
***************************************************************************************************
*   EncAv1Config::GetCdfDefaultTablesData
*
*   @brief
*       Get CDF default tables data
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Config::GetCdfDefaultTablesData(
    uint32*      pDataSize,                  ///< [out] pointer to retrieve data size
    const void** ppData                      ///< [out] pointer to retrieve the pointer to the data
)
{
    if ((pDataSize == nullptr) || (ppData == nullptr))
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetCdfDefaultTablesData(): Invalid pointer.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    *pDataSize = sizeof(Av1CdfDefaultTablesData);
    *ppData = Av1CdfDefaultTablesData;

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMinPictureWidth
*
*   @brief
*       Gets the min picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMinPictureWidth() const
{
    uint32 minPictureWidth = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureWidth = AV1_NVE_MIN_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMinPictureWidth(): Unknown Hardware!");
    }
    return minPictureWidth;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMinPictureHeight
*
*   @brief
*       Gets the min picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMinPictureHeight() const
{
    uint32 minPictureHeight = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        minPictureHeight = AV1_NVE_MIN_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMinPictureHeight(): Unknown Hardware!");
    }
    return minPictureHeight;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxPictureWidth
*
*   @brief
*       Gets the max picture width
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxPictureWidth() const
{
    uint32 maxPictureWidth = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureWidth = AV1_NVE_MAX_PICTURE_WIDTH;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxPictureWidth(): Unknown Hardware!");
    }
    return maxPictureWidth;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxPictureHeight
*
*   @brief
*       Gets the max picture height
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxPictureHeight() const
{
    uint32 maxPictureHeight = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxPictureHeight = AV1_NVE_MAX_PICTURE_HEIGHT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxPictureHeight(): Unknown Hardware!");
    }
    return maxPictureHeight;
}

/**
***************************************************************************************************
*   EncAv1Config::GetPictureWidthAlignment
*
*   @brief
*       Gets the width alignment factor
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetPictureWidthAlignment() const
{
    uint32 frameWidthAlignment = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        frameWidthAlignment = AV1_NVE_FRAME_WIDTH_ALIGNMENT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetPictureWidthAlignment(): Unknown Hardware!");
    }
    return frameWidthAlignment;
}

/**
***************************************************************************************************
*   EncAv1Config::GetPictureHeightAlignment
*
*   @brief
*       Gets the height alignment factor
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetPictureHeightAlignment() const
{
    uint32 frameHeightAlignment = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        frameHeightAlignment = AV1_NVE_FRAME_HEIGHT_ALIGNMENT;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetPictureHeightAlignment(): Unknown Hardware!");
    }
    return frameHeightAlignment;
}

/**
***************************************************************************************************
*   EncAv1Config::IsSliceOutputSupported
*
*   @brief
*       checks whether sliceoutput is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsSliceOutputSupported() const
{
    if (m_av1CapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsSliceOutputSupported(): Unknown Hardware!");
    }
    return false;
}

/**
***************************************************************************************************
*   EncAv1Config::GetSupportedProfiles
*
*   @brief
*       Gets bitmap of all supported profiles (mmlib_enc_av1_profile flags)
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetSupportedProfiles() const
{
    uint32 supportedProfiles = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedProfiles = SUPPORTED_AV1_PROFILES;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedProfiles(): Unknown Hardware!");
    }
    return supportedProfiles;
}

/**
***************************************************************************************************
*   EncAv1Config::GetSupportedTiers
*
*   @brief
*       Gets bitmap of all supported tiers (mmlib_enc_av1_tier flags)
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetSupportedTiers() const
{
    uint32 supportedTiers = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedTiers = SUPPORTED_AV1_TIERS;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedTiers(): Unknown Hardware!");
    }
    return supportedTiers;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxSupportedLevel
*
*   @brief
*       Gets max supported level
*
*   @return
*       mmlib_enc_av1_level
*
***************************************************************************************************
*/
mmlib_enc_av1_level EncAv1Config::GetMaxSupportedLevel() const
{
    mmlib_enc_av1_level maxLevel = MMLIB_ENC_AV1_LEVEL_2_0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxLevel = MAX_SUPPORTED_AV1_LEVEL;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedLevels(): Unknown Hardware!");
    }
    return maxLevel;
}

/**
***************************************************************************************************
*   EncAv1Config::IsChromaDeltaQSupported
*
*   @brief
*       Checks whether chroma delta Q is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsChromaDeltaQSupported() const
{
    bool supportChromaDeltaQ = false;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportChromaDeltaQ = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsChromaDeltaQSupported(): Unknown Hardware!");
    }
    return supportChromaDeltaQ;
}

/**
***************************************************************************************************
*   EncAv1Config::QueryTileConfiguration
*
*   @brief
*       Query Tile Configuration
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1Config::QueryTileConfiguration(const QueryTileConfigurationInput* pInput, QueryTileConfigurationOutput* pOutput)
{
    if ((pInput == nullptr) || (pOutput == nullptr))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    uint32 widthInSb = (pInput->pictureWidth + Av1SBWidth - 1) / Av1SBWidth;
    uint32 heightInSb = (pInput->pictureHeight + Av1SBHeight - 1) / Av1SBHeight;
    uint32 minTileCols = (widthInSb * Av1SBWidth > AV1MaxTileWidth) ? 2 : 1;
    uint32 maxTileCols = GetMaxTileCols();
    uint32 minTileWidth = GetMinTileWidthInSb() * Av1SBWidth;
    uint32 maxTileWidth = ((widthInSb * Av1SBWidth + minTileCols - 1) / minTileCols);
    // Calculate max tile height based on "MaxTileArea" in AV1 spec (4096*2304)
    uint32 maxTileHeight = (AV1MaxTileArea + minTileWidth - 1) / minTileWidth ;
    maxTileHeight = (maxTileHeight > GetMaxTileHeight()) ? GetMaxTileHeight() : maxTileHeight;

    pOutput->minTileCols = minTileCols;
    pOutput->minTileRows = (heightInSb * Av1SBHeight + maxTileHeight - 1) / maxTileHeight;
    pOutput->maxTileCols = maxTileCols;
    pOutput->maxTileRows = heightInSb / GetMinTileHeightInSb();
    pOutput->maxTileRows = pOutput->maxTileRows > GetMaxTileRows() ? GetMaxTileRows() : pOutput->maxTileRows;
    pOutput->minTileWidth = minTileWidth / Av1SBWidth;
    pOutput->maxTileWidth = maxTileWidth / Av1SBWidth;
    pOutput->minTileArea = pOutput->minTileWidth * GetMinTileHeightInSb();
    pOutput->maxTileArea = pOutput->maxTileWidth * maxTileHeight / Av1SBHeight;
    pOutput->tileSizeBytesMinus1 = GetTileSizeBytes() - 1;

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncAv1Config::GetTileSizeBytes
*
*   @brief
*       Get Tile Size Bytes
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetTileSizeBytes() const
{
    uint32 tileSizeBytes = 0;

    if (m_hwCapType != HWCapTypes_Unknown)
    {
        tileSizeBytes = TileSizeBytes;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetTileSizeBytes(): Unknown Hardware!");
    }

    return tileSizeBytes;
}

/**
***************************************************************************************************
*   EncAv1Config::IsTileOutputSupported
*
*   @brief
*       Checks whether tile output is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsTileOutputSupported() const
{
    bool supportTileOutput = false;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportTileOutput = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsTileOutputSupported(): Unknown Hardware!");
    }
    return supportTileOutput;
}

/**
***************************************************************************************************
*   EncAv1Config::IsTileConfigSupported
*
*   @brief
*       Checks whether tile configuration is supported
*       If yes, tile split will be done in encode core, otherwise in FW.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsTileConfigSupported() const
{
    bool supportTileConfig = false;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportTileConfig = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsTileConfigSupported(): Unknown Hardware!");
    }

    return supportTileConfig;
}

/**
***************************************************************************************************
*   EncAv1Config::GetSupportedTileConfigMethods
*
*   @brief
*       Gets bitmap of all supported tile configuration methods defined in enum Av1TileConfigMethod
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetSupportedTileConfigMethods() const
{
    uint32 supportedTileConfigMethods = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedTileConfigMethods = SUPPORTED_AV1_TILE_CONFIG_METHOD;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedTileConfigMethods(): Unknown Hardware!");
    }

    return supportedTileConfigMethods;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxTileCols
*
*   @brief
*       Get maximum number of tile columns
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxTileCols() const
{
    uint32 maxNumTileCols = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxNumTileCols = Av1TileConfigMaxTileCols;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxTileCols(): Unknown Hardware!");
    }

    return maxNumTileCols;
}

uint32 EncAv1Config::GetSupportedInterpolationFilters() const
{
    uint32 supportedInterpolationFilters = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedInterpolationFilters = EncAv1Config::SupportedInterpolationFilters;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedInterpolationFilters(): Unknown Hardware!");
    }

    return supportedInterpolationFilters;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxTileRows
*
*   @brief
*       Get maximum number of tile rows
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxTileRows() const
{
    uint32 maxNumTileRows = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxNumTileRows = Av1TileConfigMaxTileRows;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxTileRows(): Unknown Hardware!");
    }

    return maxNumTileRows;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMinTileWidthInSb
*
*   @brief
*       Get minimum tile width in SB's
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMinTileWidthInSb() const
{
    uint32 minTileWidthInSb = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        minTileWidthInSb = 256 / Av1SBWidth;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMinTileWidthInSb(): Unknown Hardware!");
    }

    return minTileWidthInSb;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMinTileHeightInSb
*
*   @brief
*       Get minimum tile height in SB's
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMinTileHeightInSb() const
{
    uint32 minTileHeight = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        minTileHeight = EncAv1Config::MinTileHeight / Av1SBHeight;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMinTileHeightInSb(): Unknown Hardware!");
    }

    return minTileHeight;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxTileHeight
*
*   @brief
*       Get maximum tile height in Luma samples
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxTileHeight() const
{
    uint32 maxTileHeight = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxTileHeight = EncAv1Config::MaxTileHeight;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxTileHeight(): Unknown Hardware!");
    }

    return maxTileHeight;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxNumReferences
*
*   @brief
*       Get maximum number of references
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxNumReferences() const
{
    uint32 maxNumReferences = 0;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxNumReferences = AV1_NVE_MAX_NUMBER_OF_REFERENCE_FRAMES;
    }
    return maxNumReferences;
}

/**
***************************************************************************************************
*   EncAv1Config::IsCompoundSupported
*
*   @brief
*       Checks whether compound is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsCompoundSupported() const
{
    bool supportCompound = false;

    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportCompound = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsCompoundSupported(): Unknown Hardware!");
    }

    return supportCompound;
}

/**
***************************************************************************************************
*   EncAv1Config::GetMaxMbThroughput
*
*   @brief
*       Gets the throughput in terms of Max MBs
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetMaxMbThroughput() const
{
    uint32 maxMbThoughput = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        maxMbThoughput = MB_4K_60;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetMaxMbThroughput(): Unknown Hardware!");
    }
    return maxMbThoughput;
}

/**
***************************************************************************************************
*   EncAv1Config::IsMultiInstanceEncodeSupported
*
*   @brief
*       checks whether split frame encode is supported
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsMultiInstanceEncodeSupported() const
{
    bool multiInstanceEncodeSupported = false;
    if (m_av1CapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsMultiInstanceEncodeSupported(): Unknown Hardware!");
    }
    return multiInstanceEncodeSupported;
}

/**
***************************************************************************************************
*   EncAv1Config::GetIntraBcSupport
*
*   @brief
*       reports whether intra bc is supported
*
*   @return
*       Av1IntraBcCapsMode
*
***************************************************************************************************
*/
Av1IntraBcCapsMode EncAv1Config::GetIntraBcSupport() const
{
    Av1IntraBcCapsMode intraBcSupport = Av1IntraBcCapsMode::Av1IntraBcCapsMode_Not_Supported;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        intraBcSupport = Av1IntraBcCapsMode::Av1IntraBcCapsMode_Support_Without_Map;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetIntraBcSupport(): Unknown Hardware!");
    }
    return intraBcSupport;
}

/**
***************************************************************************************************
*   EncAv1Config::IsCompoundDisabledMultiRefSupported
*
*   @brief
*       reports whether multiple references can be used with compound mode disabled
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsCompoundDisabledMultiRefSupported() const
{
    bool compoundDisabledMultiRefSupported = false;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        compoundDisabledMultiRefSupported = false;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsCompoundDisabledMultiRefSupported(): Unknown Hardware!");
    }
    return compoundDisabledMultiRefSupported;
}

/**
***************************************************************************************************
*  EncAv1Config::GetSbSize
*
*  @brief
*      Gets superblock size
*
* @return
*     uint32
***************************************************************************************************
*/
uint32 EncAv1Config::GetSbSize() const
{
    return Av1SBWidth;
}

/**
***************************************************************************************************
*   EncAv1Config::GetSupportedSubregionLayoutModes
*
*   @brief
*       Gets the bitmap of all supported modes of enum mmlib_enc_subregion_layout_mode.
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncAv1Config::GetSupportedSubregionLayoutModes() const
{
    uint32 supportedSubrefionLayoutModes = 0;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportedSubrefionLayoutModes = static_cast<uint32>(MMLIB_ENC_SUBREGION_LAYOUT_MODE_FULL_FRAME) |
                                        static_cast<uint32>(MMLIB_ENC_SUBREGION_LAYOUT_MODE_UNIFORM_GRID_PARTITION);
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedSubregionLayoutModes(): Unknown Hardware!");
    }
    return supportedSubrefionLayoutModes;
}

/**
***************************************************************************************************
*   EncAv1Config::GetSupportedTxMode
*
*   @brief
*       Gets the supported transform mode for the given frame type.
*
*   @return
*       mmlib_enc_av1_tx_mode
*
***************************************************************************************************
*/
mmlib_enc_av1_tx_mode EncAv1Config::GetSupportedTxMode() const
{
    if (m_av1CapTableIndex == INVALID_CAPS_INDEX)
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::GetSupportedTxMode(): Unknown Hardware!");
    }

    return MMLIB_ENC_AV1_TX_MODE_LARGEST;
}

/**
***************************************************************************************************
*   EncAv1Config::IsRefFrameMvsSupported
*
*   @brief
*       Checks whether use_ref_frame_mvs (reference frame motion vectors) is supported.
*
*   @return
*       bool
*
***************************************************************************************************
*/
bool EncAv1Config::IsRefFrameMvsSupported() const
{
    bool supportRefFrameMvs = false;
    if (m_av1CapTableIndex != INVALID_CAPS_INDEX)
    {
        supportRefFrameMvs = true;
    }
    else
    {
        ASSERT_MESSAGE(false, L"EncAv1Config::IsRefFrameMvsSupported(): Unknown Hardware!");
    }
    return supportRefFrameMvs;
}
