/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */
/* This is the common interface defines for MMLIB component that implements any queue on any HW engine */

#ifndef _MMLIB_H
#define _MMLIB_H

#if !defined(__cplusplus)
#include <stdbool.h>
#endif

#include <stdint.h>
#include <stddef.h>

typedef int8_t             int8;   /**< 8-bit integer. */
typedef int16_t            int16;  /**< 16-bit integer. */
typedef int32_t            int32;  /**< 32-bit integer. */
typedef int64_t            int64;  /**< 64-bit integer. */
typedef uint8_t            uint8;  /**< Unsigned 8-bit integer. */
typedef uint16_t           uint16; /**< Unsigned 16-bit integer. */
typedef uint32_t           uint32; /**< Unsigned 32-bit integer. */
typedef uint64_t           uint64; /**< Unsigned 64-bit integer. */

// Use size_t for consistent type across 32-bit and 64-bit architectures
typedef size_t _size_t;

#ifdef  _WIN32
#define mmlib_api_entry __stdcall
#else
#define mmlib_api_entry
#endif

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(the_array) (sizeof(the_array)/sizeof(the_array[0]))
#endif

/*
 * Opaque handle used by MMLIB
 */
typedef void* mmlib_handle;

#define MMLIB_STATUS_FAIL_MASK    0x80000000
#define MMLIB_STATUS_WARNING_MASK 0x40000000

#define MMLIB_STATUS_SUCCESS_CODE(code) (code)
#define MMLIB_STATUS_WARNING_CODE(code) (MMLIB_STATUS_WARNING_MASK | (code))
#define MMLIB_STATUS_FAIL_CODE(code)    (MMLIB_STATUS_FAIL_MASK | (code))

/*
 * Status returned by various MMLIB engines
 */
typedef enum
{
    MMLIB_STATUS_OK                     = MMLIB_STATUS_SUCCESS_CODE(0),
    MMLIB_STATUS_NO_OUTPUT              = MMLIB_STATUS_SUCCESS_CODE(1),
    MMLIB_STATUS_UNSUPPORTED            = MMLIB_STATUS_WARNING_CODE(0),
    MMLIB_STATUS_FAIL                   = MMLIB_STATUS_FAIL_CODE(0),
    MMLIB_STATUS_OUT_OF_MEM             = MMLIB_STATUS_FAIL_CODE(1),
    MMLIB_STATUS_INVALID_PARAM          = MMLIB_STATUS_FAIL_CODE(2),
    MMLIB_STATUS_INVALID_STRUCTURE_SIZE = MMLIB_STATUS_FAIL_CODE(3),
    MMLIB_STATUS_INVALID_PLATFORM       = MMLIB_STATUS_FAIL_CODE(5),
    MMLIB_STATUS_INVALID_VERSION        = MMLIB_STATUS_FAIL_CODE(6),
    MMLIB_STATUS_BUFFER_INSUFFICIENT    = MMLIB_STATUS_FAIL_CODE(7),
    MMLIB_STATUS_DEVICE_REMOVED         = MMLIB_STATUS_FAIL_CODE(8),
    MMLIB_STATUS_REQUEST_DENIED         = MMLIB_STATUS_FAIL_CODE(9),
    MMLIB_STATUS_QUEUE_FULL             = MMLIB_STATUS_FAIL_CODE(10),
    MMLIB_STATUS_QUEUE_EMPTY            = MMLIB_STATUS_FAIL_CODE(11)
} mmlib_status;

typedef enum _mmlib_video_subsample
{
    MMLIB_YUV_420 = 0x0,
    MMLIB_YUV_422 = 0x1,
    MMLIB_YUV_444 = 0x2,
    MMLIB_YUV_400 = 0x3,
    MMLIB_YUV_NUM_SUB_SAMPLE
} mmlib_video_subsample;

/* Values are the number of bits per sample, so they can be used directly as numbers. */
typedef enum _mmlib_bit_depth
{
    MMLIB_BIT_DEPTH_8  = 8,
    MMLIB_BIT_DEPTH_10 = 10,
    MMLIB_BIT_DEPTH_12 = 12,
    MMLIB_BIT_DEPTH_16 = 16
} mmlib_bit_depth;

