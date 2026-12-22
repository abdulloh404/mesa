/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encavcheaderencoder.h
* @brief header file for EncAvcHeaderEncoder class.
***************************************************************************************************
*/

#ifndef _ENCAVCHEADERENCODER_NVE_H
#define _ENCAVCHEADERENCODER_NVE_H

#include "enccommondefines.h"

namespace MMLibNVE
{

class EncEntropyEncoder;

/**
***************************************************************************************************
* @brief This class implements AVC header encoder.
*
* This class implements AVC header encoder
*
***************************************************************************************************
*/
class EncAvcHeaderEncoder : public BaseClass
{
public:

    struct SliceHeaderParams
    {
        mmlib_enc_avc_picture_type              picture_type;           ///< picture type
        const mmlib_enc_avc_slice_header_param* p_slice_header_param;   ///< pointer to mmlib slice header parameters
    };

    static uint32 ConvertAvcProfileToIdc(mmlib_enc_avc_profile profile);

    /// Constructor
    EncAvcHeaderEncoder(EncUtilClientSettings* pClientSettings);

    /// Destructor
    virtual ~EncAvcHeaderEncoder();

    void EncodeAud(mmlib_enc_avc_picture_type pictureType, uint8* pBuffer, uint32* pSize);
    void EncodeSps(const mmlib_enc_avc_sps_param& spsParams, const mmlib_enc_avc_vui_param* pVuiParams, uint8* pBuffer, uint32* pSize);
    void EncodePps(const mmlib_enc_avc_pps_param& ppsParams, uint8* pBuffer, uint32* pSize);
    mmlib_status EncodePrefixNalu(bool isIdr, bool isReferencePicture, uint32 temporalId, uint8* pBuffer, uint32* pSize, bool outputDword = true);
    mmlib_status EncodeSliceHeader(const mmlib_enc_avc_sps_param& spsParams, const mmlib_enc_avc_pps_param& ppsParams, const SliceHeaderParams& sliceHeaderParams, SliceHeader* pSliceHeaderInfo);

protected:

    static const uint32 BitsPerByte = 8;

    void EncodeHrdParams(EncEntropyEncoder& entropyEncoder, const mmlib_enc_avc_vui_param& vuiParams);
    void EncodeRefListModification(EncEntropyEncoder& entropyEncoder, const mmlib_enc_avc_ref_pic_mod_operation pRefListModificationOp[], uint32 numRefListModificationOp);

private:

    DISALLOW_COPY_AND_ASSIGN(EncAvcHeaderEncoder);
};

} // End of namespace MMLibNVE

#endif  //_ENCAVCHEADERENCODER_NVE_H
