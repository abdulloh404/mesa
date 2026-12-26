/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  EncNveCommandPacker.cpp
* @brief Contains the implementation for EncNveCommandPacker class.
***************************************************************************************************
*/

#include "encutility.h"

#include "nve/nve_enc_fw_if.h"
#include "nve/nve_enc_fw_if_d3d.h"
#include "nve/nve_enc_fw_if_inst.h"
#include "enccommandpacker.h"
#include "encnvecommandpacker.h"

using namespace MMLibNVE;

// The QP map format is patched straight from PatchMode::BaseIs8Bpp (1 for a one-byte-per-pixel image).
static_assert((ENC__QP_MAP_FORMAT__INT16_Q7 == 0) && (ENC__QP_MAP_FORMAT__INT8 == 1),
              "BaseIs8Bpp patch values must equal the firmware QP map formats");

/**
***************************************************************************************************
*   EncNveCommandPacker::ConvertCodecType
*
*   @brief
*       Convert CodecType to firmware interface ENC__ENCODE_STANDARD__*
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::ConvertCodecType(CodecType codecType, uint32* fwCodecType)
{
    switch (codecType)
    {
    case CodecType::CodecType_AVC:
        *fwCodecType = ENC__ENCODE_STANDARD__H264;
        break;

    case CodecType::CodecType_HEVC:
        *fwCodecType = ENC__ENCODE_STANDARD__HEVC;
        break;

    case CodecType::CodecType_AV1:
        *fwCodecType = ENC__ENCODE_STANDARD__AV1;
        break;

    default:
        return MMLIB_STATUS_INVALID_PARAM;
    }

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::ConvertChromaSubSampling
*
*   @brief
*       Convert ChromaSubSampling to firmware interface ENC__CHROMA_SUBSAMPLING__*
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::ConvertChromaSubSampling(mmlib_video_subsample chromaSubSampling, uint32* fwChromaSubSampling)
{
    switch (chromaSubSampling)
    {
    case MMLIB_YUV_420:
        *fwChromaSubSampling = ENC__CHROMA_SUBSAMPLING__420;
        break;
    case MMLIB_YUV_444:
        *fwChromaSubSampling = ENC__CHROMA_SUBSAMPLING__444;
        break;
    case MMLIB_YUV_422:
    case MMLIB_YUV_400:
    default:
        return MMLIB_STATUS_INVALID_PARAM;
    }
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::ConvertColorBitDepth
*
*   @brief
*       Convert ColorBitDepth to firmware interface ENC__BIT_DEPTH__*
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::ConvertColorBitDepth(mmlib_bit_depth bitDepth, uint32* fwColorBitDepth)
{
    switch (bitDepth)
    {
    case MMLIB_BIT_DEPTH_8:
        *fwColorBitDepth = ENC__BIT_DEPTH__8;
        break;
    case MMLIB_BIT_DEPTH_10:
        *fwColorBitDepth = ENC__BIT_DEPTH__10;
        break;
    default:
        return MMLIB_STATUS_INVALID_PARAM;
    }
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::GetEncodeFrameSize
*
*   @brief
*       Get frame size which is based on FW header
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::GetEncodeFrameSize(
    CodecType codec,
    mmlib_video_subsample chromasubsampling,
    mmlib_bit_depth bitDepth,
    uint32 width,
    uint32 height,
    uint32& size)
{
    uint32 fwCodec = ENC__ENCODE_STANDARD__H264;
    uint32 fwChromasubsampling = ENC__CHROMA_SUBSAMPLING__420;
    uint32 fwBitDepth = ENC__BIT_DEPTH__8;
    mmlib_status status = MMLIB_STATUS_OK;

    status = ConvertCodecType(codec, &fwCodec);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }
    status = ConvertChromaSubSampling(chromasubsampling, &fwChromasubsampling);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }
    status = ConvertColorBitDepth(bitDepth, &fwBitDepth);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    ENC__CALCULATE_RECONSTRUCTED_PICTURE_BUFFER_SIZE(\
        fwCodec, \
        width, \
        height, \
        fwChromasubsampling, \
        fwBitDepth, \
        size)

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::GetEncodeContextSize
*
*   @brief
*       Get context buffer size which is based on FW header
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::GetEncodeContextSize(
    CodecType codecType,
    const mmlib_enc_encode_context_param* pEncodeContextParam,
    AOTContextInfo* pInfo)
{
    uint32 codec = ENC__ENCODE_STANDARD__H264;
    uint32 chromasubsampling = ENC__CHROMA_SUBSAMPLING__420;
    uint32 bitDepth = ENC__BIT_DEPTH__8;
    mmlib_status status = MMLIB_STATUS_OK;

    status = ConvertCodecType(codecType, &codec);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }
    status = ConvertChromaSubSampling(pEncodeContextParam->chroma_subsampling, &chromasubsampling);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }
    status = ConvertColorBitDepth(pEncodeContextParam->bit_depth, &bitDepth);
    if (status != MMLIB_STATUS_OK)
    {
        return status;
    }

    // sessionLevelEncodeContext
    ENC__CALCULATE_ENCODE_CONTEXT_BUFFER_SIZE( \
        codec, \
        pEncodeContextParam->picture_width, \
        pEncodeContextParam->picture_height, \
        pInfo->sessionLevelEncodeContext.size)

    // sessionLevelMetadata
    pInfo->sessionLevelMetadata.size = 256; // placeholder

    // frameLevelMetadata
    ENC__CALCULATE_FRAME_CONTEXT_BUFFER_SIZE( \
        codec, \
        pEncodeContextParam->picture_width, \
        pEncodeContextParam->picture_height, \
        pInfo->frameLevelMetadata.size)

    // referencePictureBuffer
    ENC__CALCULATE_RECONSTRUCTED_PICTURE_BUFFER_SIZE( \
        codec, \
        pEncodeContextParam->picture_width, \
        pEncodeContextParam->picture_height, \
        chromasubsampling, \
        bitDepth, \
        pInfo->referencePictureBuffer.size)

    static_assert(IsPowerOfTwo(ContextBufferAlignment), "ContextBufferAlignment must be a power of two");

    pInfo->sessionLevelEncodeContext.size = AlignUp(pInfo->sessionLevelEncodeContext.size, ContextBufferAlignment);
    pInfo->sessionLevelMetadata.size      = AlignUp(pInfo->sessionLevelMetadata.size, ContextBufferAlignment);
    pInfo->frameLevelMetadata.size        = AlignUp(pInfo->frameLevelMetadata.size, ContextBufferAlignment);
    pInfo->referencePictureBuffer.size    = AlignUp(pInfo->referencePictureBuffer.size, ContextBufferAlignment);

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::GetFeedbackBufferSize
*
*   @brief
*       Get Feedback buffer size which is based on FW header
*
*   @return
*       uint32
*
***************************************************************************************************
*/
const uint32 EncNveCommandPacker::GetFeedbackBufferSize(
    EncUtilClientSettings*                  pClientSettings,
    const mmlib_enc_additional_feedback*    pAdditionalFeedback,
    const uint32                            numFeedbackSlots
)
{
    uint32 bufferSize = sizeof(enc_feedback_t);

    for (uint32 i = 0; i < pAdditionalFeedback->num_additional_feedbacks; i++)
    {
        switch (pAdditionalFeedback->additional_feedback[i].feedback_type)
        {
        case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_CUSTOM:
            bufferSize += pAdditionalFeedback->additional_feedback[i].feedback_size;
            break;

        case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA:
            bufferSize += (sizeof(enc_d3d12_metadata_feedback_t) + sizeof(enc_d3d12_metadata_header_t));
            break;

        case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA_AV1:
            bufferSize += (sizeof(enc_d3d12_metadata_feedback_av1_t) + sizeof(enc_d3d12_metadata_header_t));
            break;

        case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_PERFORMANCE_PROFILING:
            bufferSize += sizeof(enc_performance_profiling_feedback_t);
            break;

        default:
            GLOBAL_ASSERT_MESSAGE(pClientSettings, false, L"EncNveCommandPacker::GetFeedbackBufferSize(): Unexpected feedback type.");
        }
    }

    if (numFeedbackSlots > 1)
    {
        bufferSize = static_cast<uint32>(sizeof(uint32) + static_cast<uint64>(bufferSize) * numFeedbackSlots);
    }
    return bufferSize;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::CheckFirmwareInterfaceVersion
*
*   @brief
*       return true if reported firmware version is matching encode core FW version,
*
*   @return
*       bool
*
***************************************************************************************************
*/
const bool EncNveCommandPacker::CheckFirmwareInterfaceVersion(
    EncUtilClientSettings*  pClientSettings,
    uint32                  reportedFirmwareVersion
)
{
    //TODO: (nve) Support Firmware Version.
    return true;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::EncNveCommandPacker
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncNveCommandPacker::EncNveCommandPacker(
    EncUtilClientSettings*                  pClientSettings,
    CodecType                               codecType,                      ///< [in] codec type
    const mmlib_enc_additional_feedback*    pAdditionalFeedback             ///< [in] additional feedback
)
    :
    EncCommandPacker(
        pClientSettings,
        codecType,
        pAdditionalFeedback),
    m_offsetCurrentTaskInfo(0),
    m_chromaSubSampling(MMLIB_YUV_420),
    m_bitDepth(MMLIB_BIT_DEPTH_8)
{
}


/**
***************************************************************************************************
*   EncNveCommandPacker::~EncNveCommandPacker
*
*   @brief
*       Destructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncNveCommandPacker::~EncNveCommandPacker()
{
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbSessionPackage
*
*   @brief
*       Add sesssion info
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbSessionPackage(
    mmlib_handle    softwareContextBufferObj,
    bool            isFreshSession,
    const uint32    dataOffset)
{
    enc_session_package_t* pSessionPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__SESSION_PACKAGE,
                                         sizeof(enc_session_package_t),
                                         reinterpret_cast<void**>(&pSessionPackage));

    if (status == MMLIB_STATUS_OK && pSessionPackage != nullptr)
    {
        MemSet(pSessionPackage, 0, sizeof(enc_session_package_t));

        pSessionPackage->interface_version = (AMDENC_FIRMWARE_VERSION_MAJOR << 16) |
                                             AMDENC_FIRMWARE_VERSION_MINOR;

        pSessionPackage->is_fresh_session = isFreshSession ? 1 : 0;

        PatchInfo patchInfoList[] =
        {
            { PatchMode::BaseAddressHi, GET_PATCH_INFO(pSessionPackage, sw_context_address_hi) },
            { PatchMode::BaseAddressLo, GET_PATCH_INFO(pSessionPackage, sw_context_address_lo) }
        };
        status = CopyToCommandPatchList(softwareContextBufferObj,
                                        sizeof(patchInfoList) / sizeof(PatchInfo),
                                        patchInfoList,
                                        dataOffset);
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbTaskInfoPackage
*
*   @brief
*       Start a task
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbTaskInfoPackage(
    uint32  taskID,                              ///< [in] task ID
    uint32  allowedMaxNumFeedbacks               ///< [in] allowed maximum number of feedbacks
)
{
    m_offsetCurrentTaskInfo  = GetCommandDataSize();

    enc_task_info_t* pCurrentTaskInfo = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__TASK_INFO,
                                         sizeof(enc_task_info_t),
                                         reinterpret_cast<void**>(&pCurrentTaskInfo));

    if (status == MMLIB_STATUS_OK && pCurrentTaskInfo != nullptr)
    {
        MemSet(pCurrentTaskInfo, 0, sizeof(enc_task_info_t));

        pCurrentTaskInfo->allowed_max_num_feedbacks = allowedMaxNumFeedbacks;
        pCurrentTaskInfo->task_id                   = taskID;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamEncodeContextAOT
*
*   @brief
*       Add encode context buffer IB package for AOT
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamEncodeContextAOT(
    const EncodeContextBufferInfoAOT*   pEncodeContextBufferInfoAOT,        ///< [in] encode context buffer info
    mmlib_handle                        encodeContextBufferHandle,          ///< [in] encode context buffer handle
    uint32                              encodeContextBufferOffset           ///< [in] encode context buffer offset
)
{
    if (pEncodeContextBufferInfoAOT == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): pEncodeContextBufferInfoAOT is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    if (pEncodeContextBufferInfoAOT->pRefFrameInfo == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): pEncodeContextBufferInfoAOT->pRefFrameInfo is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    enc_encode_context_buffer_t* pEncodeContextBufferPackage = nullptr;
    status = PackingRoutine(IB_PARAM__ENCODE_CONTEXT_BUFFER,
                            sizeof(enc_encode_context_buffer_t),
                            reinterpret_cast<void**>(&pEncodeContextBufferPackage));

    if ((status == MMLIB_STATUS_OK) && (pEncodeContextBufferPackage != nullptr))
    {
        MemSet(pEncodeContextBufferPackage, 0, sizeof(enc_encode_context_buffer_t));

        if (pEncodeContextBufferInfoAOT->aotContextInfo.sessionLevelEncodeContext.size != 0)
        {
            PatchInfo patchInfoList[] =
            {
                { PatchMode::BaseAddressHi, GET_PATCH_INFO(pEncodeContextBufferPackage, encode_context_address_hi) },
                { PatchMode::BaseAddressLo, GET_PATCH_INFO(pEncodeContextBufferPackage, encode_context_address_lo) }
            };
            status = CopyToCommandPatchList(encodeContextBufferHandle,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            encodeContextBufferOffset);
            if (status != MMLIB_STATUS_OK)
            {
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): Failed to copy command patch list of EncodeContext.");
                return status;
            }
        }

        if (pEncodeContextBufferInfoAOT->numReconstructedPictures > ENC__MAX_NUM_RECONSTRUCTED_PICTURES)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): pEncodeContextBufferInfoAOT->numReconstructedPictures exceed limit.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        for (uint32 index = 0; index < pEncodeContextBufferInfoAOT->numReconstructedPictures; index++)
        {
            enc_reconstructed_picture_t* pReconstructedPicture = nullptr;
            status = PackingRoutine(IB_PARAM__RECONSTRUCTED_PICTURE,
                                    sizeof(enc_reconstructed_picture_t),
                                    reinterpret_cast<void**>(&pReconstructedPicture));

            if ((status != MMLIB_STATUS_OK) || (pReconstructedPicture == nullptr))
            {
                return status;
            }

            MemSet(pReconstructedPicture, 0, sizeof(enc_reconstructed_picture_t));

            pReconstructedPicture->index = index;

            mmlib_handle reconPicHandle = pEncodeContextBufferInfoAOT->pRefFrameInfo[index].referencePictureObj;
            if (reconPicHandle != nullptr)
            {
                PatchInfo patchInfoListLuma[] =
                {
                    { PatchMode::BaseAddressHi, GET_PATCH_INFO(pReconstructedPicture, address_hi) },
                    { PatchMode::BaseAddressLo, GET_PATCH_INFO(pReconstructedPicture, address_lo) }
                };
                status = CopyToCommandPatchList(reconPicHandle,
                                                sizeof(patchInfoListLuma) / sizeof(PatchInfo),
                                                patchInfoListLuma,
                                                0);

                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): Failed to copy command patch list of ReconLuma.");
                    return status;
                }
            }

            mmlib_handle frameLevelMetadataHandle =
                pEncodeContextBufferInfoAOT->pRefFrameInfo[index].frameLevelMetadataBufferObj;
            if (frameLevelMetadataHandle != nullptr)
            {
                PatchInfo patchInfoListFrameMetadata[] =
                {
                    { PatchMode::BaseAddressHi, GET_PATCH_INFO(pReconstructedPicture, frame_context_buffer_addr_hi) },
                    { PatchMode::BaseAddressLo, GET_PATCH_INFO(pReconstructedPicture, frame_context_buffer_addr_lo) }
                };
                status = CopyToCommandPatchList(frameLevelMetadataHandle,
                                                sizeof(patchInfoListFrameMetadata) / sizeof(PatchInfo),
                                                patchInfoListFrameMetadata,
                                                0);
                if (status != MMLIB_STATUS_OK)
                {
                    ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamEncodeContextAOT(): Failed to copy command patch list of FrameEncodeContext.");
                    return status;
                }
            }

            pReconstructedPicture->is_longterm = pEncodeContextBufferInfoAOT->pRefFrameInfo[index].isLongterm;
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamFeedbackBuffer
*
*   @brief
*       Add feedback buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamFeedbackBuffer(
    mmlib_handle feedbackBufferHandle,     ///< [in] feedback buffer handle
    uint32       numFeedbackSlots          ///< [in] number of feedback slots
)
{
    enc_feedback_buffer_t* pFeedbackBufferPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__FEEDBACK_BUFFER,
                                         sizeof(enc_feedback_buffer_t),
                                         reinterpret_cast<void**>(&pFeedbackBufferPackage));

    if ((status == MMLIB_STATUS_OK) && (pFeedbackBufferPackage != nullptr))
    {
        MemSet(pFeedbackBufferPackage, 0, sizeof(enc_feedback_buffer_t));

        pFeedbackBufferPackage->mode = (numFeedbackSlots > 1) ?
            ENC__FEEDBACK_BUFFER_MODE__MULTISLOT : ENC__FEEDBACK_BUFFER_MODE__LINEAR;
        pFeedbackBufferPackage->feedback_buffer_size = numFeedbackSlots;
        pFeedbackBufferPackage->feedback_data_size = GetFeedbackBufferSize(m_pClientSettings, &m_additionalFeedback, 1);
        PatchInfo patchInfoList[] =
        {
            { PatchMode::BaseAddressHi, GET_PATCH_INFO(pFeedbackBufferPackage, feedback_buffer_address_hi) },
            { PatchMode::BaseAddressLo, GET_PATCH_INFO(pFeedbackBufferPackage, feedback_buffer_address_lo) }
        };
        status = CopyToCommandPatchList(feedbackBufferHandle,
                                        sizeof(patchInfoList) / sizeof(PatchInfo),
                                        patchInfoList,
                                        0);
    }

    if ((m_additionalFeedback.num_additional_feedbacks > 0) && (status == MMLIB_STATUS_OK))
    {
        enc_feedback_buffer_additional_t* pAdditionalFeedbackBufferPackage = nullptr;
        status = PackingRoutine(IB_PARAM__FEEDBACK_BUFFER_ADDITIONAL,
                                sizeof(enc_feedback_buffer_additional_t),
                                reinterpret_cast<void**>(&pAdditionalFeedbackBufferPackage));

        if ((status == MMLIB_STATUS_OK) && (pAdditionalFeedbackBufferPackage != nullptr))
        {
            for (uint32 i = 0; i < m_additionalFeedback.num_additional_feedbacks; i++)
            {
                switch (m_additionalFeedback.additional_feedback[i].feedback_type)
                {
                case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA:
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_type =
                        ENC__FEEDBACK_TYPE__D3D12_METADATA;
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_data_size =
                        sizeof(enc_d3d12_metadata_feedback_t) + sizeof(enc_d3d12_metadata_header_t);
                    break;

                case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_D3D12_METADATA_AV1:
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_type =
                        ENC__FEEDBACK_TYPE__D3D12_METADATA_AV1;
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_data_size =
                        sizeof(enc_d3d12_metadata_feedback_av1_t) + sizeof(enc_d3d12_metadata_header_t);
                    break;

                case MMLIB_ENC_ADDITIONAL_FEEDBACK_TYPE_PERFORMANCE_PROFILING:
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_type =
                        ENC__FEEDBACK_TYPE__PERFORMANCE_PROFILING;
                    pAdditionalFeedbackBufferPackage->additional_feedback_table[i].feedback_data_size =
                        sizeof(enc_performance_profiling_feedback_t);
                    break;

                default:
                    ASSERT_MESSAGE(false, L"EncAT2CommandPacker::AddIbParamFeedbackBuffer(): Unexpected additional feedback type.");
                    return MMLIB_STATUS_UNSUPPORTED;
                }
            }

            if (m_additionalFeedback.num_additional_feedbacks < ENC__MAX_NUM_ADDITIONAL_FEEDBACKS)
            {
                pAdditionalFeedbackBufferPackage->additional_feedback_table[m_additionalFeedback.num_additional_feedbacks].feedback_type =
                    ENC__FEEDBACK_TYPE__NONE;
            }
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamBitstreamBuffer
*
*   @brief
*       Add bitstream buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamBitstreamBuffer(
    uint32          bitstreamRingBufferSize,    ///< [in] the total size of the bitstream buffer
    mmlib_handle    bitstreamBufferHandle,      ///< [in] bitstream buffer handle
    const uint32    bitstreamBufferOffset       ///< [in] bitstream buffer offset
)
{
    enc_video_bitstream_buffer_t* pBitstreamBufferPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__VIDEO_BITSTREAM_BUFFER,
                                         sizeof(enc_video_bitstream_buffer_t),
                                         reinterpret_cast<void**>(&pBitstreamBufferPackage));

    if ((status == MMLIB_STATUS_OK) && (pBitstreamBufferPackage != nullptr))
    {
        MemSet(pBitstreamBufferPackage, 0, sizeof(enc_video_bitstream_buffer_t));

        pBitstreamBufferPackage->mode = ENC__VIDEO_BITSTREAM_BUFFER_MODE__LINEAR;
        pBitstreamBufferPackage->video_bitstream_buffer_size = bitstreamRingBufferSize;
        pBitstreamBufferPackage->video_bitstream_data_offset = 0;
        PatchInfo patchInfoList[] =
        {
            { PatchMode::BaseAddressHi, GET_PATCH_INFO(pBitstreamBufferPackage, video_bitstream_buffer_address_hi) },
            { PatchMode::BaseAddressLo, GET_PATCH_INFO(pBitstreamBufferPackage, video_bitstream_buffer_address_lo) }
        };
        status = CopyToCommandPatchList(bitstreamBufferHandle,
                                        sizeof(patchInfoList) / sizeof(PatchInfo),
                                        patchInfoList,
                                        bitstreamBufferOffset);
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamSessionInit
*
*   @brief
*       Add session init IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamSessionInit(
    const SessionInit* pSessionInit                   ///< [in] session init info
)
{
    if (pSessionInit == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamSessionInit(): pSessionInit is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_session_init_t* pSessionInitPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__SESSION_INIT,
                                         sizeof(enc_session_init_t),
                                         reinterpret_cast<void**>(&pSessionInitPackage));

    if ((status == MMLIB_STATUS_OK) && (pSessionInitPackage != nullptr))
    {
        MemSet(pSessionInitPackage, 0, sizeof(enc_session_init_t));

        status = ConvertCodecType(m_codecType, &pSessionInitPackage->encode_standard);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamSessionInit(): Unexpected codec type.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        if ((pSessionInit->pictureWidth == 0) ||
            (pSessionInit->pictureHeight == 0))
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamSessionInit(): Unexpected input resolution.");
            return MMLIB_STATUS_INVALID_PARAM;
        }
        pSessionInitPackage->input_width = pSessionInit->pictureWidth;
        pSessionInitPackage->input_height = pSessionInit->pictureHeight;
        pSessionInitPackage->slice_output_enabled = pSessionInit->sliceOutputEnabled ? 1 : 0;

        status = ConvertChromaSubSampling(pSessionInit->chromaSubSampling, &pSessionInitPackage->chroma_subsampling);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamSessionInit(): Unexpected chroma subsampling.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        status = ConvertColorBitDepth(pSessionInit->bitDepth, &pSessionInitPackage->bit_depth);
        if (status != MMLIB_STATUS_OK)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamSessionInit(): Unexpected bit depth.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        m_chromaSubSampling = pSessionInit->chromaSubSampling;
        m_bitDepth          = pSessionInit->bitDepth;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamLayerControl
*
*   @brief
*       Add layer control IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamLayerControl(
    uint32 maxNumTemporalLayers,                        ///< [in] maximum temporal layers
    uint32 numTemporalLayers,                           ///< [in] number of temporal layers
    bool enablePerTemporalLayerRc                       ///< [in] per-temporal-layer RC setting; false for global RC
)
{
    enc_layer_control_t* pLayerControlPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__LAYER_CONTROL,
                                         sizeof(enc_layer_control_t),
                                         reinterpret_cast<void**>(&pLayerControlPackage));
    if ((status == MMLIB_STATUS_OK) && (pLayerControlPackage != nullptr))
    {
        MemSet(pLayerControlPackage, 0, sizeof(enc_layer_control_t));

        pLayerControlPackage->max_num_temporal_layers = maxNumTemporalLayers;
        pLayerControlPackage->num_temporal_layers = numTemporalLayers;
        pLayerControlPackage->enable_per_temporal_layer_rc = enablePerTemporalLayerRc ? 1u : 0u;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamLayerSelect
*
*   @brief
*       Add layer select IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamLayerSelect(
    uint32 temporalLayerIndex                           ///< [in] temporal layer index
)
{
    enc_layer_select_t* pLayerSelectPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__LAYER_SELECT,
                                         sizeof(enc_layer_select_t),
                                         reinterpret_cast<void**>(&pLayerSelectPackage));
    if ((status == MMLIB_STATUS_OK) && (pLayerSelectPackage != nullptr))
    {
        MemSet(pLayerSelectPackage, 0, sizeof(enc_layer_select_t));

        pLayerSelectPackage->temporal_layer_index = temporalLayerIndex;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAvcSliceControl
*
*   @brief
*       Add slice control IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAvcSliceControl(
    const H264SliceInfo* pSliceInfo
)
{
    if (pSliceInfo == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAvcSliceControlEx(): pSliceInfo is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    if (pSliceInfo->sliceControlMode == MMLIB_ENC_AVC_SLICE_CONTROL_MODE_VARIABLE_MB)
    {
        enc_h264_slice_control_t* pSliceControlPackage = nullptr;
        status = PackingRoutine(IB_PARAM__H264_SLICE_CONTROL,
                                sizeof(enc_h264_slice_control_t),
                                reinterpret_cast<void**>(&pSliceControlPackage));
        if ((status == MMLIB_STATUS_OK) && (pSliceControlPackage != nullptr))
        {
            MemSet(pSliceControlPackage, 0, sizeof(enc_h264_slice_control_t));

            pSliceControlPackage->slice_control_mode = ENC_H264__SLICE_CONTROL_MODE__VARIABLE_MBS;
            pSliceControlPackage->num_slices = pSliceInfo->numSlices;
            for (uint32 i = 0; i < pSliceInfo->numSlices; i++)
            {
                pSliceControlPackage->slice_info[i].num_mbs_per_slice = pSliceInfo->sliceSizesArray[i];
            }
        }
    }
    else
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamHevcSliceControl
*
*   @brief
*       Add slice control IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamHevcSliceControl(
    const HevcSliceInfo* pSliceInfo
)
{
    if (pSliceInfo == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamHevcSliceControlEx(): pSliceInfo is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    if (pSliceInfo->sliceControlMode == MMLIB_ENC_HEVC_SLICE_CONTROL_MODE_VARIABLE_CTB)
    {
        enc_hevc_slice_control_t* pSliceControlPackage = nullptr;
        status = PackingRoutine(IB_PARAM__HEVC_SLICE_CONTROL,
                                sizeof(enc_hevc_slice_control_t),
                                reinterpret_cast<void**>(&pSliceControlPackage));

        if (status == MMLIB_STATUS_OK)
        {
            pSliceControlPackage->slice_control_mode = ENC_HEVC__SLICE_CONTROL_MODE__VARIABLE_CTBS;

            pSliceControlPackage->num_slice_segments = pSliceInfo->numSliceSegments;
            for (uint32 i = 0; i < pSliceInfo->numSliceSegments; i++)
            {
                pSliceControlPackage->slice_segment_info[i].num_ctbs_per_segment =
                    pSliceInfo->sliceSegmentInfo[i].numCtbsPerSegment;
                pSliceControlPackage->slice_segment_info[i].is_independent =
                    pSliceInfo->sliceSegmentInfo[i].isIndependent;
            }
        }
    }
    else
    {
        status = MMLIB_STATUS_INVALID_PARAM;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAvcSpecMisc
*
*   @brief
*       Add spec misc IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAvcSpecMisc(
    const AvcSpecMisc* pSpecMisc                       ///< [in] spec misc info
)
{
    if (pSpecMisc == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAvcSpecMisc(): pSpecMisc is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_h264_spec_misc_t* pSpecMiscPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__H264_SPEC_MISC,
                                         sizeof(enc_h264_spec_misc_t),
                                         reinterpret_cast<void**>(&pSpecMiscPackage));

    if ((status == MMLIB_STATUS_OK) && (pSpecMiscPackage != nullptr))
    {
        MemSet(pSpecMiscPackage, 0, sizeof(enc_h264_spec_misc_t));

        pSpecMiscPackage->constrained_intra_pred_flag = pSpecMisc->constrainedIntraPredFlag;
        pSpecMiscPackage->entropy_coding_mode_flag = pSpecMisc->enableCabac ? 1 : 0;
        pSpecMiscPackage->cabac_init_idc = pSpecMisc->cabacInitIdc;
        pSpecMiscPackage->transform_8x8_mode = pSpecMisc->allowTransform8x8Mode ? 1 : 0;
        pSpecMiscPackage->level_idc = pSpecMisc->level;
        pSpecMiscPackage->weighted_bipred_idc = pSpecMisc->weightedBiPredIdc;
        pSpecMiscPackage->direct_spatial_mv_pred_flag = pSpecMisc->directSpatialMvPredFlag;

        // De-blocking filter params
        pSpecMiscPackage->disable_deblocking_filter_idc = pSpecMisc->deblockingFilterDisabled ? 1 : 0;
        pSpecMiscPackage->beta_offset_div2 = pSpecMisc->betaOffsetDiv2;
        pSpecMiscPackage->alpha_c0_offset_div2 = pSpecMisc->alphaC0OffsetDiv2;
        pSpecMiscPackage->chroma_qp_index_offset = pSpecMisc->cbQpOffset;
        pSpecMiscPackage->second_chroma_qp_index_offset = pSpecMisc->crQpOffset;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamHevcSpecMisc
*
*   @brief
*       Add spec misc IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamHevcSpecMisc(
    const HevcSpecMisc* pSpecMisc                       ///< [in] spec misc info
)
{
    if (pSpecMisc == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamHevcSpecMisc(): pSpecMisc is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_hevc_spec_misc_t* pSpecMiscPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__HEVC_SPEC_MISC,
                                         sizeof(enc_hevc_spec_misc_t),
                                         reinterpret_cast<void**>(&pSpecMiscPackage));
    if ((status == MMLIB_STATUS_OK) && (pSpecMiscPackage != nullptr))
    {
        MemSet(pSpecMiscPackage, 0, sizeof(enc_hevc_spec_misc_t));

        pSpecMiscPackage->strong_intra_smoothing_enabled = pSpecMisc->strongIntraSmoothingEnabled ? 1 : 0;
        pSpecMiscPackage->constrained_intra_pred_enabled = pSpecMisc->constrainedIntraPredFlag ? 1 : 0;
        pSpecMiscPackage->cabac_init_flag = pSpecMisc->cabacInitFlag;
        pSpecMiscPackage->cu_qp_delta_enabled = pSpecMisc->cuQpDeltaEnabledFlag ? 1 : 0;
        pSpecMiscPackage->intra_pcm_enabled = pSpecMisc->pcmEnabledFlag ? 1 : 0;
        pSpecMiscPackage->temporal_mvp_enabled = pSpecMisc->temporalMvpEnabled ? 1 : 0;

        // Loop Filter params
        pSpecMiscPackage->loop_filter_across_slices_enabled = pSpecMisc->loopFilterAcrossSlicesEnabled;
        pSpecMiscPackage->deblocking_filter_disabled = pSpecMisc->deblockingFilterDisabled;
        pSpecMiscPackage->beta_offset_div2 = pSpecMisc->betaOffsetDiv2;
        pSpecMiscPackage->tc_offset_div2 = pSpecMisc->tcOffsetDiv2;
        pSpecMiscPackage->cb_qp_offset = pSpecMisc->cbQpOffset;
        pSpecMiscPackage->cr_qp_offset = pSpecMisc->crQpOffset;
        pSpecMiscPackage->disable_luma_sao = pSpecMisc->disableSao;
        pSpecMiscPackage->disable_chroma_sao = pSpecMisc->disableSao;
        pSpecMiscPackage->diff_cu_qp_delta_depth = pSpecMisc->diffCuQpDeltaDepth;
        pSpecMiscPackage->pps_cb_qp_offset = pSpecMisc->ppsCbQpOffset;
        pSpecMiscPackage->pps_cr_qp_offset = pSpecMisc->ppsCrQpOffset;
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAv1SpecMisc
*
*   @brief
*       Add AV1 misc IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAv1SpecMisc(
    const Av1SpecMisc& specMisc                         ///< [in] spec misc info
)
{
    enc_av1_spec_misc_t* pSpecMiscPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__AV1_SPEC_MISC,
                                         sizeof(enc_av1_spec_misc_t),
                                         reinterpret_cast<void**>(&pSpecMiscPackage));

    if ((status == MMLIB_STATUS_OK) && (pSpecMiscPackage != nullptr))
    {
        MemSet(pSpecMiscPackage, 0, sizeof(enc_av1_spec_misc_t));

        pSpecMiscPackage->palette_mode_enable = specMisc.enablePaletteMode ? 1 : 0;

        switch (specMisc.motionVectorPrecision)
        {
        case Av1MotionVectorPrecision::AllowHighPrecision:
            pSpecMiscPackage->mv_precision = ENC_AV1__MV_PRECISION__ALLOW_HIGH_PRECISION;
            break;

        case Av1MotionVectorPrecision::DisallowHighPrecision:
            pSpecMiscPackage->mv_precision = ENC_AV1__MV_PRECISION__DISALLOW_HIGH_PRECISION;
            break;

        case Av1MotionVectorPrecision::ForceIntegerMotionVector:
            pSpecMiscPackage->mv_precision = ENC_AV1__MV_PRECISION__FORCE_INTEGER_MV;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1SpecMisc(): unexpected motion vector precision.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        switch (specMisc.cdefMode)
        {
        case Av1CdefMode::Disable:
            pSpecMiscPackage->cdef_mode = ENC_AV1__CDEF_MODE__DISABLE;
            break;

        case Av1CdefMode::EnableDefault:
            pSpecMiscPackage->cdef_mode = ENC_AV1__CDEF_MODE__ENABLE_DEFAULT;
            break;

        case Av1CdefMode::EnableExplicit:           // for instrumental use
            pSpecMiscPackage->cdef_mode = ENC_AV1__CDEF_MODE__ENABLE_EXPLICIT;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1SpecMisc(): unexpected cdef mode.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        pSpecMiscPackage->disable_frame_end_update_cdf = specMisc.disableFrameEndUpdateCdf ? 1 : 0;
        pSpecMiscPackage->allow_intrabc = specMisc.allowIntraBc;
        pSpecMiscPackage->disallow_skip_mode = specMisc.disallowSkipMode;
        pSpecMiscPackage->delta_q_y_dc = specMisc.deltaQYDc;
        pSpecMiscPackage->use_ref_frame_mvs = specMisc.useRefFrameMvs ? 1 : 0;

        if ((specMisc.deltaQUDc == specMisc.deltaQVDc) && (specMisc.deltaQUAc == specMisc.deltaQVAc))
        {
            pSpecMiscPackage->delta_q_uv_dc = specMisc.deltaQUDc;
            pSpecMiscPackage->delta_q_uv_ac = specMisc.deltaQUAc;
        }
        else
        {
            return MMLIB_STATUS_INVALID_PARAM;
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAv1SpecMiscInst
*
*   @brief
*       Add AV1 misc instrumental IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAv1SpecMiscInst(
    const Av1SpecMiscInst& specMiscInst                   ///< [in] spec misc instrumental info
)
{
    enc_av1_spec_misc_inst_t* pSpecMiscInstPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__AV1_SPEC_MISC_INST,
                                         sizeof(enc_av1_spec_misc_inst_t),
                                         reinterpret_cast<void**>(&pSpecMiscInstPackage));

    if ((status == MMLIB_STATUS_OK) && (pSpecMiscInstPackage != nullptr))
    {
        MemSet(pSpecMiscInstPackage, 0, sizeof(enc_av1_spec_misc_inst_t));

        // CDEF settings with Av1CdefMode::EnableExplicit for instrumental use
        pSpecMiscInstPackage->cdef_damping_minus_3 = specMiscInst.cdefDampingMinus3;
        for (uint32 i = 0; i < 4; i++)
        {
            pSpecMiscInstPackage->cdef_y_pri_strength[i] = specMiscInst.cdefYPriStrength[i];
            pSpecMiscInstPackage->cdef_y_sec_strength[i] = specMiscInst.cdefYSecStrength[i];
        }

        pSpecMiscInstPackage->input_loop_filter_param_enabled = specMiscInst.inputLoopFilterParamEnabled ? 1 : 0;
        pSpecMiscInstPackage->loop_filter_level[0] = specMiscInst.loopFilterLevel[0];
        pSpecMiscInstPackage->loop_filter_level[1] = specMiscInst.loopFilterLevel[1];
        pSpecMiscInstPackage->loop_filter_level[2] = specMiscInst.loopFilterLevel[2];
        pSpecMiscInstPackage->loop_filter_level[3] = specMiscInst.loopFilterLevel[3];
        pSpecMiscInstPackage->loop_filter_sharpness = specMiscInst.loopFilterSharpness;
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAv1TileConfig
*
*   @brief
*       Add AV1 tile config IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAv1TileConfig(
    const Av1TileConfig& tileConfig                     ///< [in] Tile config info
)
{
    enc_av1_tile_config_t* pTileConfigPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__AV1_TILE_CONFIG,
                                         sizeof(enc_av1_tile_config_t),
                                         reinterpret_cast<void**>(&pTileConfigPackage));

    if ((status == MMLIB_STATUS_OK) && (pTileConfigPackage != nullptr))
    {
        MemSet(pTileConfigPackage, 0, sizeof(enc_av1_tile_config_t));

        pTileConfigPackage->num_tile_cols = tileConfig.numTileCols;
        pTileConfigPackage->num_tile_rows = tileConfig.numTileRows;

        for (uint32 i = 0; i < tileConfig.numTileCols; i++)
        {
            pTileConfigPackage->tile_widths[i] = tileConfig.tileWidth[i];
        }

        for (uint32 j = 0; j < tileConfig.numTileRows; j++)
        {
            pTileConfigPackage->tile_heights[j] = tileConfig.tileHeight[j];
        }

        switch (tileConfig.contextUpdateTileIdMode)
        {
        case Av1ContextUpdateTileIdMode::Av1ContextUpdateTileIdMode_Customized:
            pTileConfigPackage->context_update_tile_id_mode = ENC_AV1__CONTEXT_UPDATE_TILE_ID_MODE__CUSTOMIZED;
            break;

        case Av1ContextUpdateTileIdMode::Av1ContextUpdateTileIdMode_Default:
            pTileConfigPackage->context_update_tile_id_mode = ENC_AV1__CONTEXT_UPDATE_TILE_ID_MODE__DEFAULT;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1TileConfig(): unexpected context update tile id mode.");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        pTileConfigPackage->context_update_tile_id = tileConfig.contextUpdateTileId;
        pTileConfigPackage->tile_size_bytes_minus_1 = tileConfig.tileSizeBytes - 1;
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAv1BitstreamInstruction
*
*   @brief
*       Add AV1 Bitstream Instruction IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAv1BitstreamInstruction(
    const Av1ObuInstructions& obuInstructions                   ///< [in] OBU instructions
)
{
    mmlib_status status = MMLIB_STATUS_OK;

    uint32 bitstreamInstructions[Av1BitstreamTemplateSizeInDword];
    uint8* pBuffer = reinterpret_cast<uint8*>(bitstreamInstructions);
    uint32 templateIndex = 0;

    for (uint32 index = 0; (obuInstructions.instructions[index].obuInstructionType != Av1ObuInstructionType::End) && (status == MMLIB_STATUS_OK); index++)
    {
        if (obuInstructions.instructions[index].obuInstructionType == Av1ObuInstructionType::Copy)
        {
            enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
            pHeader->type = ENC__BITSTREAM_INSTRUCTION__COPY;

            enc_bitstream_instruction_copy_payload_t* pCopyPayload = reinterpret_cast<enc_bitstream_instruction_copy_payload_t*>(&pHeader[1]);
            pCopyPayload->num_bits = obuInstructions.instructions[index].numBits;
            uint32 numDwords = (obuInstructions.instructions[index].numBits + 31) / 32;
            MemCpy(pCopyPayload->bitstream_data, &obuInstructions.bitstream_template[templateIndex], numDwords * sizeof(uint32));
            templateIndex += numDwords;

            pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(pCopyPayload->bitstream_data) + numDwords * sizeof(uint32);
            pBuffer += pHeader->size;
        }
        else if (obuInstructions.instructions[index].obuInstructionType == Av1ObuInstructionType::ObuStart)
        {
            enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
            pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__OBU_START;

            enc_av1_bitstream_instruction_obu_start_payload_t* pObuStartPayload = reinterpret_cast<enc_av1_bitstream_instruction_obu_start_payload_t*>(&pHeader[1]);
            switch (obuInstructions.instructions[index].obuType)
            {
            case Av1ObuType::ObuFrame:
                pObuStartPayload->obu_type = ENC_AV1__OBU_TYPE___OBU_FRAME;
                break;

            case Av1ObuType::ObuFrameHeader:
                pObuStartPayload->obu_type = ENC_AV1__OBU_TYPE___OBU_FRAME_HEADER;
                break;

            case Av1ObuType::ObuTileGroup:
                pObuStartPayload->obu_type = ENC_AV1__OBU_TYPE___OBU_TILE_GROUP;
                break;

            default:
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1BitstreamInstruction(): unexpected OBU type.");
                status = MMLIB_STATUS_INVALID_PARAM;
            }

            if (status == MMLIB_STATUS_OK)
            {
                pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_av1_bitstream_instruction_obu_start_payload_t);
                pBuffer += pHeader->size;
            }
        }
        else
        {
            enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);

            switch (obuInstructions.instructions[index].obuInstructionType)
            {
            case Av1ObuInstructionType::ObuSize:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__OBU_SIZE;
                break;

            case Av1ObuInstructionType::ObuEnd:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__OBU_END;
                break;

            case Av1ObuInstructionType::AllowHighPrecisionMv:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__ALLOW_HIGH_PRECISION_MV;
                break;

            case Av1ObuInstructionType::ForceIntegerMv:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__FORCE_INTEGER_MV;
                break;

            case Av1ObuInstructionType::DeltaLfParams:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__DELTA_LF_PARAMS;
                break;

            case Av1ObuInstructionType::ReadInterpolationFilter:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__READ_INTERPOLATION_FILTER;
                break;

            case Av1ObuInstructionType::LoopFilterParams:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__LOOP_FILTER_PARAMS;
                break;

            case Av1ObuInstructionType::ContextUpdateTileId:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__CONTEXT_UPDATE_TILE_ID;
                break;

            case Av1ObuInstructionType::SegmentationParams:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__SEGMENTATION_PARAMS;
                break;

            case Av1ObuInstructionType::ChromaDeltaQ:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__BASE_Q_IDX;
                break;

            case Av1ObuInstructionType::DeltaQParams:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__DELTA_Q_PARAMS;
                break;

            case Av1ObuInstructionType::CdefParams:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__CDEF_PARAMS;
                break;

            case Av1ObuInstructionType::ReadTxMode:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__READ_TX_MODE;
                break;

            case Av1ObuInstructionType::TileGroupObu:
                pHeader->type = ENC_AV1__BITSTREAM_INSTRUCTION__TILE_GROUP_OBU;
                break;

            case Av1ObuInstructionType::End:
            case Av1ObuInstructionType::Copy:
            case Av1ObuInstructionType::ObuStart:
            default:
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1BitstreamInstruction(): unexpected Obu instruction.");
                status = MMLIB_STATUS_INVALID_PARAM;
            }

            if (status == MMLIB_STATUS_OK)
            {
                pHeader->size = sizeof(enc_bitstream_instruction_header_t);
                pBuffer += pHeader->size;
            }
        }
    }

    if (status == MMLIB_STATUS_OK)
    {
        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__END;
        pHeader->size = sizeof(enc_bitstream_instruction_header_t);
        pBuffer += pHeader->size;
    }

    uint32 packagePayloadSize = pBuffer - reinterpret_cast<uint8*>(bitstreamInstructions);

    if (packagePayloadSize > sizeof(bitstreamInstructions))
    {
        status = MMLIB_STATUS_OUT_OF_MEM;
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1BitstreamInstruction(): bitstream instruction buffer is insufficient.");
    }

    if (status == MMLIB_STATUS_OK)
    {
        void* pBistreamInstructionPackage = nullptr;
        status = PackingRoutine(IB_PARAM__BITSTREAM_INSTRUCTION, packagePayloadSize, &pBistreamInstructionPackage);

        if ((status == MMLIB_STATUS_OK) && (pBistreamInstructionPackage != nullptr))
        {
            MemCpy(pBistreamInstructionPackage, bitstreamInstructions, packagePayloadSize);
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamRateControlSessionInit
*
*   @brief
*       Add rate control init IB package per session
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamRateControlSessionInit(
    mmlib_enc_rate_control_method rateControlMode,                  ///< [in] rate control mode
    uint32                        vbvBufferLevel                    ///< [in] VBV buffer level
)
{
    enc_rate_ctl_session_init_t* pRateControlSessionInitPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__RATE_CTL_SESSION_INIT,
                                         sizeof(enc_rate_ctl_session_init_t),
                                         reinterpret_cast<void**>(&pRateControlSessionInitPackage));

    if ((status == MMLIB_STATUS_OK) && (pRateControlSessionInitPackage != nullptr))
    {
        MemSet(pRateControlSessionInitPackage, 0, sizeof(enc_rate_ctl_session_init_t));

        switch (rateControlMode)
        {
        case MMLIB_ENC_RATE_CONTROL_METHOD_NONE:
            pRateControlSessionInitPackage->rate_control_method = ENC__RATE_CONTROL_METHOD__NONE;
            break;
        case MMLIB_ENC_RATE_CONTROL_METHOD_PEAK_CONSTRAINED_VBR:
            pRateControlSessionInitPackage->rate_control_method = ENC__RATE_CONTROL_METHOD__PEAK_CONSTRAINED_VBR;
            break;
        case MMLIB_ENC_RATE_CONTROL_METHOD_CBR:
            pRateControlSessionInitPackage->rate_control_method = ENC__RATE_CONTROL_METHOD__CBR;
            break;
        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamRateControlSessionInit(): unknown rate control method.");
            status = MMLIB_STATUS_FAIL;
        }

        pRateControlSessionInitPackage->vbv_buffer_level = vbvBufferLevel;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamRateControlLayerInit
*
*   @brief
*       Add rate control init IB package per layer
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamRateControlLayerInit(
    const mmlib_enc_rate_quality_control_layer_param* pRateControlLayerInit                ///< [in] pointer to rate control init buffer
)
{
    if (pRateControlLayerInit == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamRateControlLayerInit(): pRateControlLayerInit is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_rate_ctl_layer_init_t* pRateControlLayerInitPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__RATE_CTL_LAYER_INIT,
                                         sizeof(enc_rate_ctl_layer_init_t),
                                         reinterpret_cast<void**>(&pRateControlLayerInitPackage));
    if ((status == MMLIB_STATUS_OK) && (pRateControlLayerInitPackage != nullptr))
    {
        MemSet(pRateControlLayerInitPackage, 0, sizeof(enc_rate_ctl_layer_init_t));

        pRateControlLayerInitPackage->target_bit_rate = pRateControlLayerInit->target_bit_rate;
        pRateControlLayerInitPackage->peak_bit_rate = pRateControlLayerInit->peak_bit_rate;
        pRateControlLayerInitPackage->frame_rate_num = pRateControlLayerInit->frame_rate_numerator;
        pRateControlLayerInitPackage->frame_rate_den = pRateControlLayerInit->frame_rate_denominator;
        pRateControlLayerInitPackage->vbv_buffer_size = pRateControlLayerInit->vbv_buffer_size;

        // Calculate derived fields (these are not in mmlib struct, need to be calculated)
        uint32 frameRate = (pRateControlLayerInit->frame_rate_denominator != 0) ?
                           (pRateControlLayerInit->frame_rate_numerator / pRateControlLayerInit->frame_rate_denominator) : 30;
        pRateControlLayerInitPackage->avg_target_bits_per_picture = (frameRate != 0) ? (pRateControlLayerInit->target_bit_rate / frameRate) : 0;
        pRateControlLayerInitPackage->peak_bits_per_picture_integer = (frameRate != 0) ? (pRateControlLayerInit->peak_bit_rate / frameRate) : 0;

        // Calculate fractional part of peak bits per picture
        uint64 peakBitrate_num = static_cast<uint64>(pRateControlLayerInit->peak_bit_rate) * pRateControlLayerInit->frame_rate_denominator;
        uint32 peakBitrateRemainder = (pRateControlLayerInit->frame_rate_numerator != 0) ?
                                       static_cast<uint32>(peakBitrate_num % pRateControlLayerInit->frame_rate_numerator) : 0;
        pRateControlLayerInitPackage->peak_bits_per_picture_fractional = (pRateControlLayerInit->frame_rate_numerator != 0) ?
                                                                           static_cast<uint32>((static_cast<uint64>(peakBitrateRemainder) << 32) / pRateControlLayerInit->frame_rate_numerator) : 0;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamRateControlPerPictureEx
*
*   @brief
*       Add rate control per picture IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamRateControlPerPictureEx(
    const mmlib_enc_rate_quality_control_picture_param* pRateControlPerPicture          ///< [in] pointer to rate control per picture buffer
)
{
    if (pRateControlPerPicture == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamRateControlPerPictureEx(): pRateControlPerPicture is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_rate_ctl_per_picture_t* pRateControlPerPicturePackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__RATE_CTL_PER_PICTURE,
                                         sizeof(enc_rate_ctl_per_picture_t),
                                         reinterpret_cast<void**>(&pRateControlPerPicturePackage));
    if ((status == MMLIB_STATUS_OK) && (pRateControlPerPicturePackage != nullptr))
    {
        MemSet(pRateControlPerPicturePackage, 0, sizeof(enc_rate_ctl_per_picture_t));

        pRateControlPerPicturePackage->qp_I = pRateControlPerPicture->qp_i;
        pRateControlPerPicturePackage->qp_P = pRateControlPerPicture->qp_p;
        pRateControlPerPicturePackage->qp_B = pRateControlPerPicture->qp_b;
        pRateControlPerPicturePackage->min_qp_I = pRateControlPerPicture->min_qp_i;
        pRateControlPerPicturePackage->min_qp_P = pRateControlPerPicture->min_qp_p;
        pRateControlPerPicturePackage->min_qp_B = pRateControlPerPicture->min_qp_b;

        pRateControlPerPicturePackage->max_qp_I = pRateControlPerPicture->max_qp_i;
        pRateControlPerPicturePackage->max_qp_P = pRateControlPerPicture->max_qp_p;
        pRateControlPerPicturePackage->max_qp_B = pRateControlPerPicture->max_qp_b;

        pRateControlPerPicturePackage->max_au_size_I = pRateControlPerPicture->max_au_size_i;
        pRateControlPerPicturePackage->max_au_size_P = pRateControlPerPicture->max_au_size_p;
        pRateControlPerPicturePackage->max_au_size_B = pRateControlPerPicture->max_au_size_b;

        pRateControlPerPicturePackage->enabled_filler_data = pRateControlPerPicture->enable_filler_data;
        pRateControlPerPicturePackage->skip_frame_enable = pRateControlPerPicture->skip_frame_enable;
        pRateControlPerPicturePackage->enforce_hrd = pRateControlPerPicture->enforce_hrd;
        pRateControlPerPicturePackage->qvbr_quality_level = pRateControlPerPicture->qvbr_quality_level;
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamQualityParams
*
*   @brief
*       Add quality parameter IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamQualityParams(
    const mmlib_enc_rate_quality_control_session_param* pQualityParameters                ///< [in] session quality parameters
)
{
    enc_quality_params_t* pQualityParamsPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__QUALITY_PARAMS,
                                         sizeof(enc_quality_params_t),
                                         reinterpret_cast<void**>(&pQualityParamsPackage));

    if ((status == MMLIB_STATUS_OK) && (pQualityParamsPackage != nullptr))
    {
        MemSet(pQualityParamsPackage, 0, sizeof(enc_quality_params_t));

        switch (pQualityParameters->vbaq_mode)
        {
        case MMLIB_ENC_VBAQ_MODE_NONE:
            pQualityParamsPackage->vbaq_mode = ENC__VBAQ_MODE__NONE;
            break;
        case MMLIB_ENC_VBAQ_MODE_AUTO:
            pQualityParamsPackage->vbaq_mode = ENC__VBAQ_MODE__AUTO;
            break;
        case MMLIB_ENC_VBAQ_MODE_FRAME_ADAPTIVE:
            pQualityParamsPackage->vbaq_mode = ENC__VBAQ_MODE__FRAME_ADAPTIVE;
            break;
        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamQualityParams(): unknown VBAQ method.");
            status = MMLIB_STATUS_FAIL;
        }

        if (status == MMLIB_STATUS_OK)
        {
            if (pQualityParameters->enable_two_pass_search_center_mode)
            {
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamQualityParams(): unknown 2pass search center map mode.");
                status = MMLIB_STATUS_FAIL;
            }
        }
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamBitstreamInstruction
*
*   @brief
*       Add bitstream instruction IB Package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/

mmlib_status EncNveCommandPacker::AddIbParamBitstreamInstruction(
    const uint32* pPreFrameData, uint32 preFrameDataSize,   ///< [in] pre frame info
    const uint32* pPostFrameData, uint32 postFrameDataSize, ///< [in] post frame info
    const SliceHeader* pSliceHeaderBuffer,                  ///< [in] slice header info
    const uint32* pSlicePrefixData, uint32 slicePrefixDataSize ///< [in] NALU(s), with start code, coded before every slice
)
{
    if (pSliceHeaderBuffer == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamBitstreamInstruction(): pSliceHeaderBuffer is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    mmlib_status status = MMLIB_STATUS_OK;

    uint32 bitstreamInstructions[Av1BitstreamTemplateSizeInDword];
    uint8* pBuffer = reinterpret_cast<uint8*>(bitstreamInstructions);
    uint32 templateIndex = 0;

    const uint32 copyInstructionSize = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(uint32);
    uint32 requiredSize = (3 * sizeof(enc_bitstream_instruction_header_t)) + copyInstructionSize + sizeof(uint32);
    if (preFrameDataSize != 0)
    {
        requiredSize += copyInstructionSize + ((preFrameDataSize * 8 + 31) / 32) * sizeof(uint32);
    }
    if (slicePrefixDataSize != 0)
    {
        requiredSize += copyInstructionSize + ((slicePrefixDataSize * 8 + 31) / 32) * sizeof(uint32);
    }
    for (uint32 index = 0; pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction != SliceHeaderInstruction_End; index++)
    {
        if (pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction == SliceHeaderInstruction_Copy)
        {
            requiredSize += copyInstructionSize + ((pSliceHeaderBuffer->instructions[index].num_bits + 31) / 32) * sizeof(uint32);
        }
        else if (pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction != SliceHeaderInstruction_SliceSegment)
        {
            requiredSize += sizeof(enc_bitstream_instruction_header_t);
        }
    }
    if (requiredSize > sizeof(bitstreamInstructions))
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamBitstreamInstruction(): bitstream instruction buffer is insufficient.");
        return MMLIB_STATUS_OUT_OF_MEM;
    }

    // Pre-Frame Headers
    if (preFrameDataSize != 0)
    {
        if (pPreFrameData == nullptr)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamBitstreamInstruction(): pPreFrameData is nullptr");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__COPY;

        enc_bitstream_instruction_copy_payload_t* pCopyPayload = reinterpret_cast<enc_bitstream_instruction_copy_payload_t*>(&pHeader[1]);
        pCopyPayload->num_bits = preFrameDataSize * 8;
        uint32 numDwords = (pCopyPayload->num_bits + 31) / 32;

        MemCpy(pCopyPayload->bitstream_data, pPreFrameData, numDwords * sizeof(uint32));

        pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(pCopyPayload->bitstream_data) + numDwords * sizeof(uint32);
        pBuffer += pHeader->size;
    }

    // Code Template Start
    {
        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__TEMPLATE_START;
        pHeader->size = sizeof(enc_bitstream_instruction_header_t);
        pBuffer += pHeader->size;
    }

    // Slice prefix
    if (slicePrefixDataSize != 0)
    {
        if (pSlicePrefixData == nullptr)
        {
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamBitstreamInstruction(): pSlicePrefixData is nullptr");
            return MMLIB_STATUS_INVALID_PARAM;
        }

        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__COPY;

        enc_bitstream_instruction_copy_payload_t* pCopyPayload = reinterpret_cast<enc_bitstream_instruction_copy_payload_t*>(&pHeader[1]);
        pCopyPayload->num_bits = slicePrefixDataSize * 8;
        uint32 numDwords = (pCopyPayload->num_bits + 31) / 32;

        MemCpy(pCopyPayload->bitstream_data, pSlicePrefixData, numDwords * sizeof(uint32));

        pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(pCopyPayload->bitstream_data) + numDwords * sizeof(uint32);
        pBuffer += pHeader->size;
    }

    // Code Start Code: 0x00000001
    {
        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__COPY;

        enc_bitstream_instruction_copy_payload_t* pCopyPayload = reinterpret_cast<enc_bitstream_instruction_copy_payload_t*>(pHeader + 1);
        pCopyPayload->num_bits = 32;
        *(pCopyPayload->bitstream_data) = 0x00000001;

        pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(pCopyPayload->bitstream_data) + sizeof(uint32);
        pBuffer += pHeader->size;
    }

    // Code Slice Header
    for (uint32 index = 0; (pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction != SliceHeaderInstruction_End) && (status == MMLIB_STATUS_OK); index++)
    {
        bool ignored = false;
        if (pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction == SliceHeaderInstruction_Copy)
        {
            enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
            pHeader->type = ENC__BITSTREAM_INSTRUCTION__COPY;

            enc_bitstream_instruction_copy_payload_t* pCopyPayload = reinterpret_cast<enc_bitstream_instruction_copy_payload_t*>(pHeader + 1);
            pCopyPayload->num_bits = pSliceHeaderBuffer->instructions[index].num_bits;
            uint32 numDwords = (pCopyPayload->num_bits + 31) / 32;
            MemCpy(pCopyPayload->bitstream_data, &pSliceHeaderBuffer->bitstream_template[templateIndex], numDwords * sizeof(uint32));
            templateIndex += numDwords;

            pHeader->size = sizeof(enc_bitstream_instruction_header_t) + sizeof(enc_bitstream_instruction_copy_payload_t) - sizeof(pCopyPayload->bitstream_data) + numDwords * sizeof(uint32);
            pBuffer += pHeader->size;
        }
        else
        {
            enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);

            switch (pSliceHeaderBuffer->instructions[index].sliceHeaderInstruction)
            {
            case SliceHeaderInstruction::SliceHeaderInstruction_FirstMb:
                pHeader->type = ENC_H264__BITSTREAM_INSTRUCTION__FIRST_MB;
                break;

            case SliceHeaderInstruction::SliceHeaderInstruction_SliceQpDelta:
                pHeader->type = ENC_H264__BITSTREAM_INSTRUCTION__SLICE_QP_DELTA;
                break;

                // HEVC specific
            case SliceHeaderInstruction_DependentSliceEnd:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__DEPENDENT_SLICE_END;
                break;

            case SliceHeaderInstruction_FirstSlice:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__FIRST_SLICE;
                break;

            case SliceHeaderInstruction_SliceSegment:
                // not supported
                ignored = true;
                break;

            case SliceHeaderInstruction_SliceSegmentAddress:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__SLICE_SEGMENT_ADDRESS;
                break;

            case SliceHeaderInstruction_DependentSliceSegmentFlag:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__DEPENDENT_SLICE_SEGMENT_FLAG;
                break;

            case SliceHeaderInstruction_SaoEnable:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__SAO_ENABLE;
                break;

            case SliceHeaderInstruction_LoopFilterAcrossSlices:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__LOOP_FILTER_ACROSS_SLICES_ENABLE;
                break;

            case SliceHeaderInstruction::SliceHeaderInstruction_SliceQpDelta_Hevc:
                pHeader->type = ENC_HEVC__BITSTREAM_INSTRUCTION__SLICE_QP_DELTA;
                break;

            default:
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamBitstreamInstruction(): Unexpected slice header instruction.");
                status = MMLIB_STATUS_FAIL;
            }

            if ((status == MMLIB_STATUS_OK) && (!ignored))
            {
                pHeader->size = sizeof(enc_bitstream_instruction_header_t);
                pBuffer += pHeader->size;
            }
        }
    }

    // Add Template End
    if (status == MMLIB_STATUS_OK)
    {
        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__TEMPLATE_END;
        pHeader->size = sizeof(enc_bitstream_instruction_header_t);
        pBuffer += pHeader->size;
    }

    if (status == MMLIB_STATUS_OK)
    {
        enc_bitstream_instruction_header_t* pHeader = reinterpret_cast<enc_bitstream_instruction_header_t*>(pBuffer);
        pHeader->type = ENC__BITSTREAM_INSTRUCTION__END;
        pHeader->size = sizeof(enc_bitstream_instruction_header_t);
        pBuffer += pHeader->size;
    }

    uint32 packagePayloadSize = pBuffer - reinterpret_cast<uint8*>(bitstreamInstructions);

    if (status == MMLIB_STATUS_OK)
    {
        void* pBistreamInstructionPackage = nullptr;
        status = PackingRoutine(IB_PARAM__BITSTREAM_INSTRUCTION,
                                packagePayloadSize,
                                &pBistreamInstructionPackage);

        if ((status == MMLIB_STATUS_OK) && (pBistreamInstructionPackage != nullptr))
        {
            MemCpy(pBistreamInstructionPackage, bitstreamInstructions, packagePayloadSize);
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAvcEncodeParameter
*
*   @brief
*       Add encode parameter IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/

mmlib_status EncNveCommandPacker::AddIbParamAvcEncodeParameter(
    const AvcEncodeParameters* pEncodeParameters
)
{
    if (pEncodeParameters == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAvcEncodeParameter(): pEncodeParameters is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_encode_params_t* pEncodeParamsPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__ENCODE_PARAMS,
                                         sizeof(enc_encode_params_t),
                                         reinterpret_cast<void**>(&pEncodeParamsPackage));

    if ((status == MMLIB_STATUS_OK) && (pEncodeParamsPackage != nullptr))
    {
        MemSet(pEncodeParamsPackage, 0, sizeof(enc_encode_params_t));

        switch (pEncodeParameters->pictureType)
        {
        case MMLIB_ENC_AVC_PICTURE_TYPE_IDR:
        case MMLIB_ENC_AVC_PICTURE_TYPE_I:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__I;
            break;

        case MMLIB_ENC_AVC_PICTURE_TYPE_P:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P;
            break;

        case MMLIB_ENC_AVC_PICTURE_TYPE_PSKIP:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P_SKIP;
            break;

        case MMLIB_ENC_AVC_PICTURE_TYPE_B:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__B;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAvcEncodeParameter(): Unknown picture type.");
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (status == MMLIB_STATUS_OK)
        {
            pEncodeParamsPackage->allowed_max_bitstream_size = pEncodeParameters->worstcaseBitstreamSize;
            pEncodeParamsPackage->chroma_address_hi = 0;
            pEncodeParamsPackage->chroma_address_lo = 0;
            pEncodeParamsPackage->luma_pitch = 0;
            pEncodeParamsPackage->chroma_pitch = 0;

            pEncodeParamsPackage->reconstructed_picture_index = pEncodeParameters->reconstructedPictureIndex;
            PatchInfo patchInfoList[] =
            {
                { PatchMode::LumaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_hi) },
                { PatchMode::LumaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_lo) },
                { PatchMode::LumaPitch, GET_PATCH_INFO(pEncodeParamsPackage, luma_pitch) },
            };
            status = CopyToCommandPatchList(pEncodeParameters->inputPictureBuffer,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            0);

            if (status == MMLIB_STATUS_OK)
            {
                PatchInfo patchInfoListChroma[] =
                {
                    { PatchMode::ChromaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_hi) },
                    { PatchMode::ChromaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_lo) },
                    { PatchMode::ChromaPitch, GET_PATCH_INFO(pEncodeParamsPackage, chroma_pitch) }
                };
                status = CopyToCommandPatchList(pEncodeParameters->inputPictureBuffer,
                                                sizeof(patchInfoListChroma) / sizeof(PatchInfo),
                                                patchInfoListChroma,
                                                0);
            }
        }

        if (status == MMLIB_STATUS_OK)
        {
            switch (pEncodeParameters->inputPictureFormat)
            {
            case MMLIB_ENC_PICTURE_FORMAT_NV12:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__NV12;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_AYUV:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__AYUV;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_P010:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__P010;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_Y410:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__Y410;
                break;
            default:
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAvcEncodeParameter():Unexpected color packing format.");
                status = MMLIB_STATUS_FAIL;
            }
        }
    }

    if (status == MMLIB_STATUS_OK)
    {
        enc_h264_encode_params_t* pH264EncodeParamsPackage = nullptr;
        status = PackingRoutine(IB_PARAM__H264_ENCODE_PARAMS, sizeof(enc_h264_encode_params_t), reinterpret_cast<void**>(&pH264EncodeParamsPackage));

        if ((status == MMLIB_STATUS_OK) && (pH264EncodeParamsPackage != nullptr))
        {
            MemSet(pH264EncodeParamsPackage, 0, sizeof(enc_h264_encode_params_t));

            pH264EncodeParamsPackage->input_pic_order_cnt = pEncodeParameters->inputPictureOrderCnt;
            pH264EncodeParamsPackage->is_reference = pEncodeParameters->isReference;

            pH264EncodeParamsPackage->ref_list1[0] = InvalidReconstructedPictureIndex;
            pH264EncodeParamsPackage->ref_list0[1] = InvalidReconstructedPictureIndex;
            pH264EncodeParamsPackage->num_active_references_l0 = 0;
            pH264EncodeParamsPackage->num_active_references_l1 = 0;

            //REF0
            if (pEncodeParameters->list0ReferencePicture0Index != InvalidReconstructedPictureIndex)
            {
                pH264EncodeParamsPackage->ref_list0[0] = pEncodeParameters->list0ReferencePicture0Index;
                pH264EncodeParamsPackage->num_active_references_l0 = 1;

                //REF1
                if (pEncodeParameters->list0ReferencePicture1Index != InvalidReconstructedPictureIndex)
                {
                    pH264EncodeParamsPackage->ref_list0[1] = pEncodeParameters->list0ReferencePicture1Index;
                    pH264EncodeParamsPackage->num_active_references_l0 = 2;
                }
                else if (pEncodeParameters->list1ReferencePicture0Index != InvalidReconstructedPictureIndex)
                {
                    pH264EncodeParamsPackage->ref_list1[0] = pEncodeParameters->list1ReferencePicture0Index;
                    pH264EncodeParamsPackage->num_active_references_l1 = 1;
                }
            }
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamHevcEncodeParameter
*
*   @brief
*       Add encode parameter IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamHevcEncodeParameter(
    const HevcEncodeParameters* pEncodeParameters  ///< [in] encode parameters
)
{
    if (pEncodeParameters == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamHevcEncodeParameter(): pEncodeParameters is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_encode_params_t* pEncodeParamsPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__ENCODE_PARAMS,
                                         sizeof(enc_encode_params_t),
                                         reinterpret_cast<void**>(&pEncodeParamsPackage));

    if ((status == MMLIB_STATUS_OK) && (pEncodeParamsPackage != nullptr))
    {
        MemSet(pEncodeParamsPackage, 0, sizeof(enc_encode_params_t));

        switch (pEncodeParameters->pictureType)
        {
        case MMLIB_ENC_HEVC_PICTURE_TYPE_IDR:
        case MMLIB_ENC_HEVC_PICTURE_TYPE_I:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__I;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_P:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_PSKIP:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P_SKIP;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_B:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__B;
            break;

        case MMLIB_ENC_HEVC_PICTURE_TYPE_BSKIP:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__B_SKIP;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamHevcEncodeParameter(): Unknown picture type.");
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (status == MMLIB_STATUS_OK)
        {
            pEncodeParamsPackage->allowed_max_bitstream_size = pEncodeParameters->worstcaseBitstreamSize;
            pEncodeParamsPackage->chroma_address_hi = 0;
            pEncodeParamsPackage->chroma_address_lo = 0;
            pEncodeParamsPackage->luma_pitch = 0;
            pEncodeParamsPackage->chroma_pitch = 0;

            pEncodeParamsPackage->reconstructed_picture_index = pEncodeParameters->reconstructedPictureIndex;
            PatchInfo patchInfoList[] =
            {
                { PatchMode::LumaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_hi) },
                { PatchMode::LumaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_lo) },
                { PatchMode::LumaPitch, GET_PATCH_INFO(pEncodeParamsPackage, luma_pitch) },
            };
            status = CopyToCommandPatchList(pEncodeParameters->inputPictureBuffer,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            0);

            if (status == MMLIB_STATUS_OK)
            {
                PatchInfo patchInfoListChroma[] =
                {
                    { PatchMode::ChromaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_hi) },
                    { PatchMode::ChromaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_lo) },
                    { PatchMode::ChromaPitch, GET_PATCH_INFO(pEncodeParamsPackage, chroma_pitch) }
                };
                status = CopyToCommandPatchList(pEncodeParameters->inputPictureBuffer,
                                                sizeof(patchInfoListChroma) / sizeof(PatchInfo),
                                                patchInfoListChroma,
                                                0);
            }
        }

        if (status == MMLIB_STATUS_OK)
        {
            switch (pEncodeParameters->inputPictureFormat)
            {
            case MMLIB_ENC_PICTURE_FORMAT_NV12:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__NV12;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_AYUV:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__AYUV;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_P010:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__P010;
                break;
            case MMLIB_ENC_PICTURE_FORMAT_Y410:
                pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__Y410;
                break;
            default:
                ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamHevcEncodeParameter(): Unexpected color packing format.");
                status = MMLIB_STATUS_FAIL;
            }
        }
    }

    if (status == MMLIB_STATUS_OK)
    {
        enc_hevc_encode_params_t* pHevcEncodeParamsPackage = nullptr;
        status = PackingRoutine(IB_PARAM__HEVC_ENCODE_PARAMS,
                                sizeof(enc_hevc_encode_params_t),
                                reinterpret_cast<void**>(&pHevcEncodeParamsPackage));

        if ((status == MMLIB_STATUS_OK) && (pHevcEncodeParamsPackage != nullptr))
        {
            MemSet(pHevcEncodeParamsPackage, 0, sizeof(enc_hevc_encode_params_t));

            pHevcEncodeParamsPackage->curr_poc = pEncodeParameters->inputPictureOrderCnt;
            pHevcEncodeParamsPackage->is_reference = pEncodeParameters->isReference;

            pHevcEncodeParamsPackage->ref_list1[0] = InvalidReconstructedPictureIndex;
            pHevcEncodeParamsPackage->ref_list0[1] = InvalidReconstructedPictureIndex;
            pHevcEncodeParamsPackage->num_active_references_l0 = 0;
            pHevcEncodeParamsPackage->num_active_references_l1 = 0;

            if (pEncodeParameters->list0ReferencePicture0Index != InvalidReconstructedPictureIndex)
            {
                pHevcEncodeParamsPackage->ref_list0[0] = pEncodeParameters->list0ReferencePicture0Index;
                pHevcEncodeParamsPackage->num_active_references_l0 = 1;

                //REF1
                if (pEncodeParameters->list0ReferencePicture1Index != InvalidReconstructedPictureIndex)
                {
                    pHevcEncodeParamsPackage->ref_list0[1] = pEncodeParameters->list0ReferencePicture1Index;
                    pHevcEncodeParamsPackage->num_active_references_l0 = 2;
                }
                else if (pEncodeParameters->list1ReferencePicture0Index != InvalidReconstructedPictureIndex)
                {
                    pHevcEncodeParamsPackage->ref_list1[0] = pEncodeParameters->list1ReferencePicture0Index;
                    pHevcEncodeParamsPackage->num_active_references_l1 = 1;
                }
            }
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamCdfDefaultTableParameter
*
*   @brief
*       Add CDF Default Table parameter IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamCdfDefaultTableParameter(
    const Av1CdfDefaultTableParameters* pCdfDefaultTableParameters,   ///< [in] CDF default table parameters
    mmlib_handle                        cdfDefaultTablesDataBufferObj ///< [in] CDF default table data buffer object
)
{
    if (pCdfDefaultTableParameters == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamCdfDefaultTableParameter(): pCdfDefaultTableParameters is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_cdf_default_table_t* pCdfDefaultTablePackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__CDF_DEFAULT_TABLE,
                                         sizeof(enc_cdf_default_table_t),
                                         reinterpret_cast<void**>(&pCdfDefaultTablePackage));

    if ((status == MMLIB_STATUS_OK) && (pCdfDefaultTablePackage != nullptr))
    {
        MemSet(pCdfDefaultTablePackage, 0, sizeof(enc_cdf_default_table_t));

        pCdfDefaultTablePackage->cdf_default_buffer_address_lo = 0;
        pCdfDefaultTablePackage->cdf_default_buffer_address_hi = 0;
        pCdfDefaultTablePackage->use_cdf_default = pCdfDefaultTableParameters->useCdfDefaultTable ? 1 : 0;
        if (pCdfDefaultTableParameters->useCdfDefaultTable)
        {
            PatchInfo patchInfoList[] =
            {
                { PatchMode::BaseAddressHi, GET_PATCH_INFO(pCdfDefaultTablePackage, cdf_default_buffer_address_hi) },
                { PatchMode::BaseAddressLo, GET_PATCH_INFO(pCdfDefaultTablePackage, cdf_default_buffer_address_lo) }
            };
            status = CopyToCommandPatchList(cdfDefaultTablesDataBufferObj,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            0);
        }
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamAv1EncodeParameter
*
*   @brief
*       Add encode parameter IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamAv1EncodeParameter(
    const Av1EncodeParameters* pEncodeParameters  ///< [in] encode parameters
)
{
    if (pEncodeParameters == nullptr)
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1EncodeParameter(): pEncodeParameters is nullptr");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    enc_encode_params_t* pEncodeParamsPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__ENCODE_PARAMS,
                                         sizeof(enc_encode_params_t),
                                         reinterpret_cast<void**>(&pEncodeParamsPackage));
    if ((status == MMLIB_STATUS_OK) && (pEncodeParamsPackage != nullptr))
    {
        MemSet(pEncodeParamsPackage, 0, sizeof(enc_encode_params_t));

        switch (pEncodeParameters->frameType)
        {
        case MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__I;
            break;

        case MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME:
            pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__I;
            break;

        case MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME:
        case MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME:
        case MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME:
            if (!pEncodeParameters->allowCompound)
            {
                // Single reference and 2-ref (non-compound mode)
                pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P;
            }
            else
            {
                // Unidirectional and Bidirectional Compound mode
                pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__B;
            }
            break;

        case MMLIB_ENC_AV1_FRAME_TYPE_SKIP_FRAME:
            if (!pEncodeParameters->allowCompound)
            {
                // Single reference and 2-ref (non-compound mode)
                pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__P_SKIP;
            }
            else
            {
                // Unidirectional and Bidirectional Compound mode
                pEncodeParamsPackage->pic_type = ENC__PICTURE_TYPE__B_SKIP;
            }
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1EncodeParameter(): Unknown frame type.");
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (status == MMLIB_STATUS_OK)
        {
            pEncodeParamsPackage->allowed_max_bitstream_size = pEncodeParameters->worstcaseBitstreamSize;
            pEncodeParamsPackage->chroma_address_hi = 0;
            pEncodeParamsPackage->chroma_address_lo = 0;
            pEncodeParamsPackage->luma_pitch = 0;
            pEncodeParamsPackage->chroma_pitch = 0;

            pEncodeParamsPackage->reconstructed_picture_index = pEncodeParameters->reconstructedFrameIndex;

            if (pEncodeParameters->frameType != MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME)
            {
                PatchInfo patchInfoList[] =
                {
                    { PatchMode::LumaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_hi) },
                    { PatchMode::LumaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, luma_address_lo) },
                    { PatchMode::LumaPitch, GET_PATCH_INFO(pEncodeParamsPackage, luma_pitch) },
                };
                status = CopyToCommandPatchList(pEncodeParameters->inputFrameBuffer,
                                                sizeof(patchInfoList) / sizeof(PatchInfo),
                                                patchInfoList,
                                                0);

                if (status == MMLIB_STATUS_OK)
                {
                    PatchInfo patchInfoListChroma[] =
                    {
                        { PatchMode::ChromaAddressHi, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_hi) },
                        { PatchMode::ChromaAddressLo, GET_PATCH_INFO(pEncodeParamsPackage, chroma_address_lo) },
                        { PatchMode::ChromaPitch, GET_PATCH_INFO(pEncodeParamsPackage, chroma_pitch) }
                    };
                    status = CopyToCommandPatchList(pEncodeParameters->inputFrameBuffer,
                                                    sizeof(patchInfoListChroma) / sizeof(PatchInfo),
                                                    patchInfoListChroma,
                                                    0);
                }
            }

            if (status == MMLIB_STATUS_OK)
            {
                switch (pEncodeParameters->inputPictureFormat)
                {
                case MMLIB_ENC_PICTURE_FORMAT_NV12:
                    pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__NV12;
                    break;
                case MMLIB_ENC_PICTURE_FORMAT_AYUV:
                    pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__AYUV;
                    break;
                case MMLIB_ENC_PICTURE_FORMAT_P010:
                    pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__P010;
                    break;
                case MMLIB_ENC_PICTURE_FORMAT_Y410:
                    pEncodeParamsPackage->input_format = ENC__INPUT_FORMAT__Y410;
                    break;
                default:
                    ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamAv1EncodeParameter(): Unexpected color packing format.");
                    status = MMLIB_STATUS_FAIL;
                }
            }
        }

        if (status == MMLIB_STATUS_OK)
        {
            enc_av1_encode_params_t* pAV1EncodeParamsPackage = nullptr;
            status = PackingRoutine(IB_PARAM__AV1_ENCODE_PARAMS,
                                    sizeof(enc_av1_encode_params_t),
                                    reinterpret_cast<void**>(&pAV1EncodeParamsPackage));

            if ((status == MMLIB_STATUS_OK) && (pAV1EncodeParamsPackage != nullptr))
            {
                MemSet(pAV1EncodeParamsPackage, 0, sizeof(enc_av1_encode_params_t));

                pAV1EncodeParamsPackage->is_reference = pEncodeParameters->isReference ? 1 : 0;
                pAV1EncodeParamsPackage->cur_order_hint = pEncodeParameters->currentOrderHint;
                pAV1EncodeParamsPackage->order_hint_bits = pEncodeParameters->orderHintBits;

                MemCpy(pAV1EncodeParamsPackage->reference_to_storage_map, pEncodeParameters->referenceFrameIndex, sizeof(pAV1EncodeParamsPackage->reference_to_storage_map));

                static_assert(sizeof(pAV1EncodeParamsPackage->reference_frame) == (Av1NumHwReferenceFrames * sizeof(uint32)),
                              "reference_frame size mismatch");
                SelectAv1HwReferenceFrames(m_pClientSettings,
                                           pEncodeParameters->referenceFrameIndex,
                                           pEncodeParameters->primaryReferenceFrame,
                                           pAV1EncodeParamsPackage->reference_frame);
            }
        }
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbOpSetPreset
*
*   @brief Select BASE/FAST preset.
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbOpSetPreset(mmlib_enc_speed_quality_preset preset)
{
    uint32 packageType;
    switch (preset)
    {
    case MMLIB_ENC_SPEED_QUALITY_PRESET_QUALITY:
    case MMLIB_ENC_SPEED_QUALITY_PRESET_HIGH_QUALITY:
        packageType = IB_OP__SET_BASE_ENCODING_MODE;
        break;
    case MMLIB_ENC_SPEED_QUALITY_PRESET_BALANCED:
    case MMLIB_ENC_SPEED_QUALITY_PRESET_SPEED:
        packageType = IB_OP__SET_FAST_ENCODING_MODE;
        break;
    case MMLIB_ENC_SPEED_QUALITY_PRESET_NOT_SET:
        return MMLIB_STATUS_OK;
    default:
        return MMLIB_STATUS_INVALID_PARAM;
    }
    return PackingRoutine(packageType);
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbOpEncode
*
*   @brief
*       Add Encode operation IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbOpEncode()
{
    mmlib_status status = PackingRoutine(IB_OP__ENCODE);
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamVulkanQueryBuffer
*
*   @brief
*       Add vulkan query buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamVulkanQueryBuffer(const mmlib_handle queryBufferHandle)
{
    enc_query_buffer_t* pQueryBufferPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__VULKAN_QUERY_BUFFER,
                                         sizeof(enc_query_buffer_t),
                                         reinterpret_cast<void**>(&pQueryBufferPackage));

    if ((status == MMLIB_STATUS_OK) && (pQueryBufferPackage != nullptr))
    {
        PatchInfo patchInfoList[] =
        {
            { PatchMode::BaseAddressHi, GET_PATCH_INFO(pQueryBufferPackage, query_buffer_address_hi) },
            { PatchMode::BaseAddressLo, GET_PATCH_INFO(pQueryBufferPackage, query_buffer_address_lo) }
        };
        status = CopyToCommandPatchList(queryBufferHandle,
                                        sizeof(patchInfoList) / sizeof(PatchInfo),
                                        patchInfoList,
                                        0);
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamIntraRefresh
*
*   @brief
*       Add intra-refresh IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamIntraRefresh(
    const IntraRefresh* pIntraRefresh                   ///< [in] Intra-refresh info
)
{
    enc_intra_refresh_t* pIntraRefreshPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__INTRA_REFRESH,
                                         sizeof(enc_intra_refresh_t),
                                         reinterpret_cast<void**>(&pIntraRefreshPackage));
    if ((status == MMLIB_STATUS_OK) && (pIntraRefreshPackage != nullptr))
    {
        MemSet(pIntraRefreshPackage, 0, sizeof(enc_intra_refresh_t));

        switch (pIntraRefresh->operateMode)
        {
        case MMLIB_ENC_INTRA_REFRESH_MODE_DISABLED:
            pIntraRefreshPackage->intra_refresh_mode = ENC__INTRA_REFRESH_MODE__NONE;
            break;
        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamIntraRefresh(): Invalid intra-refresh operation mode.");
            status = MMLIB_STATUS_FAIL;
        }

        pIntraRefreshPackage->offset = pIntraRefresh->offset;
        pIntraRefreshPackage->region_size = pIntraRefresh->regionSize;
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamReconstructedPicture
*
*   @brief
*       Add reconstructed picture output IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamReconstructedPicture(
    bool                enabled,                        ///< [in] is reconstructed picture output buffer enabled?
    mmlib_handle        reconstructedPictureBuffer      ///< [in] resource info contains the surface of reconstructed picture buffer
)
{
    if (enabled && ((m_chromaSubSampling != MMLIB_YUV_420) ||
                    (m_bitDepth != MMLIB_BIT_DEPTH_8)))
    {
        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamReconstructedPicture(): Only 4:2:0 8-bit input is supported.");
        return MMLIB_STATUS_UNSUPPORTED;
    }

    enc_reconstructed_pic_output_inst_t* pReconstructedPictureOutput = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__RECONSTRUCTED_PIC_OUTPUT_INST,
                                         sizeof(enc_reconstructed_pic_output_inst_t),
                                         reinterpret_cast<void**>(&pReconstructedPictureOutput));
    if ((status == MMLIB_STATUS_OK) && (pReconstructedPictureOutput != nullptr))
    {
        MemSet(pReconstructedPictureOutput, 0, sizeof(enc_reconstructed_pic_output_inst_t));

        pReconstructedPictureOutput->reconstructed_pic_output_enabled = enabled ? 1 : 0;

        if (enabled)
        {
            PatchInfo patchInfoList[] =
            {
                { PatchMode::BaseAddressHi, GET_PATCH_INFO(pReconstructedPictureOutput, address_hi) },
                { PatchMode::BaseAddressLo, GET_PATCH_INFO(pReconstructedPictureOutput, address_lo) },
            };
            status = CopyToCommandPatchList(reconstructedPictureBuffer,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            0);
        }
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamSearchCenterMapBuffer
*
*   @brief
*       Add search center map buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamSearchCenterMapBuffer(
    bool                                enabled,                        ///< [in] is search center map enabled?
    mmlib_handle                        searchCenterMapBufferHandle,    ///< [in] search center map buffer handle
    uint32                              hintBlockWidth,                 ///< [in] hint block width in pixels
    uint32                              hintBlockHeight,                ///< [in] hint block height in pixels
    uint32                              hintZScanOrder                  ///< [in] hint buffer scan order (0=row-major, 1=z-scan)
)
{
    enc_mv_hint_map_t* pMvHintMapPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__MV_HINT_MAP,
                                         sizeof(enc_mv_hint_map_t),
                                         reinterpret_cast<void**>(&pMvHintMapPackage));

    if ((status == MMLIB_STATUS_OK) && (pMvHintMapPackage != nullptr))
    {
        MemSet(pMvHintMapPackage, 0, sizeof(enc_mv_hint_map_t));

        pMvHintMapPackage->map_mode         = enabled ? ENC__MV_HINT_MAP_MODE__HARDWARE : ENC__MV_HINT_MAP_MODE__NONE;
        pMvHintMapPackage->hint_block_width  = hintBlockWidth;
        pMvHintMapPackage->hint_block_height = hintBlockHeight;
        pMvHintMapPackage->hint_z_scan_order = hintZScanOrder;

        if (enabled)
        {
            PatchInfo patchInfoList[] =
            {
                { PatchMode::BaseAddressHi, GET_PATCH_INFO(pMvHintMapPackage, map_address_hi) },
                { PatchMode::BaseAddressLo, GET_PATCH_INFO(pMvHintMapPackage, map_address_lo) }
            };
            status = CopyToCommandPatchList(searchCenterMapBufferHandle,
                                            sizeof(patchInfoList) / sizeof(PatchInfo),
                                            patchInfoList,
                                            0);
        }
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamQpMapBuffer
*
*   @brief
*       Add QP map buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamQpMapBuffer(
    mmlib_enc_qp_map_type                       qpMapType,                      ///< [in] QP map type
    mmlib_handle                                qpMapBufferHandle,              ///< [in] QP Map buffer handle
    bool                                        usedAsMemoryBuffer              ///< [in] is QP map buffer used as memory buffer
)
{
    enc_qp_map_t* pQpMapPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__QP_MAP,
                                         sizeof(enc_qp_map_t),
                                         reinterpret_cast<void**>(&pQpMapPackage));

    if ((status == MMLIB_STATUS_OK) && (pQpMapPackage != nullptr))
    {
        MemSet(pQpMapPackage, 0, sizeof(enc_qp_map_t));

        switch (qpMapType)
        {
        case MMLIB_ENC_QP_MAP_TYPE_NONE:
            pQpMapPackage->qp_map_type = ENC__QP_MAP__NONE;
            break;

        case MMLIB_ENC_QP_MAP_TYPE_DELTA:
            pQpMapPackage->qp_map_type = ENC__QP_MAP__DELTA;
            break;

        case MMLIB_ENC_QP_MAP_TYPE_ABSOLUTE:
            pQpMapPackage->qp_map_type = ENC__QP_MAP__ABSOLUTE;
            break;

        default:
            ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamQpMapBuffer(): Unexpected QP map type.");
            status = MMLIB_STATUS_INVALID_PARAM;
        }

        if (status == MMLIB_STATUS_OK)
        {
            if (qpMapType != MMLIB_ENC_QP_MAP_TYPE_NONE)
            {
                if (qpMapBufferHandle != nullptr)
                {
                    pQpMapPackage->qp_map_pitch = 0;

                    mmlib_resource* pResourceInfo = static_cast<mmlib_resource*>(qpMapBufferHandle);

                    if (pResourceInfo->resource_type == MMLIB_ENC_VIDEO_RESOURCE_TYPE_IMAGE)
                    {
                        // Firmware reads the map linearly. Its format follows the texel size: a
                        // one-byte-per-pixel image is an int8 map, any other image holds the 16-bit
                        // fixed-point layout. The pitch is in DWORDs.
                        PatchInfo patchInfoList[] =
                        {
                            { PatchMode::LumaAddressHi, GET_PATCH_INFO(pQpMapPackage, qp_map_buffer_address_hi) },
                            { PatchMode::LumaAddressLo, GET_PATCH_INFO(pQpMapPackage, qp_map_buffer_address_lo) },
                            { PatchMode::BaseIs8Bpp, GET_PATCH_INFO(pQpMapPackage, qp_map_format) },
                            { PatchMode::BasePitchInDwords, GET_PATCH_INFO(pQpMapPackage, qp_map_pitch) }
                        };
                        // Pitch does not need to be patched when QP map buffer is used as memory buffer
                        status = CopyToCommandPatchList(qpMapBufferHandle,
                                                        usedAsMemoryBuffer ? 3 : sizeof(patchInfoList) / sizeof(PatchInfo),
                                                        patchInfoList,
                                                        0);
                    }
                    else if (pResourceInfo->resource_type == MMLIB_ENC_VIDEO_RESOURCE_TYPE_BUFFER)
                    {
                        // FW will calculate pitch internally when QP map buffer is buffer type. A buffer
                        // always holds the 16-bit fixed-point layout.
                        pQpMapPackage->qp_map_format = ENC__QP_MAP_FORMAT__INT16_Q7;
                        PatchInfo patchInfoList[] =
                        {
                            { PatchMode::BaseAddressHi, GET_PATCH_INFO(pQpMapPackage, qp_map_buffer_address_hi) },
                            { PatchMode::BaseAddressLo, GET_PATCH_INFO(pQpMapPackage, qp_map_buffer_address_lo) }
                        };
                        status = CopyToCommandPatchList(qpMapBufferHandle,
                                                        sizeof(patchInfoList) / sizeof(PatchInfo),
                                                        patchInfoList,
                                                        0);
                    }
                    else
                    {
                        ASSERT_MESSAGE(false, L"EncNveCommandPacker::AddIbParamQpMapBuffer(): Unexpected resource type for QP map buffer.");
                        status = MMLIB_STATUS_INVALID_PARAM;
                    }
                }
                else
                {
                    pQpMapPackage->qp_map_buffer_address_hi = 0;
                    pQpMapPackage->qp_map_buffer_address_lo = 0;
                    // overwrite qp_map_type to none if qpMapBufferHandle is nullptr
                    pQpMapPackage->qp_map_type = ENC__QP_MAP__NONE;
                }
            }
        }
    }

    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamEncodeStatisticsBuffer
*
*   @brief
*       Add encode statistics buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamEncodeStatisticsBuffer(
    uint32                                      types,                          ///< [in] encode statistics types
    mmlib_handle                                encodeStatisticsBufferHandle    ///< [in] handle to the surface of encode statistics buffer
)
{
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamEncodeLatency
*
*   @brief
*       Add encode latency IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamEncodeLatency(
    uint32                                        encode_latency                  ///< [in] encode latency expectation
)
{
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamMetadataBuffer
*
*   @brief
*       Add metadata buffer IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamMetadataBuffer(
    mmlib_handle                metadataBufferHandle,
    uint32                      metadataBufferOffset
)
{
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::AddIbParamD3d12EncodeParameter
*
*   @brief
*       Add D3D12 Encode IB package
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::AddIbParamD3d12EncodeParameter(const D3d12EncodeParams* pD3d12EncodeParameters)
{
    enc_d3d12_encode_params_t* pD3d12EncodeParamsPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_PARAM__D3D12_ENCODE_PARAMS,
                                         sizeof(enc_d3d12_encode_params_t),
                                         reinterpret_cast<void**>(&pD3d12EncodeParamsPackage));
    if ((status == MMLIB_STATUS_OK) && (pD3d12EncodeParamsPackage != nullptr))
    {
        MemCpy(pD3d12EncodeParamsPackage->av1_reference_indices, pD3d12EncodeParameters->av1_referenceIndices, sizeof(enc_d3d12_encode_params_t));
    }
    return status;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::FinalizeTask
*
*   @brief
*       Finalize current task
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncNveCommandPacker::FinalizeTask()
{
    uint32 size = GetCommandDataSize();
    enc_task_info_t* pCurrentTaskInfo = reinterpret_cast<enc_task_info_t*>(reinterpret_cast<uint32*>(OffsetToAddress(m_offsetCurrentTaskInfo)) + 2);

    pCurrentTaskInfo->total_size_of_all_packages = size - m_offsetCurrentTaskInfo;
    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncNveCommandPacker::InitializeFeedbackBuffer (static)
*
*   @brief
*       reset feedback buffer writeIndex (static version without encoder instance)
*
*   @return
*       void
*
***************************************************************************************************
*/
void EncNveCommandPacker::InitializeFeedbackBuffer(
    void*  pFeedbackRing,
    uint32 numFeedbackSlots)
{
    if (numFeedbackSlots > 1)
    {
        // 1st DWORD from the start address is the write Index
        uint32* pFeedbackWriteIndex = (uint32*)pFeedbackRing;
        *pFeedbackWriteIndex = 0;
    }
}

/**
***************************************************************************************************
*   EncNveCommandPacker::ReadFeedbackWriteIndex (static)
*
*   @brief
*       read feedback buffer writeIndex (static version without encoder instance)
*
*   @return
*       feedback buffer writeIndex
*
***************************************************************************************************
*/
uint32 EncNveCommandPacker::ReadFeedbackWriteIndex(
    void*  pFeedbackRing,
    uint32 numFeedbackSlots)
{
    uint32 feedbackWriteIndex = 0;
    if (numFeedbackSlots > 1)
    {
        // 1st DWORD from the start address is the write Index
        feedbackWriteIndex = *(static_cast<uint32*>(pFeedbackRing));
    }
    return feedbackWriteIndex;
}

/**
***************************************************************************************************
*   EncNveCommandPacker::ReadFeedback (static)
*
*   @brief
*       Parse the feedback buffer (static version without encoder instance)
*
*   @return
*       void
*
***************************************************************************************************
*/
void EncNveCommandPacker::ReadFeedback(
    void*   pFeedbackRing,
    uint32  feedbackSlotIndex,
    FeedbackInfo* feedbackInfo,
    uint32 numFeedbackSlots,
    uint32 feedbackSlotSize)
{
    enc_feedback_t* pFeedbackSlot;
    if (numFeedbackSlots > 1)
    {
        pFeedbackSlot = reinterpret_cast<enc_feedback_t*>((char*)pFeedbackRing + sizeof(uint32) + feedbackSlotIndex * feedbackSlotSize);
    }
    else
    {
        pFeedbackSlot = reinterpret_cast<enc_feedback_t*>((char*)pFeedbackRing);
    }
    feedbackInfo->taskId = pFeedbackSlot->task_id;

    // Whether the encoded bitstream was truncated to fit within the allocated bitstream buffer.
    feedbackInfo->truncated = (pFeedbackSlot->bitstream_truncated != 0);

    switch (pFeedbackSlot->status)
    {
    case ENC__FEEDBACK_STATUS__OK:
        feedbackInfo->status = MMLIB_ENC_FEEDBACK_STATUS_OK;
        break;

    case ENC__FEEDBACK_STATUS__BITSTREAM_TRUNCATED:
        feedbackInfo->status = MMLIB_ENC_FEEDBACK_STATUS_BITSTREAM_TRUNCATED;
        feedbackInfo->truncated = true;
        break;

    default:
        feedbackInfo->status = MMLIB_ENC_FEEDBACK_STATUS_OK;
    }

    feedbackInfo->isFirst = pFeedbackSlot->first_in_task != 0;
    feedbackInfo->isLast = pFeedbackSlot->last_in_task != 0;
    if (pFeedbackSlot->has_bitstream == 1)
    {
        feedbackInfo->bitstreamOffset = pFeedbackSlot->bitstream_offset;
        feedbackInfo->bitstreamSize = pFeedbackSlot->bitstream_size - pFeedbackSlot->extra_bytes;
        feedbackInfo->fillerDataSize = pFeedbackSlot->filler_data_size;
    }
    else
    {
        feedbackInfo->bitstreamOffset = 0;
        feedbackInfo->bitstreamSize = 0;
        feedbackInfo->fillerDataSize = 0;
    }
}