typedef enum _mmlib_patch_mode
{
    MMLIB_PATCH_MODE_BASE_ADDRESS_HI        = 0x0,  /**< For non - planar 2D texture resource or data buffer. */
    MMLIB_PATCH_MODE_BASE_ADDRESS_LO        = 0x1,  /**< For non - planar 2D texture resource or data buffer. */
    MMLIB_PATCH_MODE_LUMA_ADDRESS_HI        = 0x2,
    MMLIB_PATCH_MODE_LUMA_ADDRESS_LO        = 0x3,
    MMLIB_PATCH_MODE_CHROMA_ADDRESS_HI      = 0x4,
    MMLIB_PATCH_MODE_CHROMA_ADDRESS_LO      = 0x5,
    MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_HI    = 0x6,
    MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_LO    = 0x7,
    MMLIB_PATCH_MODE_BASE_PITCH             = 0x8,  /**< For non - planar 2D texture resource. */
    MMLIB_PATCH_MODE_LUMA_PITCH             = 0x9,
    MMLIB_PATCH_MODE_CHROMA_PITCH           = 0xa,
    MMLIB_PATCH_MODE_SWIZZLE_MODE           = 0xb,
    MMLIB_PATCH_MODE_CHROMA_OFFSET          = 0xc,  /**< in reconstructed: chroma_address_lo - luma_address_lo */
    MMLIB_PATCH_MODE_LUMA_ALIGNED_HEIGHT    = 0xd,
    MMLIB_PATCH_MODE_CHROMA_ALIGNED_HEIGHT  = 0xe,
    MMLIB_PATCH_MODE_LUMA_ALIGNED_SIZE      = 0xf,
    MMLIB_PATCH_MODE_CHROMA_ALIGNED_SIZE    = 0x10,
    MMLIB_PATCH_MODE_BUFFER_SIZE            = 0x11,
    MMLIB_PATCH_MODE_IMAGE_SIZE             = 0x12,
    MMLIB_PATCH_MODE_BUFFER_POOL_ADDRESS_HI = 0x13,
    MMLIB_PATCH_MODE_BUFFER_POOL_ADDRESS_LO = 0x14,
    MMLIB_PATCH_MODE_BASE_PITCH_IN_DWORDS   = 0x15,  /**< Row pitch of a linear non-planar 2D texture, in DWORDs. */
    MMLIB_PATCH_MODE_BASE_IS_8BPP           = 0x16,  /**< 1 if a non-planar 2D texture has one byte per pixel, else 0. */
    MMLIB_PATCH_NUM_MODE
} mmlib_patch_mode;

#define MMLIB_PATCH_MAX_PITCH_IN_DWORDS 4096

/* Specifies the type of engine */
typedef enum _mmlib_engine_type
{
    MMLIB_ENGINE_TYPE_VPE             = 0x2,
    MMLIB_ENGINE_TYPE_SHADER          = 0x3,
    MMLIB_ENGINE_TYPE_NVE_DECODE      = 0x4,
    MMLIB_ENGINE_TYPE_NVE_ENCODE      = 0x5,
    MMLIB_ENGINE_TYPE_NVE_JPEG        = 0x8,
    MMLIB_ENGINE_TYPE_MAX
} mmlib_engine_type;

/* Specifies which MMlib Queue Types this device has. */
typedef enum
{
    MMLIB_QUEUE_TYPE_VIDEO_DECODE            = 0x0,
    MMLIB_QUEUE_TYPE_VIDEO_ENCODE            = 0x1,
    MMLIB_QUEUE_TYPE_MOTION_ESTIMATION       = 0x2,
    MMLIB_QUEUE_TYPE_VIDEO_PROCESS           = 0x3,
    // 0x4 - 0x5 reserved
    MMLIB_QUEUE_TYPE_MOTION_ESTIMATION_ML    = 0x6,  ///< NVE Motion Estimation ML engine queue
    MMLIB_QUEUE_TYPE_COUNT
} mmlib_queue_type;

/*
 * Defines the bitmask for each supported queu type
 */
typedef enum _mmlib_queue_type_support
{
    MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_DECODE            = (1 << (uint32)(MMLIB_QUEUE_TYPE_VIDEO_DECODE)),
    MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_ENCODE            = (1 << (uint32)(MMLIB_QUEUE_TYPE_VIDEO_ENCODE)),
    MMLIB_QUEUE_TYPE_SUPPORT_MOTION_ESTIMATION       = (1 << (uint32)(MMLIB_QUEUE_TYPE_MOTION_ESTIMATION)),
    MMLIB_QUEUE_TYPE_SUPPORT_VIDEO_PROCESS           = (1 << (uint32)(MMLIB_QUEUE_TYPE_VIDEO_PROCESS)),
    MMLIB_QUEUE_TYPE_SUPPORT_MOTION_ESTIMATION_ML    = (1 << (uint32)(MMLIB_QUEUE_TYPE_MOTION_ESTIMATION_ML)),
} mmlib_queue_type_support;

