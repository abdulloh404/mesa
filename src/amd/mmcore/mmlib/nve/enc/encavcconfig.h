/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcconfig.h
* @brief header file for AVC Configuration
***************************************************************************************************
*/
#pragma once
#include "encconfig.h"

namespace MMLibNVE
{

// forward declaration
class EncCommandPacker;

class EncAvcConfig : public EncConfig
{
public:
    ///> define the HWINfo table entry
    /*
    struct AvcHWCaps
    {
    };
    */

    /// default constructor
    EncAvcConfig(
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
    virtual ~EncAvcConfig();

    mmlib_status CreateEncoder(const mmlib_enc_avc_create_encoder_input* pCreateEncoderInput, mmlib_enc_avc_create_encoder_output* pCreateEncoderOutput);
    mmlib_status DestroyEncoder(mmlib_handle pEncoder);

    // cap functions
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
    mmlib_enc_avc_level     GetMaxSupportedLevel() const;
    bool                    IsTransform8x8ModeSupportedInCabac() const;
    bool                    IsTransform8x8ModeSupportedInCavlc() const;
    uint32                  GetMaxNumL0ReferencesPPicture() const;
    uint32                  GetMaxNumL0ReferencesBPicture() const;
    uint32                  GetMaxNumL1References() const;
    uint32                  GetSupportedSliceControlModes() const;
    uint32                  GetSupportedDirectModes() const;

protected:
    void                    CalcCapsTableIdx();

    uint32                  m_avcCapTableIndex;
    /*static const AvcHWCaps  AvcHWCapsTable[]; */


private :

    DISALLOW_COPY_AND_ASSIGN(EncAvcConfig);
};

} // End of namespace MMLibNVE
