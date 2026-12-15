/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enccommondefines.h
* @brief header file includes common parameter related defines independent of codecs.
***************************************************************************************************
*/
#pragma once
#include "mmlib.h"
#include "mmlib_encode.h"
#include "../inc/fw/nve/nve_enc_fw_if.h"
#include <stdint.h>

namespace MMLibNVE
{

typedef void (mmlib_api_entry* DBGPRINT)(void* pInput, ...);

constexpr uint32 MaxSliceHeaderTemplateSizeInDword  = 16;
constexpr uint32 MaxSliceHeaderNumInstructions      = 16;

constexpr uint32 NumColourPrimaries                 = 3;                                                    ///< red, green, blue colors

constexpr uint32 MaxNumTemporalLayers               = 4;                                                    ///< The supported maximum number of temporal layers

constexpr uint32 MaxNumQualityPresets               = 4;                                                    ///< The supported maximum number of quality v.s. speed levels

constexpr uint16 MaxNaluSize                        = 1024;
constexpr uint32 MaxPrefixNaluSizeInDwords          = 4;                                                    ///< start code + 4 byte SVC prefix NALU header + rbsp, DWORD padded

constexpr uint32 MaxNumReconstructedPicturesUsedPerPicture = 3;                                             ///< maximum number of reconstructed pictures used in encoding of a picture. Up to 2 references + 1 current picture.

constexpr uint32 InvalidReconstructedPictureIndex   = 0xFFFFFFFF;                                           ///< Invalid reconstructed picture index

constexpr uint32 MaxNumSubregions                   = ENC__MAX_NUM_SLICES;                                  ///< Maximum number of subregions

constexpr uint32 MaxCommonCommandSizeInDwords       = 100;
constexpr uint32 MaxNumCommonCommandPatchEntries    = 10;
constexpr uint32 MaxEncodeCommandSizeInDwords       = 4096;
constexpr uint32 MaxNumEncodeCommandPatchEntries    = 512;
constexpr uint32 ContextBufferAlignment             = 256;

enum class CodecType
{
    CodecType_AVC = 0,
    CodecType_HEVC = 1,
    CodecType_AV1 = 2
};

// PreEncodeMode
enum PreEncodeMode
{
    PreEncodeMode_None = 0,
};

// QpMapType

enum PatchMode
{
    BaseAddressHi       = 0,        // For non - planar 2D texture resource or data buffer.
    BaseAddressLo       = 1,        // For non - planar 2D texture resource or data buffer.
    LumaAddressHi       = 2,
    LumaAddressLo       = 3,
    ChromaAddressHi     = 4,
    ChromaAddressLo     = 5,
    ChromaVAddressHi    = 6,
    ChromaVAddressLo    = 7,
    BasePitch           = 8,        // For non - planar 2D texture resource.
    LumaPitch           = 9,
    ChromaPitch         = 10,
    SwizzleMode         = 11,
    ChromaOffset        = 12,        // in reconstructed: chroma_address_lo - luma_address_lo
    BasePitchInDwords   = 13,        // For linear non-planar 2D texture resource: row pitch in DWORDs.
    BaseIs8Bpp          = 14,        // For non-planar 2D texture resource: 1 if one byte per pixel, else 0.
    MaxNumPatchModes    = 16
};

// Command patch entry, applied by patchCommandBuffer() once the command is built.
struct CmdPatchEntry
{
    uint32       cmd_buffer_offset;  // Offset in BYTEs in the command buffer to patch
    uint32       data_size;          // Size in BYTEs of the data to patch
    PatchMode    patch_mode;         // Patch mode
    mmlib_handle resource_obj;       // Resource the patched value comes from
    uint32       data_offset;        // Offset of the concerned data in the resource
    uint8        array_slice;        // Array slice index
};

// Encode statistics type
// TwoPassSearchCenterMapMode
enum TwoPassSearchCenterMapMode
{
    TwoPassSearchCenterMapMode_None     = 0x0,
};


enum SliceHeaderInstruction
{
    // AVC
    SliceHeaderInstruction_End                    = 0,
    SliceHeaderInstruction_Copy                   = 1,
    SliceHeaderInstruction_FirstMb                = 2,
    SliceHeaderInstruction_SliceQpDelta           = 3,

