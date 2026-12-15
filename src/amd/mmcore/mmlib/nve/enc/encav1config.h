/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1config.h
* @brief header file for AV1 configuration
***************************************************************************************************
*/
#pragma once
#include "encconfig.h"

namespace MMLibNVE
{

// forward declaration
class EncCommandPacker;

class EncAv1Config : public EncConfig
{
public:
    ///> define the HWINfo table entry
    /*
    struct Av1HWCaps
    {
    };
    */

    /// default constructor
    EncAv1Config() = delete;

    EncAv1Config(
        EncUtilClientSettings* pClientSettings,
        uint32                 asicFamilyId,
        uint32                 asicRevisionId,
        uint32                 asicDeviceId,
        uint32                 hardwareMajorVersion,
        uint32                 hardwareMinorVersion,
        uint32                 hardwareRevision,
        uint32                 firmwareVersion
        );


    /// destructor
    virtual ~EncAv1Config();

    mmlib_status CreateEncoder(const mmlib_enc_av1_create_encoder_input* pCreateEncoderInput, mmlib_enc_av1_create_encoder_output* pCreateEncoderOutput);
    mmlib_status DestroyEncoder(mmlib_handle pEncoder);
    mmlib_status GetCdfDefaultTablesData(uint32* pDataSize, const void** ppData);

    // caps functions
    virtual uint32          GetMinPictureWidth()                                        const override;
    virtual uint32          GetMinPictureHeight()                                       const override;
    virtual uint32          GetMaxPictureWidth()                                        const override;
    virtual uint32          GetMaxPictureHeight()                                       const override;
    virtual uint32          GetPictureWidthAlignment()                                  const override;
    virtual uint32          GetPictureHeightAlignment()                                 const override;
    virtual bool            IsSliceOutputSupported()                                    const override;
    virtual uint32          GetMaxMbThroughput()                                        const override;
    virtual uint32          GetSupportedSubregionLayoutModes()                          const override;

    uint32                  GetSupportedProfiles() const;
    uint32                  GetSupportedTiers() const;
    mmlib_enc_av1_level     GetMaxSupportedLevel() const;
    bool                    IsChromaDeltaQSupported() const;
    mmlib_status            QueryTileConfiguration(const QueryTileConfigurationInput* pInput, QueryTileConfigurationOutput* pOutput);
    uint32                  GetTileSizeBytes() const;
    bool                    IsTileOutputSupported() const;
    bool                    IsTileConfigSupported() const;
    uint32                  GetSupportedTileConfigMethods() const;
    uint32                  GetMaxTileCols() const;
    uint32                  GetMaxTileRows() const;
    uint32                  GetMinTileWidthInSb() const;
    uint32                  GetMinTileHeightInSb() const;
    uint32                  GetMaxTileHeight() const;
    uint32                  GetMaxNumReferences() const;
    bool                    IsMultiInstanceEncodeSupported() const;
    Av1IntraBcCapsMode      GetIntraBcSupport() const;
    bool                    IsCompoundDisabledMultiRefSupported() const;

    bool                    IsCompoundSupported() const;
    uint32                  GetSbSize() const;
    mmlib_enc_av1_tx_mode   GetSupportedTxMode() const;
    uint32                  GetSupportedInterpolationFilters() const;
    bool                    IsRefFrameMvsSupported() const;

protected:
    void                    CalcCapsTableIdx();

    uint32                  m_av1CapTableIndex;
    /*static const Av1HWCaps  Av1HWCapsTable[];*/

private:

    static constexpr uint32 TileSizeBytes = 4;                      ///< for tile_size_bytes_minus_1 in tile_info()

    static const uint32 SupportedInterpolationFilters =
        MMLIB_ENC_AV1_INTERPOLATION_FILTER_CAPS_EIGHT_TAP;

    // variables for tile splitting
    static const uint32 MinTileHeight = 64;     ///< Minimum height of a tile in units of luma samples on NVE
    static const uint32 MaxTileHeight = 4096;   ///< Maximum height of a tile in units of luma samples on NVE
    DISALLOW_COPY_AND_ASSIGN(EncAv1Config);
};

} // End of namespace MMLibNVE