typedef enum _mmlib_buffer_type
{
    MMLIB_COMMAND_BUFFER  = 0x0,
    MMLIB_EMBEDDED_BUFFER = 0x1,
    MMLIB_SESSION_BUFFER  = 0x2,
    MMLIB_FEEDBACK_BUFFER = 0x3,
    MMLIB_QUERY_BUFFER    = 0x4,
    MMLIB_NUM_BUFFER
} mmlib_buffer_type;

typedef enum _mmlib_query_cmd_type
{
    MMLIB_QUERY_CMD_TYPE_TIMESTAMP         = 0x0,
    MMLIB_QUERY_CMD_TYPE_DECODE_STATISTICS = 0x1,
    MMLIB_QUERY_CMD_TYPE_COUNT
} mmlib_query_cmd_type;


/*
 * Defines a width and height for a 2D image region. The dimensions could be pixels, blocks, or bytes
 * depending on context.
 */
typedef struct _mmlib_extent_2d
{
    uint32 width;  /**< Width of region. */
    uint32 height; /**< Height of region. */
} mmlib_extent_2d;

/** @struct mmlib_allocator
 *  @brief System Allocator structure
 */
typedef struct _mmlib_allocator
{
    void*  alloc_ctx; /**< Context for the allocator, can be used to pass in client allocator */
    void*  (mmlib_api_entry* pfn_mmlib_zalloc)(void* alloc_ctx, _size_t size);
    uint32 (mmlib_api_entry* pfn_mmlib_free)(void* alloc_ctx, void* ptr);
} mmlib_allocator;

/** @struct mmlib_logger
 *  @brief Logger
 */
typedef struct _mmlib_logger
{
    void* log_ctx;
    void (*pfn_mmlib_log)(void* log_ctx, const char* fmt, ...);
} mmlib_logger;


#pragma pack(push, 1)

/** @struct mmlib_ip_fw_version
 *  @brief 32 bit Firmware version structure for MM IPs.
 */
typedef union _mmlib_ip_fw_version
{
    struct
    {
        uint32 revision : 10;
        uint32 minor : 8;
        uint32 major : 8;
        uint32 sub_sys_id : 4;
        uint32 fw_var_id : 2;
    };
    uint32 u32_all;
} mmlib_ip_fw_version;

#pragma pack(pop)

/* Specifies which VPE IP level this device has. */
typedef enum _mmlib_vpe_ip_level
{
    MMLIB_VPE_IP_NONE = 0x0, /**< @internal The device does not have an VPEIP block, or its level cannot be determined */
    MMLIB_VPE_IP_1    = 0x1, /**< VPE v1 */
    MMLIB_VPE_IP_1_1  = 0x2, /**< VPE v1.1 */
} mmlib_vpe_ip_level;

/** @struct mmlib_nve_hw_info
 *  @brief HW info for NVE
 */
typedef struct _mmlib_nve_hw_info
{
    uint32 hardware_type;          /**< Type of hardware >**/
    uint32 hardware_major_version; /**< The major version of the engine */
    uint32 hardware_minor_version; /**< The minor version of the engine */
    uint32 hardware_revision;      /**< The revision(or variant) of the engine */
    uint32 firmware_version;       /**< The firmware version */
    uint32 ip_level;
} mmlib_nve_hw_info;

/** @struct mmlib_vpe_hw_info
 *  @brief HW info for VPE
 */
typedef struct _mmlib_vpe_hw_info
{
    uint32 hardware_major_version; /**< The major version of the engine */
    uint32 hardware_minor_version; /**< The minor version of the engine */
    uint32 hardware_revision;      /**< The revision(or variant) of the engine */
    uint32 hardware_variant;       /**< The minor version of the engine */
    uint32 firmware_version;       /**< The firmware version */
    uint32 ip_level;

    uint32 num_vpe_instances;
    bool   collaboration_mode;
} mmlib_vpe_hw_info;

/** @struct mmlib_hw_info
 *  @brief Shared HW info for all engines
 */
