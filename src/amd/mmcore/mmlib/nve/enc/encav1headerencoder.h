/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1headerencoder.h
* @brief header file for EncAv1HeaderEncoder class.
***************************************************************************************************
*/

#ifndef _ENCAV1HEADERENCODER_NVE_H
#define _ENCAV1HEADERENCODER_NVE_H

#include "enccommondefines.h"
#include "mmlib_encode.h"

namespace MMLibNVE
{
class EncEntropyEncoder;
class EncAv1ObuEntropyEncoder;

/**
***************************************************************************************************
* @brief This class implements AV1 header encoder.
*
* This class implements AV1 header encoder
*
***************************************************************************************************
*/
class EncAv1HeaderEncoder : public BaseClass
{
public:
    struct FrameLevelParams
    {
        // Pointers to mmlib structures (source data - not owned)
        const mmlib_enc_av1_uncompressed_header_param*  p_uncompressed_header_param;                    ///< pointer to mmlib uncompressed header
        const mmlib_enc_av1_encode_param*               p_encode_param;                                 ///< pointer to mmlib encode parameters

        // Derived/computed fields specific to NVE encoder (not in mmlib structures)
        bool                                            isObuFrame;                                     ///< Code OBU_FRAME if true; otherwise, code OBU_FRAME_HEADER + OBU_TILE_GROUP
        bool                                            suppressObuFrameHeader;                         ///< suppress frame header in OBU
        bool                                            allowIntraBc;                                   ///< computed from support caps and input
        bool                                            enableChromaDeltaQ;                             ///< from encoder config capabilities
        bool                                            enableTileConfiguration;                        ///< from encoder config capabilities
        bool                                            enableAutoSegmentation;                         ///< NVE always enables this

        // Tile configuration (computed from tile config calculations)
        bool                                            uniformTileSpacing;                             ///< Uniform tile spacing flag
        uint32                                          numTileCols;
        uint32                                          numTileRows;
        uint32                                          tileWidth[Av1TileConfigMaxTileCols];
        uint32                                          tileHeight[Av1TileConfigMaxTileRows];
        uint32                                          tileSizeBytes;                                  ///< for tile_size_bytes_minus_1 in tile_info()
    };
    // TileDataInfo structure which contains data pointer and size for each tile.
    struct TileDataInfo
    {
        const uint8*  pTileData;          // Pointer to the tile data
        uint32        tileDataSize;       // Size in bytes of the tile data
    };

    // PostEncodeParams structure which can be used to pass additional parameters after encoding is done.
    struct PostEncodeParams
    {
        // tile_info coding parameters
        uint32                      contextUpdateTileId;
        TileDataInfo                tileDataInfo[MaxNumSubregions];           // pointer to the tile data info structure

        // Delta Q/LF params
        bool                        deltaQPresent;
        uint32                      deltaQRes;
        bool                        deltaLfPresent;
        uint32                      deltaLfRes;
        bool                        deltaLfMulti;

        // Loop filter params
        uint32                      loopFilterLevel[4];
        uint32                      loopFilterSharpness;
        bool                        loopFilterDeltaEnabled;
        bool                        loopFilterDeltaUpdate;
        bool                        updateRefDelta[8];
        int8                        loopFilterRefDeltas[8];
        bool                        updateModeDelta[2];
        int8                        loopFilterModeDeltas[2];

        // quantization params
        uint32                      baseQIndex;
        int32                       deltaQYDc;
        int32                       deltaQUDc;
        int32                       deltaQUAc;
        int32                       deltaQVDc;
        int32                       deltaQVAc;
        bool                        diffUVDelta;

        uint32                      usingQMatrix;
        uint32                      qMy;
        uint32                      qMu;
        uint32                      qMv;

        uint32                      cdefBits;
        uint32                      cdefDampingMinus3;
        uint32                      cdefYPriStrength[8];
        uint32                      cdefUvPriStrength[8];
        uint32                      cdefYSecStrength[8];
        uint32                      cdefUvSecStrength[8];
    };
    EncAv1HeaderEncoder(EncUtilClientSettings* pClientSettings);