    // HEVC
    SliceHeaderInstruction_DependentSliceEnd      = 4,
    SliceHeaderInstruction_FirstSlice             = 5,
    SliceHeaderInstruction_SliceSegment           = 6,
    SliceHeaderInstruction_SaoEnable              = 7,
    SliceHeaderInstruction_LoopFilterAcrossSlices = 8,
    SliceHeaderInstruction_SliceQpDelta_Hevc      = 9,
    SliceHeaderInstruction_DependentSliceSegmentFlag = 10,
    SliceHeaderInstruction_SliceSegmentAddress    = 11
};

// IntraRefresh Operational mode
// IntraRefresh
struct IntraRefresh
{
    mmlib_enc_intra_refresh_mode operateMode;
    uint32                       offset;
    uint32                    regionSize;
};

//  SubregionBufferMode
 enum SubregionBufferMode
{
    SubregionBufferMode_None = 0,
    SubregionBufferMode_SingleBuffer = 1,
    SubregionBufferMode_ArrayOfBuffers = 2
};

struct QualityParameters
{
    mmlib_enc_vbaq_mode                    vbaqMode;
    uint32                                 vbaqStrength;
    uint32                                 sceneChangeSensitivity;
    uint32                                 sceneChangeMinIdrInterval;
    TwoPassSearchCenterMapMode             twoPassSearchCenterMapMode;
};

struct SliceHeader
{
    uint32                           bitstream_template[MaxSliceHeaderTemplateSizeInDword]; ///< bitstream template
    struct _instruction
    {
        SliceHeaderInstruction       sliceHeaderInstruction;                         ///< instruction
        uint32                       num_bits;                                       ///< number of bits to copy when instruction == HEVC_ENC__HEADER_INSTRUCTION__COPY
    } instructions[MaxSliceHeaderNumInstructions];
};

// struct definition of read feedback output
struct FeedbackInfo
{
    uint32                                    taskId;
    mmlib_enc_feedback_status                 status;
    bool                                      isFirst;
    bool                                      isLast;
    uint32                                    bitstreamOffset;
    uint32                                    bitstreamSize;
    uint32                                    fillerDataSize;
    bool                                      truncated;
};

struct AOTContextInfo
{
    struct
    {
        uint32 size;
    } sessionLevelEncodeContext;
    struct
    {
        uint32 size;
    } sessionLevelMetadata;
    struct
    {
        uint32 size;
    } frameLevelMetadata;
    struct
    {
        uint32 size;
    } referencePictureBuffer;
};

struct ReferenceResourceInfo
{
    mmlib_handle                referencePictureObj;                        ///< the handle to the reference picture. In partition mode, the handle to the single memory allocation of the reference pictures.
    mmlib_handle                frameLevelMetadataBufferObj;                ///< the buffer to store the frame level metadata associated with current reference picture.
    bool                        isLongterm;
};

struct EncodeContextBufferInfoAOT
{
    uint32                      numReconstructedPictures;