typedef struct _mmlib_hw_info
{
    uint32 asic_family_id;   /**< The ASIC family Id */
    uint32 asic_revision_id; /**< The ASIC revision Id */
    uint32 asic_device_id;   /**< The ASIC device Id */

    union
    {
        mmlib_nve_hw_info      nve_hw_info;
        mmlib_vpe_hw_info      vpe_hw_info;
    };

} mmlib_hw_info;


/** @struct mmlib_init_input
 *  @brief Structure to encapsulate the information
 */
typedef struct _mmlib_init_input
{
    mmlib_hw_info   info;
    mmlib_logger    logger;    /**< logger */
    mmlib_allocator allocator; /**< sys memory allocator */
} mmlib_init_input;

/** @struct mmlib_cmd_size
 *  @brief Structure that holds the command buffer size
 */
typedef struct _mmlib_cmd_size
{
    uint32 cmd_size;            /**< Size of the Cmd buffer */
    uint32 embedded_size;       /**< Size of the Embedded Data */
    uint32 cmd_patch_size;      /**< Size of the patching list for Cmd buffer */
    uint32 embedded_patch_size; /**< Size of the patching list for Embedded Data */
} mmlib_cmd_size;

/** @struct mmlib_address
 *  @brief Structure to hold 64-bit address value
 */
typedef union _mmlib_address
{
    struct
    {
        uint32 addr_lo;
        uint32 addr_hi;
    } u;
    uint64 addr;
} mmlib_address;

/** @struct mmlib_buffer
 *  @brief Video structure that holds decode buffer information
 */
typedef struct _mmlib_buffer
{
    mmlib_buffer_type buffer_type; /**< buffer types */
    mmlib_handle      buffer;      /**< buffer handle */
    uint32*           cpu_ptr;     /**< CPU pointer to the buffer */
    mmlib_address     gpu_address; /**< GPU address of the buffer */
} mmlib_buffer;

typedef enum
{
    MMLIB_ENC_VIDEO_RESOURCE_TYPE_IMAGE  = 0x0,
    MMLIB_ENC_VIDEO_RESOURCE_TYPE_BUFFER = 0x1
} mmlib_enc_video_resource_type;

/** @struct mmlib_buffer
 *  @brief Video structure that holds decode buffer information
 */
typedef struct _mmlib_resource
{
    mmlib_enc_video_resource_type resource_type;
    mmlib_handle                  handle;
    union
    {
        uint32 subresource_index;
        uint64 offset;
    };
} mmlib_resource;

/** @struct mmlib_cmd_buffer
 *  @brief buffer structure that holds command
 */
typedef struct _mmlib_cmd_buffer
{
    uint8         num_buffers; /**< Number of buffers */
    mmlib_buffer* buffers;     /**< Array of buffers */
} mmlib_cmd_buffer;

/** @struct mmlib_cmd_patch_info
 *  @brief Structure to capture the patching list when generating the commands
 */
typedef struct _mmlib_cmd_patch_info
{
    uint32           cmd_buffer_offset; /**< The offset in command buffer to patch */
    uint32           data_size;         /**< The size in BYTEs of the data to patch */
    mmlib_patch_mode patch_mode;        /**< Patch mode */
    mmlib_handle     resource_obj;
    uint32           data_offset;       /**< The offset of concerned data in resource to which the patch applies */
    uint32           query_slot;        /**< The query slot index */
    uint8            array_slice;       /**< The array slice index */
    uint32           reserved[9];
} mmlib_cmd_patch_info;

/** @struct mmlib_end_query_info
 *  @brief Video structure that holds EndQuery metadata information
 */
typedef struct _mmlib_end_query_info
{
    mmlib_query_cmd_type cmd_type;
    union
    {
        struct
        {
            mmlib_buffer* ts_buf;
        } timestamp;
    };
} mmlib_end_query_info;

/** @struct mmlib_resolve_query_info
 *  @brief Video structure that holds ResolveQuery metadata information
 */
typedef struct _mmlib_resolve_query_info
{
    mmlib_query_cmd_type cmd_type;
    union
    {
        struct
        {
            mmlib_buffer* src_buf;
            mmlib_buffer* dst_buf;
            uint32        copy_size;
        } timestamp;
        struct
        {
            uint32 query_count;
        } decode_statistics;
    };
} mmlib_resolve_query_info;