    /// Destructor
    virtual ~EncAv1HeaderEncoder();

    mmlib_status GenerateObuInstructions(
        const mmlib_enc_av1_sequence_header_param&  sequenceHeaderParams,
        const FrameLevelParams&                     obuFrameParams,
        uint8*                                      pPreFrameObus,
        uint32                                      preFrameObusDataSizeInBytes,
        uint8*                                      pPostFrameObus,
        uint32                                      postFrameObusDataSizeInBytes,
        Av1ObuInstructions*                         pObuInstructions);

    mmlib_status CombineObuInstructions(Av1ObuInstructions* pObuInstructions, const Av1ObuInstructions& pObuInstructionsNext);

    void EncodeSequenceHeader(const mmlib_enc_av1_sequence_header_param& sequenceHeaderParams, uint8* pBuffer, uint32* pSize);
    void EncodeHdrColorLightLevel(const mmlib_enc_av1_hdr_content_light_level_param& hdrContentLightLevelParams, uint8* pBuffer, uint32* pSize);
    void EncodeHdrMasteringDisplayColorVolume(const mmlib_enc_av1_hdr_mastering_display_colour_volume_param& hdrDisplayColourVolumeParams, uint8* pBuffer, uint32* pSize);

    // Number of references used by skip mode (SkipModeFrame[] in the AV1 spec)
    static constexpr uint32 Av1NumSkipModeFrames = 2;

    // Derive skipModeAllowed and SkipModeFrame[] per AV1 spec 5.9.22 skip_mode_params()
    static bool GetSkipModeFrames(
        bool          frameIsIntra,
        bool          referenceSelect,
        bool          enableOrderHint,
        uint32        orderHintBits,
        uint32        orderHint,
        const uint32* pRefFrameIdx,
        const uint32* pRefOrderHint,
        uint32*       pSkipModeFrames);

protected:
    static constexpr uint32 ObuFrame              = 6; // OBU_FRAME type
    static constexpr uint32 ObuSequenceHeader     = 1; // OBU_SEQUENCE_HEADER type
    static constexpr uint32 ObuTemporalDelimiter  = 2; // OBU_TEMPORAL_DELIMITER type
    static constexpr uint32 ObuFrameHeader        = 3; // OBU_FRAME_HEADER type
    static constexpr uint32 ObuMetadata           = 5; // OBU_METADATA type
    static constexpr uint32 ObuTileGroup          = 4; // OBU_TILE_GROUP type

    static constexpr uint32 BitsPerByte           = 8;
    static constexpr uint32 ObuSizeOffset         = 1; // The obu_size offset is always one byte
    static constexpr uint32 ObuSizeBytes          = 2; // We always code obu_size with two bytes.
    static constexpr uint32 MetadataTypeBytes     = 2; // code metadata_type with two bytes.

    void EncodeDeltaQuantizer(EncAv1ObuEntropyEncoder &entropyEncoder, int32 deltaQ);
    void EncodeSkipModeParams(EncAv1ObuEntropyEncoder& entropyEncoder, const mmlib_enc_av1_sequence_header_param& sequenceHeaderParams, const FrameLevelParams& frameLevelParams, bool frameIsIntra, uint8 referenceSelect);
    static int32 GetRelativeDist(uint32 orderHintBits, uint32 a, uint32 b);
    void EncodeObuHeader(EncEntropyEncoder& entropyEncoder, uint32 obuType, bool obuExtensionFlag, uint32 temporalId, uint32 obuSize, uint32 *pSizeOffset = nullptr);

private:

    DISALLOW_COPY_AND_ASSIGN(EncAv1HeaderEncoder);
};

} // End of namespace MMLibNVE

#endif  //_ENCAV1HEADERENCODER_NVE_H