    AOTContextInfo              aotContextInfo;                             ///< AOT context info, used for AOT mode
    ReferenceResourceInfo*      pRefFrameInfo;                              ///< reference picture info, used for AOT mode
};

/*******************************************************
*     enum and struct defines for AVC                  *
********************************************************/
constexpr uint32 MacroBlockWidth = 16;
constexpr uint32 MacroBlockHeight = 16;

// Profile
enum AvcProfile
{
    AvcProfile_Baseline = 1, //66,
    AvcProfile_Main     = 2, //77,
    AvcProfile_High     = 4, //100
    AvcProfile_High10   = 8,
    AvcProfile_High444  = 16
};

// Level
struct H264SliceInfo
{
    mmlib_enc_avc_slice_control_mode  sliceControlMode;         ///< slice control mode
    union
    {
        uint32            numMbPerSlice;                        ///< Number of MBs per slice
        struct
        {
            uint32        numSlices;                            ///< Number of slices
            uint32        sliceSizesArray[MaxNumSubregions];    ///< array of sizes of each slice
        };
    };
};

/*******************************************************
*     enum and struct defines for HEVC                 *
********************************************************/
constexpr uint32 CtbWidth = 64;
//constexpr uint32 CtbHeight = 64;
constexpr uint32 HevcMaxTransformHierarchyDepth = 1;

// HEVC Profile
enum HevcProfile
{
    HevcProfile_Main = 1,
    HevcProfile_Main_10 = 2,
    HevcProfile_Main_444 = 3,
    HevcProfile_Main_444_10 = 4
};

// HEVC Tier
// Hevc Level
struct SliceSegmentInfo
{
    uint32 numCtbsPerSegment;                                       ///< Number of CTBs per segment
    bool   isIndependent;                                           ///< Dependent slice segment flag
};

struct HevcSliceInfo
{
    mmlib_enc_hevc_slice_control_mode sliceControlMode;             ///< Slice mode
    union
    {
        // FixedCTB
        struct
        {
            uint32           numCtbsPerSlice;                       ///< Number of CTBs per slice
            uint32           numCtbsPerSliceSegment;                ///< Number of CTBs per slice segment
        };
        // VariableCTB
        struct
        {
            uint32           numSliceSegments;                      ///< Number of slice segments
            SliceSegmentInfo sliceSegmentInfo[MaxNumSubregions];    ///< Array of slice segment info
        };
    };
};

/*******************************************************
*     enum and struct defines for AV1                  *
********************************************************/

constexpr uint32 Av1SBWidth = 64;
constexpr uint32 Av1SBHeight = 64;
constexpr uint32 AV1MaxTileWidth = 4096;                    ///< Maximum width of a tile in units of luma samples in AV1 spec
constexpr uint32 AV1MaxTileArea = 4096 * 2304;              ///< Maximum area of a tile in units of luma samples in AV1 spec
constexpr uint32 Av1NumRefFrames = 8;                       ///< constant NUM_REF_FRAMES in AV1 spec
constexpr uint32 Av1RefsPerFrame = 7;                       ///< constant REFS_PER_FRAME in AV1 spec
constexpr uint32 Av1BitstreamTemplateSizeInDword = 128;
constexpr uint32 Av1MaxNumObuInstructions = 32;
constexpr uint32 Av1TileConfigMaxTileCols = ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_COLS;    ///< Maximum number of tile columns
constexpr uint32 Av1TileConfigMaxTileRows = ENC_AV1__TILE_CONFIG__MAX_NUM_TILE_ROWS;    ///< Maximum number of tile rows

enum Av1Profile
{
    Av1Profile_Main = 1,
    Av1Profile_High = 2,
    Av1Profile_Professional = 4
};

enum class Av1ReferenceFrame
{
    Last    = 0,
    Last2   = 1,
    Last3   = 2,
    Golden  = 3,
    BwdRef  = 4,
    AltRef  = 5,
    AltRef2 = 6,
    Invalid = 7,
    Max     = 7
};

enum Av1TileConfigMethod
{
    Av1TileConfigMethod_NumTiles    = 1,
    Av1TileConfigMethod_ColsAndRows = 2
};

enum class Av1ObuInstructionType
{
    End                     = 0,        ///< Indicates instruction list end.
    Copy                    = 1,        ///< Instruct to copy bitstream segment.
    ObuStart                = 2,        ///< Mark the start of an OBU include obu_header().
    ObuSize                 = 3,        ///< instruct to code obu_size.
    ObuEnd                  = 4,        ///< Mark the end of an OBU.
    AllowHighPrecisionMv    = 5,        ///< Instruct to code allow_high_precision_mv.
    DeltaLfParams           = 6,        ///< Instruct to code delta_lf_params().
    ReadInterpolationFilter = 7,        ///< Instruct to code read_interpolation_filter().
    LoopFilterParams        = 8,        ///< Instruct to code loop_filter_params().
    TileInfo                = 9,        ///< Instruct to code tile_info().
    QuantizationParams      = 10,       ///< Instruct to code quantization_params().
    DeltaQParams            = 11,       ///< Instruct to code delta_q_params().
    CdefParams              = 12,       ///< Instruct to code cdef_params().
    ReadTxMode              = 13,       ///< Instruct to code read_tx_mode().
    TileGroupObu            = 14,       ///< Instruct to code tile_group_obu().
    ChromaDeltaQ            = 15,       ///< Instruct to code quantization_params() with Chroma Delta Q
    ContextUpdateTileId     = 16,       ///< Instruct to code context_update_tile_id in tile_info()
    ForceIntegerMv          = 17,       ///< Instruct to code force_integer_mv.
    SegmentationParams      = 18        ///< Instruct to code segmentation_params()
};

enum class Av1ObuType
{
    ObuFrame                = 0,        ///< OBU_FRAME
    ObuFrameHeader          = 1,        ///< OBU_FRAME_HEADER
    ObuTileGroup            = 2         ///< OBU_TILE_GROUP
};

// AV1 OBU instructions
struct Av1ObuInstructions
{
    uint32                          bitstream_template[Av1BitstreamTemplateSizeInDword];    ///< bitstream template
    struct
    {
        Av1ObuInstructionType       obuInstructionType;                                     ///< OBU instruction type
        uint32                      numBits;                                                ///< number of bits to copy when obuInstructionType == Av1ObuInstruction::Copy
        Av1ObuType                  obuType;                                                ///< OBU type when obuInstructionType == Av1ObuInstruction::ObuStart
    } instructions[Av1MaxNumObuInstructions];
};

enum class Av1MotionVectorPrecision
{
    AllowHighPrecision          = 0,
    DisallowHighPrecision       = 1,
    ForceIntegerMotionVector    = 2,
    DisallowQuarterPrecision    = 3,        // For instrumental use
    DisallowFractional          = 4         // For instrumental use
};

enum class Av1ContextUpdateTileIdMode
{
    Av1ContextUpdateTileIdMode_Default      = 0,    ///< use the value specified in context_update_tile_id parameter
    Av1ContextUpdateTileIdMode_Customized   = 1     ///< decide by encoder
};

enum class Av1CdefMode
{
    Disable                     = 0,
    EnableDefault               = 1,
    EnableExplicit              = 2         // For instrumental use
};

constexpr uint32 Av1CdefMaxStrengths = 8;                  ///< Maximum number of CDEF filter configurations

// QueryTileConfigurationInput
struct QueryTileConfigurationInput
{
    uint32                      pictureWidth;
    uint32                      pictureHeight;
    uint32                      numTileCols;
    uint32                      numTileRows;
};

// QueryTileConfigurationOutput
struct QueryTileConfigurationOutput
{
    uint32                      minTileRows;                                                ///< Minimum number of horizontal partitions
    uint32                      maxTileRows;
    uint32                      minTileCols;                                                ///< Minimum number of vertical partitions.
    uint32                      maxTileCols;
    uint32                      minTileWidth;                                               ///< Minimum width of any tile, in superblock units.
    uint32                      maxTileWidth;
    uint32                      minTileArea;                                                ///< Minimum dimension of any tile, in superblock units.
    uint32                      maxTileArea;
    uint32                      tileSizeBytesMinus1;                                        ///< Specifies the number of bytes needed to code each tile size(tile_size_bytes_minus_1)
};

enum class Av1Header
{
    SequenceHeader = 1
};

enum class Av1IntraBcCapsMode
{
    Av1IntraBcCapsMode_Not_Supported = 0,
    Av1IntraBcCapsMode_Require_Map = 1,
    Av1IntraBcCapsMode_Support_Without_Map = 2,
};

enum DbgLogLevel
{
    DbgLogLevel_Assert = 1,
    DbgLogLevel_Error = 2,
    DbgLogLevel_Warning = 3,
    DbgLogLevel_Info = 4,
    DbgLogLevel_Detailed = 5
};

struct TileConfigParams
{
    uint32          numTileCols;
    uint32          numTileRows;
    bool            bUniformTileSpacing;                                    ///< Uniform tile spacing flag
    uint32          tileWidth[Av1TileConfigMaxTileCols];
    uint32          tileHeight[Av1TileConfigMaxTileRows];
};

struct SubRegionNotificationParams
{
    uint32                 numExpectedSubRegions;                           ///< The number of sub regions to notify completion
    SubregionBufferMode    subRegionBufferMode;                             ///< single buffer or array of buffers
    mmlib_handle           bitstreamBufferHandles[MaxNumSubregions];        ///< Array of  bitstream buffer handles
    uint64                 bitstreamBaseOffsets[MaxNumSubregions];          ///< Array of  bitstream base offsets
    mmlib_handle           subregionSizeHandles[MaxNumSubregions];          ///< Array of sub regions size buffer handles.
    mmlib_handle           subregionOffsetHandles[MaxNumSubregions];        ///< Array of sub regions offset buffer handles.
    mmlib_handle           subregionFenceHandles[MaxNumSubregions];         ///< Array of fence handles for SubRegions notifications.
    uint64                 subregionFenceValues[MaxNumSubregions];          ///< Array of fence values for SubRegions notifications.
};

struct D3d12EncodeParams
{
    uint32                 av1_referenceIndices[Av1RefsPerFrame];           ///< reference frame indices used for D3D12 use case to fill the reference_indices in Uve_d3d12_metadata_feedback_av1
};

class EncUtilClientSettings
{
public:
    DbgLogLevel  m_currentLogLevel;