typedef enum _mmlib_plane_type
{
    MMLIB_PLANE_TYPE_ARGB = 0x0,
    MMLIB_PLANE_TYPE_AYUV = 0x1,
    MMLIB_PLANE_TYPE_A    = 0x2,
    MMLIB_PLANE_TYPE_R    = 0x3,
    MMLIB_PLANE_TYPE_G    = 0x4,
    MMLIB_PLANE_TYPE_B    = 0x5,
    MMLIB_PLANE_TYPE_LUMA = 0x6,
    MMLIB_PLANE_TYPE_CbCr = 0x7,
    MMLIB_PLANE_TYPE_Cb   = 0x8,
    MMLIB_PLANE_TYPE_Cr   = 0x9
} mmlib_plane_type;

typedef enum _mmlib_pixel_format
{
    MMLIB_PIXEL_FORMAT_UNKNOWN                   = 0x0,
    MMLIB_PIXEL_FORMAT_R16G16B16A16_FLOAT        = 0x1,
    MMLIB_PIXEL_FORMAT_R16G16B16A16_UNORM        = 0x2,
    MMLIB_PIXEL_FORMAT_R16G16B16A16_UINT         = 0x3,
    MMLIB_PIXEL_FORMAT_R16G16B16A16_SNORM        = 0x4,
    MMLIB_PIXEL_FORMAT_R10G10B10A2_UNORM         = 0x5,
    MMLIB_PIXEL_FORMAT_R10G10B10A2_UINT          = 0x6,
    MMLIB_PIXEL_FORMAT_R11G11B10_FLOAT           = 0x7,
    MMLIB_PIXEL_FORMAT_B8G8R8A8_UNORM            = 0x8,
    MMLIB_PIXEL_FORMAT_B8G8R8X8_UNORM            = 0x9,
    MMLIB_PIXEL_FORMAT_R8G8B8A8_UNORM            = 0xa,
    MMLIB_PIXEL_FORMAT_R8G8B8A8_UINT             = 0xb,
    MMLIB_PIXEL_FORMAT_R8_UNORM                  = 0xc,
    MMLIB_PIXEL_FORMAT_R8_UINT                   = 0xd,
    MMLIB_PIXEL_FORMAT_R16_UNORM                 = 0xe,
    MMLIB_PIXEL_FORMAT_R16_UINT                  = 0xf,
    MMLIB_PIXEL_FORMAT_R9G9B9E5_SHAREDEXP        = 0x10,
    MMLIB_PIXEL_FORMAT_AYUV                      = 0x11,
    MMLIB_PIXEL_FORMAT_Y410                      = 0x12,
    MMLIB_PIXEL_FORMAT_Y416                      = 0x13,
    MMLIB_PIXEL_FORMAT_NV12                      = 0x14,
    MMLIB_PIXEL_FORMAT_P010                      = 0x15,
    MMLIB_PIXEL_FORMAT_P016                      = 0x16,
    MMLIB_PIXEL_FORMAT_YUY2                      = 0x17,
    MMLIB_PIXEL_FORMAT_Y210                      = 0x18,
    MMLIB_PIXEL_FORMAT_Y216                      = 0x19,
    MMLIB_PIXEL_FORMAT_P208                      = 0x1a,
    MMLIB_PIXEL_FORMAT_P216                      = 0x1b,
    MMLIB_PIXEL_FORMAT_R8G8B8A8_PLANAR_UINT      = 0x1c,
    MMLIB_PIXEL_FORMAT_R10G10B10A10_PLANAR_UINT  = 0x1d,
    MMLIB_PIXEL_FORMAT_R16G16B16A16_PLANAR_FLOAT = 0x1e,
    MMLIB_PIXEL_FORMAT_R8G8B8X8_UNORM            = 0x1f,
    MMLIB_PIXEL_FORMAT_R32G32B32A32_FLOAT        = 0x20,
    MMLIB_PIXEL_FORMAT_R32_FLOAT                 = 0x21,
    MMLIB_PIXEL_FORMAT_R32_UINT                  = 0x22,
    MMLIB_PIXEL_FORMAT_B10G10R10A2_UNORM         = 0x23,
    MMLIB_PIXEL_FORMAT_B10G10R10A2_UINT          = 0x24,
    MMLIB_PIXEL_FORMAT_I420                      = 0x25, /**< 8-bit triplanar 4:2:0 */
    MMLIB_PIXEL_FORMAT_YV16                      = 0x26, /**< 8-bit triplanar 4:2:2 */
    MMLIB_PIXEL_FORMAT_YV24                      = 0x27, /**< 8-bit triplanar 4:4:4 */
    MMLIB_PIXEL_FORMAT_I010                      = 0x28, /**< 10-bit triplanar 4:2:0 */
    MMLIB_PIXEL_FORMAT_I210                      = 0x29, /**< 10-bit triplanar 4:2:2 */
    MMLIB_PIXEL_FORMAT_I410                      = 0x2a, /**< 10-bit triplanar 4:4:4 */
    MMLIB_PIXEL_FORMAT_I016                      = 0x2b, /**< 16-bit triplanar 4:2:0 */
    MMLIB_PIXEL_FORMAT_I216                      = 0x2c, /**< 16-bit triplanar 4:2:2 */
    MMLIB_PIXEL_FORMAT_I416                      = 0x2d, /**< 16-bit triplanar 4:4:4 */
    MMLIB_PIXEL_FORMAT_P210                      = 0x2e, /**< 10-bit semi-planar 4:2:2 */
} mmlib_pixel_format;

