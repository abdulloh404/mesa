/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enchevcheaderencoder.h
* @brief header file for EncHevcHeaderEncoder class.
***************************************************************************************************
*/

#ifndef _ENCHEVCHEADERENCODER_NVE_H
#define _ENCHEVCHEADERENCODER_NVE_H

#include "enccommondefines.h"
#include "encutility.h"

namespace MMLibNVE
{

class EncEntropyEncoder;

/**
***************************************************************************************************
* @brief This class implements HEVC header encoder.
*
* This class implements HEVC header encoder
*
***************************************************************************************************
*/
class EncHevcHeaderEncoder : public BaseClass
{
public:
    static const uint32 MaxNumLtrPictures = 16;
    static const uint32 MaxVpsSubLayers = 7;
    static const uint32 MaxCpbCnt = 32;
    static const uint32 MaxNumShortTermRefPicSets = 65;
    static const uint32 MaxNumDeltaPocs = 16;
    static const uint32 MaxNumLongTermRefPicsSps = 33;
    static const uint32 MaxNumRefListMod = 16;

    struct SliceHeaderParams
    {
        mmlib_enc_hevc_picture_type              picture_type;           ///< picture type
        const mmlib_enc_hevc_slice_header_param* p_slice_header_param;   ///< pointer to mmlib slice header parameters
    };

    /// Constructor
    EncHevcHeaderEncoder(EncUtilClientSettings* pClientSettings);

    /// Destructor
    virtual ~EncHevcHeaderEncoder();

    mmlib_status EncodeSeiDisplayColourVolume(const mmlib_enc_hevc_sei_mastering_display_colour_volume_param& displayColourVolume, uint8* pBuffer, uint32* pSize);
    mmlib_status EncodeSeiContentLightLevelInfo(const mmlib_enc_hevc_sei_content_light_level_param& contentLightLevelInfo, uint8* pBuffer, uint32* pSize);
    void EncodeAud(const mmlib_enc_hevc_aud_param& audParams, uint8* pBuffer, uint32* pSize);
    void EncodeVps(const mmlib_enc_hevc_vps_param& vpsParams, uint8* pBuffer, uint32* pSize);
    void EncodeSps(const mmlib_enc_hevc_sps_param& spsParams, const mmlib_enc_hevc_vui_param* pVuiParams, bool ppsDeblockingFilterDisabledFlag, uint8* pBuffer, uint32* pSize);
    void EncodePps(const mmlib_enc_hevc_pps_param& ppsParams, uint8* pBuffer, uint32* pSize);
    mmlib_status EncodeSliceHeader(const mmlib_enc_hevc_sps_param& spsParams, const mmlib_enc_hevc_pps_param& ppsParams, const SliceHeaderParams& sliceHeaderParams, SliceHeader* pSliceHeaderInfo);

protected:

    static const uint32 BitsPerByte = 8;

    void EncodeProfileTierLevel(EncEntropyEncoder& entropyEncoder, bool profilePresentFlag, bool generalTierFlag, mmlib_enc_hevc_profile profileIdc, mmlib_enc_hevc_level levelIdc, uint32 maxNumSubLayersMinus1);
    uint32 EncodeShortTermRps(EncEntropyEncoder& entropyEncoder, const mmlib_enc_hevc_short_term_ref_pic_set& stRefPicSet, uint32 indexRps, uint32 numShortTermRefPicSets);
    void EncodeHrdParams(EncEntropyEncoder& entropyEncoder, const mmlib_enc_hevc_hrd_param& hrdParams, bool cprmsPresentFlag, uint32 vpsMaxSubLayersMinus1);
    void EncodeSubLayerHrdParameters(EncEntropyEncoder& entropyEncoder, const mmlib_enc_hevc_sub_layer_hrd_param& subLayerHrdParameters, uint32 cpbCntMinus1, bool subPicHrdParamsPresent);
private:

    DISALLOW_COPY_AND_ASSIGN(EncHevcHeaderEncoder);
};

} // End of namespace MMLibNVE

#endif  //_ENCHEVCHEADERENCODER_NVE_H