    EncUtilClientSettings()
        : m_currentLogLevel(DbgLogLevel_Warning),
        m_debugPrintInput(nullptr),
        m_querySettingsParam(nullptr)
    {
        m_debugPrintFunc = nullptr;
    }

    virtual ~EncUtilClientSettings() {};

    virtual void* Alloc(_size_t size) = 0;

    virtual void Dealloc(void* pMem) = 0;

    virtual void MemoryCpy(void* dst, const void* src, _size_t size) = 0;

    virtual void MemorySet(void* pMemory, int32 value, _size_t size) = 0;

    virtual void FormatDebugInput(const wchar_t* filepath, uint32 line_, DbgLogLevel level_, const wchar_t* format)=0;

    DBGPRINT GetDbgPrintCB()
    {
        return m_debugPrintFunc;
    };
    void* GetDbgPrintInput()
    {
        return m_debugPrintInput;
    };
    void* GetQuerySettingsParam()
    {
        return m_querySettingsParam;
    }
protected:
    DBGPRINT m_debugPrintFunc;
    void*    m_debugPrintInput;
    void*    m_querySettingsParam;
};


class BaseClass
{
public:
    BaseClass(EncUtilClientSettings* ptr)
    {
        m_pClientSettings = ptr;
    };

    virtual ~BaseClass() {};

    inline EncUtilClientSettings* GetClientSettings()
    {
        return m_pClientSettings;
    };

protected:
    uint32 AlignValue(
        uint32 value,      ///< [in] the value to align
        uint32 alignment   ///< [in] the alignment
    ) const;

    /// Returns the high 32 bits of a 64-bit integer.
    ///
    /// @returns Returns the high 32 bits of a 64-bit integer.
    uint32 HighPart(
        uint64 value)  ///< 64-bit input value.
    {
        return (value & 0xFFFFFFFF00000000) >> 32;
    }

    /// Returns the low 32 bits of a 64-bit integer.
    ///
    /// @returns Returns the low 32 bits of a 64-bit integer.
    uint32 LowPart(
        uint64 value)  ///< 64-bit input value.
    {
        return (value & 0x00000000FFFFFFFF);
    }

    EncUtilClientSettings* m_pClientSettings;
};

} // End of namespace MMLibNVE