/** @enum mmlib_dcc_comp_mode
 *  @brief DCC compression mode
 */
typedef enum _mmlib_dcc_comp_mode
{
    MMLIB_DCC_COMP_MODE_BYPASS_COMPRESSION         = 0,
    MMLIB_DCC_COMP_MODE_ENABLE_COMPRESSION         = 1,
    MMLIB_DCC_COMP_MODE_WRITE_COMPRESSION_DISABLED = 2,
    MMLIB_DCC_COMP_MODE_RESERVED                   = 3,
} mmlib_dcc_comp_mode;

/** @enum mmlib_dcc_num_type
 *  @brief DCC number type
 */
typedef enum _mmlib_dcc_num_type
{
    MMLIB_DCC_TYPE_UNORM     = 0,
    MMLIB_DCC_TYPE_SNORM     = 1,
    MMLIB_DCC_TYPE_USCALED   = 2,
    MMLIB_DCC_TYPE_SSCALED   = 3,
    MMLIB_DCC_TYPE_UINT      = 4,
    MMLIB_DCC_TYPE_SINT      = 5,
    MMLIB_DCC_TYPE_SRGB      = 6,
    MMLIB_DCC_TYPE_FLOAT     = 7,
    MMLIB_DCC_TYPE_UNDEFINED = 8,
} mmlib_dcc_num_type;

/** @enum mmlib_max_uncompress_size
 *  @brief DCC max uncompressed block size
 */
typedef enum _mmlib_max_uncompress_size
{
    MMLIB_MAX_UNCOMPRESS_SIZE_128B = 0,
    MMLIB_MAX_UNCOMPRESS_SIZE_256B = 1,
} mmlib_max_uncompress_size;

/** @enum mmlib_max_compress_size
 *  @brief DCC max compressed block size
 */
typedef enum _mmlib_max_compress_size
{
    MMLIB_MAX_COMPRESS_SIZE_64B  = 0,
    MMLIB_MAX_COMPRESS_SIZE_128B = 1,
    MMLIB_MAX_COMPRESS_SIZE_256B = 2,
} mmlib_max_compress_size;

typedef struct _mmlib_plane_address
{
    mmlib_address address;
    mmlib_address meta_data_address;
    mmlib_address dcc_const_color;
} mmlib_plane_address;

