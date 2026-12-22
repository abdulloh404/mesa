/*
 * SPDX-License-Identifier: MIT
 */

#pragma once
#include "mmlib.h"
#include "mmlib_encode.h"
#include <new> // For placement new
#include <cstdint>

namespace Nve
{
    // Templated allocation function that constructs object
    template <typename T, typename... Args>
    T *mmlib_new(mmlib_allocator const *p_allocator, Args &&...args) noexcept
    {
        if (p_allocator == nullptr)
        {
            return nullptr;
        }

        void *p_mem = p_allocator->pfn_mmlib_zalloc(p_allocator->alloc_ctx, sizeof(T));
        if (p_mem == nullptr)
        {
            return nullptr;
        }

        // Placement new to call constructor
        return ::new (p_mem) T(static_cast<Args &&>(args)...);
    }

    // Templated deletion function that calls destructor before freeing
    template <typename T>
    void mmlib_delete(T *ptr, mmlib_allocator const *p_allocator) noexcept
    {
        if (ptr != nullptr && p_allocator != nullptr)
        {
            ptr->~T(); // Explicitly call destructor
            p_allocator->pfn_mmlib_free(p_allocator->alloc_ctx, ptr);
        }
    }

    class Helper
    {
        public:

        typedef union _PM4_TYPE_0_HEADER
        {
            struct
            {
                unsigned int base : 16; ///< the DWORD Memory-mapped address
                unsigned int count : 14; ///< count of DWORDs in the *information* body (N - 1 for N dwords)
                unsigned int type : 2; ///< packet identifier. It should be 0 for type 0 packets.
            };
            unsigned int u32All;

        } PM4_TYPE_0_HEADER;

        struct NveIbHeader
        {
            uint32 sigSessionID;    // 'SEID' signature for session ID
            uint32 sizeInDWORD;     // size of the IB header, always 4
            uint32 sessionID;       // video session ID
            uint32 reserved;        // not used
        };

        // Little endian FourCC byte ordering
        #define MAKE_FOURCC(a, b, c, d) ((uint32)(a) | ((uint32)(b) << 8) | \
            ((uint32)(c) << 16) | ((uint32)(d) << 24))

		// 'SEID' literal is stored in reverse byte order in memory on little endian platform.
		// Use MAKE_FOURCC with pre-swapped value to generate the correct value for comparison in firmware.
        static const uint32 NveSigSessionID = MAKE_FOURCC('D', 'I', 'E', 'S');

        static const uint32 H264Level = 41;
        static const uint32 WidthUHD = 3840;
        static const uint32 HeightUHD = 2160;
        static const uint32 DpbRefUHD = 6;
        static const uint32 DpbAlignment = 4096;
        static const uint32 EmbeddedAlignment = 256;
        static const uint32 SessionAlignment = 256;

        static const uint32 H264MbWidth = 16;
        static const uint32 H264MbHeight = 16;

        static const uint32 NveCmdSize             = 3 * 2 * sizeof(uint32);  // DATA0 + DAT1 + CMD
        static const uint32 NveEngineEnableCmdSize = 2 * sizeof(uint32);      // ENGINE_CNTL + ENGINE_CNTL_ENABLE

        static const uint32 NveCmdData0 = 0;
        static const uint32 NveCmdData1 = 1;

        static const uint32 FIELD_MODE_INTERLEAVE = 0;
        static const uint32 ARRAY_MODE_LINEAR = 0;
        static const uint32 TILE_LINEAR = 0;

        static const int32 CLAMP(int32 value, int32 min, int32 max)
        {
            return (((value) < (min)) ? (min) : (((value) > (max)) ? (max) : (value)));
        }

        // =====================================================================================================================
        // Returns the high 32 bits of a 64-bit integer.
        // @returns Returns the high 32 bits of a 64-bit integer.
        static const uint32 HighPart(
            uint64 value)  ///< 64-bit input value.
        {
            return (value & 0xFFFFFFFF00000000) >> 32;
        }

        // =====================================================================================================================
        // Returns the low 32 bits of a 64-bit integer.
        // @returns Returns the low 32 bits of a 64-bit integer.
        static const uint32 LowPart(
            uint64 value)  ///< 64-bit input value.
        {
            return (value & 0x00000000FFFFFFFF);
        }

        // =====================================================================================================================
        // Combines the low and high 32 bits of a 64-bit integer.
        // @returns Returns the 64-bit integer.
        static const uint64 Uint64CombineParts(
            uint32 lowPart,
            uint32 highPart)
        {
            return (uint64(highPart) << 32) | uint64(lowPart);
        }

        static uint32 AlignValue(
            uint32 value,      ///< [in] the value to align
            uint32 alignment   ///< [in] the alignment
        )
        {
            return ((value + (alignment - 1)) & ~(alignment - 1));
        }

        static uint64 AlignValue64(
            uint64 value,      ///< [in] the value to align
            uint64 alignment   ///< [in] the alignment
        )
        {
            return ((value + (alignment - 1)) & ~(alignment - 1));
        }

        static uint32 NumBytesToNumDwords(
            uint32 numBytes)  ///< Byte count to convert.
        {
            return AlignValue(numBytes, static_cast<uint32>(sizeof(uint32))) / sizeof(uint32);
        }

        static uint32 GetChromaHeightPitch(uint32_t ref_luma_height_pitch, mmlib_video_subsample sampling)
        {
            if (sampling == MMLIB_YUV_400)
            {
                return 0;
            }
            else if (sampling == MMLIB_YUV_420)
            {
                return ref_luma_height_pitch >> 1;
            }
            else if (sampling == MMLIB_YUV_444)
            {
                return ref_luma_height_pitch << 1;
            }

            return 0;
        }

        static bool IsLargerThan4k(uint32 width, uint32 height)
        {
            return (width * height > 4096 * 3000) ? true : false;
        }
    };
}
