/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encconfig.h
* @brief header file for common configuration
***************************************************************************************************
*/
#pragma once

#include "enccommondefines.h"
#include "mmlib_encode.h"

#define INVALID_CAPS_INDEX  0xffffffff ///invalid caps table index.

namespace MMLibNVE
{

// forward declaration
class EncCommandPacker;

class EncConfig : public BaseClass
{
public:
    // Define the HW capability types
    enum HWCapType
    {
        HWCapTypes_NVE = 0,
        HWCapTypes_Unknown  = 0xffffffff,
    };

    ///> define the HWINfo table entry
    /*
    struct HWCaps
    {
    };
    */

    /// default constructor
    EncConfig() = delete;

    EncConfig(
        EncUtilClientSettings* pClientSettings,
        uint32                 asicFamilyId,
        uint32                 asicRevisionId,
        uint32                 asicDeviceId,
        uint32                 hardwareMajorVersion,
        uint32                 hardwareMinorVersion,
        uint32                 hardwareRevision,
        uint32                 firmwareVersion,
        CodecType              codecType
        );


    /// destructor
    virtual ~EncConfig();

    // static functions
    static HWCapType    CalcHWCapType(uint32 asicRevisionId, uint32 asicDeviceId, uint32 hardwareMajorVersion, uint32 hardwareMinorVersion);

    // Enable additional feedback
    mmlib_status EnableAdditionalFeedback(const mmlib_enc_additional_feedback* pAdditionalFeedback);

    virtual mmlib_status QueryEncodeContextSizes(const mmlib_enc_encode_context_param* pEncodeContextParam, mmlib_enc_query_encode_context_sizes_output* pQueryEncodeContextSizesOutput);

    virtual mmlib_status QueryBitstreamBufferSize(mmlib_video_subsample chromasubsampling, mmlib_bit_depth bitDepth, uint32 width, uint32 height, uint32& bitstreamBufferSize, bool pcmEnabled = false) const;
    virtual mmlib_status QueryEncodeContextInfo(const mmlib_enc_encode_context_param* pEncodeContextParam, AOTContextInfo* pInfo) const;
    mmlib_status CreateCommandPacker(EncCommandPacker** ppCmdPacker) const;
    mmlib_status DestroyCommandPacker(EncCommandPacker* pCommandPacker) const;

    // cap functions
            bool                    IsEncodeSupported()                     const;
    virtual uint32                  GetMinPictureWidth()                    const = 0;
    virtual uint32                  GetMinPictureHeight()                   const = 0;
    virtual uint32                  GetMaxPictureWidth()                    const = 0;
    virtual uint32                  GetMaxPictureHeight()                   const = 0;
    virtual uint32                  GetPictureWidthAlignment()              const = 0;
    virtual uint32                  GetPictureHeightAlignment()             const = 0;
    virtual bool                    IsSliceOutputSupported()                const = 0;
            uint32                  GetMaxBitRate()                         const;
    virtual uint32                  GetMaxMbThroughput()                    const = 0;
    virtual uint32                  GetSupportedSubregionLayoutModes()      const = 0;
            uint32                  GetSupportedPictureFormats()            const;
            bool                    GetRequirePartitionedDpb()              const;
            bool                    GetRequireOpaqueReferenceFormat()       const;
            uint32                  GetWorstCaseBitstreamBufferSize()       const;
            uint32                  GetSoftwareContextBufferSize()          const;
            uint32                  GetAddressAlignment()                   const;
            uint32                  GetBufferSizeAlignment()                const;
            uint32                  GetFeedbackBufferSize(uint32 numFeedbackSlots) const;
            uint32                  GetSupportedRateControlMethods()        const;
            uint32                  GetMaxSupportedTemporalLayers()         const;
            uint32                  GetSupportedPreencodeModes()            const;
            uint32                  GetSupportedTwoPassSearchCenterMapModes() const;
            uint32                  GetSupportedVbaqModes()                 const;
            bool                    IsFWBasedQVBRSupported()                const;
            uint32                  GetSupportedQpMapTypes()                const;
            mmlib_enc_qp_map_format GetQpMapFormat()                        const;
            bool                    IsQpMapInt8InputSupported()             const;
            uint32                  GetQpMapBlockSize()                     const;
            mmlib_enc_search_center_map_type GetSearchCenterMapType()       const;
            uint32                  GetSupportedSubregionBufferModes()      const;

            uint32                  GetSupportedEncodeStatisticsTypes()     const;
            uint32                  GetSupportedIntraRefreshModes()         const;

            bool                    IsBlockQpDumpSupported()                const;
            bool                    IsReconstructedPictureDumpSupported()   const;
            bool                    IsReferencePictureInjectionSupported()  const;
            bool                    IsPreprocessRequired()                  const;
            bool                    IsBitDepthSupported(mmlib_bit_depth bitDepth) const;
            uint32                  GetSupportedBitDepths()                 const;
            bool                    IsChromaSubsamplingSupported(mmlib_video_subsample subsampling) const;
            bool                    IsTiledInputSupported()                 const;
            bool                    IsInitialQpSupported()                  const;

protected:
    void                CalcCapsTableIdx();
    bool                CheckFirmwareVersion(uint32 reportedFiremwareVersion) const;

    CodecType                       m_codecType;
    HWCapType                       m_hwCapType;
    uint32                          m_commonCapTableIndex;
    mmlib_enc_additional_feedback   m_additionalFeedback;  // Additional feedback
    /*static const HWCaps CommonHWCapsTable[];*/

    uint32          m_asicFamilyId;           // The ASIC family Id
    uint32          m_asicRevisionId;         // The ASIC revision Id
    uint32          m_asicDeviceId;           // The ASIC device Id
    uint32          m_hardwareMajorVersion;   // The major version of the encoder IP
    uint32          m_hardwareMinorVersion;   // The minor version of the encoder IP
    uint32          m_hardwareRevision;       // The revision(or variant) of the encoder IP
    uint32          m_firmwareVersion;        // The firmware version.

private:
    static constexpr uint32 BitstreamSizeLimit = 64 * 1024 * 1024;  ///< set to 64MB to prevent bitstream size from exceeding BSP range limit
    static constexpr uint32 AddressAlignmentInBytes = 256;
    static constexpr uint32 BufferSizeAlignmentInBytes = 8;
    static constexpr uint32 SoftwareContextBufferSize = 128 * 1024;          ///< 128KB in maximum
    DISALLOW_COPY_AND_ASSIGN(EncConfig);
};

} // End of namespace MMLibNVE