typedef struct _mmlib_dcc_setting
{
    bool enable;                           /**< Enable DCC */
    union
    {
        /** @brief DCC params for internal/display DCC */
        struct
        {
            uint8  dcc_indp_blk; /**< Size of DCC key in blocks */
            uint32 meta_pitch;   /**< Pitch of the DCC meta data surface */
            uint64 meta_offset;  /**< Offset of meta surface addr from first display surface */
        } internal;
        /** @brief DCC params for centralized DCC input path: filled by the client, only comp_mode */
        struct
        {
            mmlib_dcc_comp_mode comp_mode; /**< DCC compression mode */
        } centralized_input;

        /** @brief DCC params for centralized DCC. Enum bitfields keep sizeof(mmlib_dcc_setting) identical
         *  across build configurations, so mmlib_surface_info stays ABI-stable between clients and MMLIB backends.
         *  Widths hold the full enum range non-negative (num_type=8 needs 5 bits, max_comp=2 needs 3). */
        struct
        {
            mmlib_dcc_comp_mode       comp_mode;                          /**< DCC compression mode */
            mmlib_dcc_num_type        num_type_plane0              : 5;   /**< DCC number type for destination plane0 */
            mmlib_dcc_num_type        num_type_plane1              : 5;   /**< DCC number type for destination plane1 (chroma for YUV planar) */
            mmlib_max_uncompress_size max_uncomp_block_size_plane0 : 2;   /**< DCC max uncompressed block size for destination plane0 */
            mmlib_max_uncompress_size max_uncomp_block_size_plane1 : 2;   /**< DCC max uncompressed block size for destination plane1 */
            mmlib_max_compress_size   max_comp_block_size_plane0   : 3;   /**< DCC max compressed block size for destination plane0 */
            mmlib_max_compress_size   max_comp_block_size_plane1   : 3;   /**< DCC max compressed block size for destination plane1 */
            uint32                    uav_video_mm                 : 1;   /**< DCC UAV video flag (shaderWrite) for destination */
        } centralized_output;
    };
} mmlib_dcc_setting;

typedef struct _mmlib_plane_info
{
    mmlib_plane_type    type;
    mmlib_plane_address plane_address;
    uint32              width;         /**< Width of the surface in pixels */
    uint32              height;        /**< Height of the rectangle in pixels */
    uint32              pitch;         /**< Horizintal pitch alignment of the plane in pixels */
    uint32              swizzle_mode;
    uint32              tile_swizzle;
    uint32              size;          /**< Size of the plane in bytes */
} mmlib_plane_info;

#define MAX_NUM_SURFACE_PLANES 4 /**< Maximum number of planes in a an image surface */

typedef struct _mmlib_surface_info
{
    mmlib_handle       surface;
    mmlib_pixel_format format;
    uint32             swizzle;
    mmlib_dcc_setting  dcc;
    uint8              tmz;
    uint8              num_planes;
    mmlib_plane_info   plane[MAX_NUM_SURFACE_PLANES];
} mmlib_surface_info;

#define MMLIB_PLANE_SWIZZLE_MODE_LINEAR 0x0 /**< mmlib_plane_info.swizzle_mode of a linear plane */

/** Bytes per pixel of a single-plane pixel format; 0 for multi-plane, packed-YUV or unknown formats. */
static inline uint32 MmlibGetSinglePlanePixelSize(mmlib_pixel_format format)
{
    uint32 pixelSize = 0;
    switch (format)
    {
    case MMLIB_PIXEL_FORMAT_R8_UNORM:
    case MMLIB_PIXEL_FORMAT_R8_UINT:
        pixelSize = 1;
        break;
    case MMLIB_PIXEL_FORMAT_R16_UNORM:
    case MMLIB_PIXEL_FORMAT_R16_UINT:
        pixelSize = 2;
        break;
    case MMLIB_PIXEL_FORMAT_R10G10B10A2_UNORM:
    case MMLIB_PIXEL_FORMAT_R10G10B10A2_UINT:
    case MMLIB_PIXEL_FORMAT_R11G11B10_FLOAT:
    case MMLIB_PIXEL_FORMAT_B8G8R8A8_UNORM:
    case MMLIB_PIXEL_FORMAT_B8G8R8X8_UNORM:
    case MMLIB_PIXEL_FORMAT_R8G8B8A8_UNORM:
    case MMLIB_PIXEL_FORMAT_R8G8B8A8_UINT:
    case MMLIB_PIXEL_FORMAT_R8G8B8X8_UNORM:
    case MMLIB_PIXEL_FORMAT_R32_FLOAT:
    case MMLIB_PIXEL_FORMAT_R32_UINT:
    case MMLIB_PIXEL_FORMAT_B10G10R10A2_UNORM:
    case MMLIB_PIXEL_FORMAT_B10G10R10A2_UINT:
        pixelSize = 4;
        break;
    default:
        break;
    }
    return pixelSize;
}

/** @enum mmlib_cmd_type
 *  @brief Enum for differetn type of cmds
 */
