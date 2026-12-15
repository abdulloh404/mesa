/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcconfig.h
* @brief header file for hevc configuration
***************************************************************************************************
*/
#pragma once
#include "encutility.h"
#include "encconfig.h"

namespace MMLibNVE
{

// forward declaration
class EncCommandPacker;

class EncHevcConfig : public EncConfig
{
public:
    ///> define the HWINfo table entry
    /*
    struct HWCaps
    {
    };
    */

    /// default constructor
    EncHevcConfig() = delete;

    EncHevcConfig(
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
    virtual ~EncHevcConfig();

    mmlib_status CreateEncoder(const mmlib_enc_hevc_create_encoder_input* pHevcCreateEncoderInput, mmlib_enc_hevc_create_encoder_output* pHevcCreateEncoderOutput);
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
    uint32                  GetSupportedTiers() const;
    mmlib_enc_hevc_level    GetMaxSupportedLevel() const;
    uint32                  GetMaxNumL0ReferencesPPicture() const;
    uint32                  GetMaxNumL0ReferencesBPicture() const;
    uint32                  GetMaxNumL1References() const;
    bool                    IsSaoSupported() const;
    bool                    IsTransformSkipSupported() const;
    bool                    IsAmpSupported() const;
    bool                    IsStrongIntraSmoothingRequired() const;
    bool                    IsMultiInstanceEncodeSupported() const;
    bool                    Is10BitQpRangeSupported() const;
    uint32                  GetCtbSize() const;
    uint32                  GetSupportedSliceControlModes() const;
    uint32                  GetMaxTransformHierarchyDepth() const;

protected:
    void                    CalcCapsTableIdx();

    uint32                  m_hevcCapTableIndex;
    /*static const HWCaps     HevcHWCapsTable[];*/

private:

    DISALLOW_COPY_AND_ASSIGN(EncHevcConfig);
};

} // End of namespace MMLibNVE