typedef enum _mmlib_cmd_type
{
    MMLIB_PREDICATION_CMD             = 0x0,
    MMLIB_MARKER_CMD                  = 0x1,
    MMLIB_END_QUERY_TIMESTAMP_CMD     = 0x2,
    MMLIB_RESOLVE_QUERY_TIMESTAMP_CMD = 0x3,
    MMLIB_END_QUERY_DEC_STAT_CMD      = 0x4,
    MMLIB_RESOLVE_QUERY_DEC_STAT_CMD  = 0x5,
    MMLIB_WRITE_MEMORY_CMD            = 0x6
} mmlib_cmd_type;

/** @struct mmlib_init_output
 *  @brief MMLIB engine Structure. Contains details of all the engines supported by MMLIB
 */
typedef struct _mmlib_init_output
{
    mmlib_handle handle;
    uint32       supported_queue; /**< Supported Queue types bitmask @mmlib_queue_type_support */
} mmlib_init_output;

/*
 * Common Interface functions between all MMLIB engines.
 */

/** @brief MMLIB function to get command size.
 *
 * @param[in]       engine          MMLib engine handle
 * @param[in]       type            Command type
 * @param[out]      cmd_size        Command size
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_get_cmd_size)(
    mmlib_handle    engine,
    mmlib_cmd_type  type,
    mmlib_cmd_size* cmd_size);

/** @brief MMLIB function to build preamble command.
 *
 * @param[in]       in              MMLib device handle
 * @param[out]      out             MMLib device handle
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_preamble_cmd)(
    mmlib_handle in,
    mmlib_handle out);

/** @brief MMLIB function to build postamble command.
 *
 * @param[in]       in              MMLib device handle
 * @param[out]      out             MMLib device handle
 * @return          mmlib_status    Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_postamble_cmd)(
    mmlib_handle in,
    mmlib_handle out);
/** @brief MMLIB function to build predication command.
 *
 * @param[in]       engine              MMLib engine handle
 * @param[out]      p_cmd_ptr           CPU address pointer to cmd buffer
 * @param[in]       p_predication_buf   Pointer to predication buffer
 * @param[in]       pred_polarity       Predication polarity
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_predication_cmd)(
    mmlib_handle  engine,
    uint32*       p_cmd_ptr,
    mmlib_buffer* p_predication_buf,
    uint8         pred_polarity);

/** @brief MMLIB function to build Marker command.
 *
 * @param[in]       engine              MMLib engine handle
 * @param[in]       p_cmd_ptr           CPU address pointer to cmd buffer
 * @param[in]       p_ts_buf            Buffer to timestamp buffer
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_marker_cmd)(
    mmlib_handle  engine,
    uint32*       p_cmd_ptr,
    mmlib_buffer* p_ts_buf);

/** @brief MMLIB function to build WriteMemory command (writes 'data' to 'dest_gpu_va').
 *         Used to record vk_event Set/Reset on video queues.
 *
 * @param[in]       engine              MMLib engine handle
 * @param[in]       p_cmd_ptr           CPU address pointer to cmd buffer
 * @param[in]       dest_gpu_va         GPU virtual address where 'data' will be written by the engine
 * @param[in]       data                The 32-bit value to write (1=Set, 0=Reset for VkEvent)
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_write_memory_cmd)(
    mmlib_handle  engine,
    uint32*       p_cmd_ptr,
    uint64        dest_gpu_va,
    uint32        data);

/** @brief MMLIB function to build End Query command.
 *
 * @param[in]       engine              MMLib engine handle
 * @param[in]       end_query_info      EndQuery metadata
 * @param[in]       p_cmd_buf           Pointer to command buffer
 * @param[in]       p_cmd_ptr           CPU address pointer to cmd buffer
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_end_query_cmd)(
    mmlib_handle         engine,
    mmlib_end_query_info end_query_info,
    mmlib_cmd_buffer*    p_cmd_buf,
    uint32*              p_cmd_ptr);

/** @brief MMLIB function to build Resolve Query command.
 *
 * @param[in]       engine              MMLib engine handle
 * @param[in]       resolve_query_info  ResolveQuery metadata
 * @param[out]      p_cmd_buf           Pointer to command buffer
 * @param[out]      p_cmd_ptr           CPU address pointer to cmd buffer
 * @return          mmlib_status        Indicating success or failure
 */
typedef mmlib_status(mmlib_api_entry* pfn_mmlib_build_resolve_query_cmd)(
    mmlib_handle             engine,
    mmlib_resolve_query_info resolve_query_info,
    mmlib_cmd_buffer*        p_cmd_buf,
    uint32*                  p_cmd_ptr);

#endif /* !_MMLIB_H */
