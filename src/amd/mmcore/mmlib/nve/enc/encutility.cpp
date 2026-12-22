/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encutility.cpp
* @brief Contains the utility functions including memory alloction, debug print functionalities
***************************************************************************************************
*/
#include <stdio.h>
#include <stdarg.h>
#include <memory.h>
#include "encutility.h"

static_assert(MMLIB_PATCH_MAX_PITCH_IN_DWORDS == ENC__QP_MAP_MAX_PITCH_DWORDS,
              "MMLIB_PATCH_MAX_PITCH_IN_DWORDS must match the NVE QP map pitch limit");
#define LOG_BUFFER_SIZE 1024

#ifdef _WIN32
void* _CDECL operator new(_size_t size, MMLibNVE::EncUtilClientSettings* pClientSettings) noexcept
#else
void* _CDECL operator new(size_t size, MMLibNVE::EncUtilClientSettings* pClientSettings) noexcept
#endif
{
    void* pMem = nullptr;
    if (pClientSettings)
    {
        pMem = pClientSettings->Alloc(size);
    }
    return pMem;
}

void _CDECL operator delete(void* ptr, MMLibNVE::EncUtilClientSettings* pClientSettings) noexcept
{
    if (pClientSettings)
    {
        pClientSettings->Dealloc(ptr);
    }
}

#ifdef _WIN32
void* _CDECL operator new(_size_t size, MMLibNVE::MmlibEncRuntimeSettings* pSettings) noexcept
#else
void* _CDECL operator new(size_t size, MMLibNVE::MmlibEncRuntimeSettings* pSettings) noexcept
#endif
{
    void* pMem = nullptr;
    if ((pSettings != nullptr) && (pSettings->pAllocator != nullptr))
    {
        pMem = pSettings->pAllocator->pfn_mmlib_zalloc(pSettings->pAllocator->alloc_ctx, size);
    }
    return pMem;
}

void _CDECL operator delete(void* ptr, MMLibNVE::MmlibEncRuntimeSettings* pSettings) noexcept
{
    if ((pSettings != nullptr) && pSettings->pAllocator != nullptr)
    {
        pSettings->pAllocator->pfn_mmlib_free(pSettings->pAllocator->alloc_ctx, ptr);
    }
}


namespace MMLibNVE{

DbgLogLevel g_enc_currentLogLevel;

EncUtilClientSettings* CreateClientSettings(MmlibEncRuntimeSettings* pCBs)
{
    EncUtilClientSettings* pClientSettings = nullptr;
    if ((pCBs != nullptr) && (pCBs->pAllocator->pfn_mmlib_zalloc != nullptr))
    {
        MmlibEncUtilClientSettings* pMmlibEncClientSettings = reinterpret_cast<MmlibEncUtilClientSettings*>(new(pCBs) MmlibEncUtilClientSettings(pCBs));
        if (pMmlibEncClientSettings != nullptr)
        {
            pClientSettings = pMmlibEncClientSettings;
        }
    }
    return pClientSettings;
}

void DestroyClientSettings(
    EncUtilClientSettings* pClientSettings)
{
    if (pClientSettings != nullptr)
    {
        MmlibEncUtilClientSettings* pMmlibEncClientSettings = static_cast<MmlibEncUtilClientSettings*>(pClientSettings);
        const mmlib_allocator& allocator = pMmlibEncClientSettings->GetAllocator();
        if (allocator.pfn_mmlib_free && allocator.alloc_ctx)
        {
            allocator.pfn_mmlib_free(allocator.alloc_ctx, pMmlibEncClientSettings);
        }
    }
}
void EncSetLogLevel(DbgLogLevel level)
{
    g_enc_currentLogLevel = level;
}

/**
***************************************************************************************************
*   EncCalculateLog2
*
*   @brief
*       calculate log2 of a power of 2 value
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncCalculateLog2(uint32 input)
{
    uint64 bits = input - 1;
    uint64 numberOfBits = 0;
    numberOfBits = bits - ((bits >> 1) & 0x7777777777777777ULL) -
        ((bits >> 2) & 0x3333333333333333ULL) - ((bits >> 3) & 0x01111111111111111ULL);
    return static_cast<uint32>((((numberOfBits + (numberOfBits >> 4)) & 0x0F0F0F0F0F0F0F0FULL)) % 255);
}

/**
***************************************************************************************************
*   EncGetMaxBits
*
*   @brief
*       Get max number of bits in an integer
*
*   @return
*       uint32
*
***************************************************************************************************
*/
uint32 EncGetMaxBits(uint32 number)
{
    uint32 numBits = 1;
    while (((1U << numBits) - 1U) < number)
    {
        numBits++;
    }
    return numBits;
}


/***********************************************************************************
As this function call needs to log message, declare it as BaseClass's member function.
Otherwise, each call needs to pass client settings.
***********************************************************************************/
uint32 BaseClass::AlignValue(
    uint32 value,       ///< [in] the value to align
    uint32 alignment    ///< [in] the alignment
) const
{
    ASSERT_MESSAGE(IsPowerOfTwo(alignment), L"alignment is not a power of 2");
    return ((value + (alignment - 1)) & ~(alignment - 1));
}

///// Constructor set fallback way.
//MmlibEncRuntimeSettings::MmlibEncRuntimeSettings()
//{
//    m_memCpyCB = ECMemCpyCB;
//    m_memoryAllocCB = ECMemoryAllocCB;
//    m_memFreeCB = ECMemFreeCB;
//    m_debugPrintCB = ECDebugPrintCB;
//    m_debugPrintExCB = ECDebugPrintExCB;
//    m_querySettingCB = ECQuerySettingCB;
//    m_memSetCB = ECMemSetCB;
//};

MmlibEncUtilClientSettings::MmlibEncUtilClientSettings(MmlibEncRuntimeSettings* pRuntimeSettings)
    : m_mmlibEncDebugInput{}
{
    m_allocator = *pRuntimeSettings->pAllocator;    // take a copy of the allocator, so caller don't need to provide storage.
    m_pLogger = pRuntimeSettings->pLogger;
    m_debugPrintFunc = nullptr;
    m_debugPrintInput = static_cast<void*>(&m_mmlibEncDebugInput);
    //m_memCpyCB        = pRuntimeSettings->m_memCpyCB;
    //m_memoryAllocCB   = pRuntimeSettings->m_memoryAllocCB;
    //m_memFreeCB       = pRuntimeSettings->m_memFreeCB;
    //m_debugPrintCB    = pRuntimeSettings->m_debugPrintCB;
    //m_querySettingCB  = pRuntimeSettings->m_querySettingCB;
    //m_memSetCB        = pRuntimeSettings->m_memSetCB;
    //if (m_debugPrintExCB != nullptr)
    //{
    //    m_debugPrintFunc = reinterpret_cast<DBGPRINT>(m_debugPrintExCB);
    //    m_debugPrintInput = static_cast<void*>(&m_ecDebugInputEx);
    //}
    //else
    //{
    //    m_debugPrintFunc = reinterpret_cast<DBGPRINT>(m_debugPrintCB);
    //    m_debugPrintInput = static_cast<void*>(&m_ecDebugInput);
    //}
    //m_querySettingsParam = static_cast<void*>(&m_ecQuerySettingsParam);
}

MmlibEncUtilClientSettings::~MmlibEncUtilClientSettings()
{
}

void* MmlibEncUtilClientSettings::Alloc(_size_t size)
{
    void* pMem = nullptr;
    if (m_allocator.pfn_mmlib_zalloc != nullptr && m_allocator.alloc_ctx != nullptr)
    {
        pMem = m_allocator.pfn_mmlib_zalloc(m_allocator.alloc_ctx, size);
    }
    return pMem;
}

void MmlibEncUtilClientSettings::Dealloc(void* pMem)
{
    if (m_allocator.pfn_mmlib_free != nullptr && m_allocator.alloc_ctx != nullptr)
    {
        m_allocator.pfn_mmlib_free(m_allocator.alloc_ctx, pMem);
    }
}

void MmlibEncUtilClientSettings::MemoryCpy(void* dst, const void* src, _size_t size)
{
    memcpy(dst, src, size);
}

void MmlibEncUtilClientSettings::MemorySet(void* pMemory, int32 value, _size_t size)
{
    memset(pMemory, value, size);
}

void MmlibEncUtilClientSettings::FormatDebugInput(const wchar_t* filepath, uint32 line, DbgLogLevel level, const wchar_t* format)
{
    m_mmlibEncDebugInput.filepath = (filepath);
    m_mmlibEncDebugInput.line = line;
    m_mmlibEncDebugInput.format = format;
    m_mmlibEncDebugInput.isAssert = false;

    //if (m_debugPrintExCB != nullptr)
    //{
    //    m_mmlibEncDebugInputEx.filepath = filepath;
    //    m_mmlibEncDebugInputEx.line = line;
    //    m_mmlibEncDebugInputEx.format = format;
    //    m_mmlibEncDebugInputEx.level = ConvertLogLevel(level);
    //}
    //else if(level <= m_currentLogLevel)
    //{
    //    m_mmlibEncDebugInput.filepath = (filepath);
    //    m_mmlibEncDebugInput.line = line;
    //    m_mmlibEncDebugInput.format = format;
    //    m_mmlibEncDebugInput.isAssert = false;
    //}

}

MmlibEnc_DbgLogLevel MmlibEncUtilClientSettings::ConvertLogLevel(DbgLogLevel level)
{
    MmlibEnc_DbgLogLevel mmlibEnc_level = MmlibEnc_DbgLogLevel_Assert;
    switch (level)
    {
    case DbgLogLevel_Assert:
        mmlibEnc_level = MmlibEnc_DbgLogLevel_Assert;
        break;
    case DbgLogLevel_Error:
        mmlibEnc_level = MmlibEnc_DbgLogLevel_Error;
        break;
    case DbgLogLevel_Warning:
        mmlibEnc_level = MmlibEnc_DbgLogLevel_Warning;
        break;
    case DbgLogLevel_Info:
        mmlibEnc_level = MmlibEnc_DbgLogLevel_Info;
        break;
    case DbgLogLevel_Detailed:
        mmlibEnc_level = MmlibEnc_DbgLogLevel_Detailed;
        break;
    default:
        break;
    }
    return mmlibEnc_level;
};

// TODO clean up
mmlib_patch_mode ConvertPatchMode(const PatchMode patchMode)
{
    mmlib_patch_mode mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_ADDRESS_HI;
    switch (patchMode)
    {
    case PatchMode::BaseAddressHi:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_ADDRESS_HI;
        break;
    case PatchMode::BaseAddressLo:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_ADDRESS_LO;
        break;
    case PatchMode::LumaAddressHi:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_LUMA_ADDRESS_HI;
        break;
    case PatchMode::LumaAddressLo:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_LUMA_ADDRESS_LO;
        break;
    case PatchMode::ChromaAddressHi:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_ADDRESS_HI;
        break;
    case PatchMode::ChromaAddressLo:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_ADDRESS_LO;
        break;
    case PatchMode::ChromaVAddressHi:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_HI;
        break;
    case PatchMode::ChromaVAddressLo:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_LO;
        break;
    case PatchMode::BasePitch:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_PITCH;
        break;
    case PatchMode::LumaPitch:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_LUMA_PITCH;
        break;
    case PatchMode::ChromaPitch:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_PITCH;
        break;
    case PatchMode::SwizzleMode:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_SWIZZLE_MODE;
        break;
    case PatchMode::ChromaOffset:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_CHROMA_OFFSET;
        break;
    case PatchMode::BasePitchInDwords:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_PITCH_IN_DWORDS;
        break;
    case PatchMode::BaseIs8Bpp:
        mmlibPatchMode = mmlib_patch_mode::MMLIB_PATCH_MODE_BASE_IS_8BPP;
        break;
    default:
        break;
    }
    return mmlibPatchMode;
}

/**************************************************************************************************************
*   processResourceInfo
*   @brief
*       Extract the needed buffers for patching from the resource object.
***************************************************************************************************************/
mmlib_status processResourceInfo(
    mmlib_cmd_patch_info* pCmdPatches,                // (in,out) command patches
    uint32                numCmdPatches)              // (in) number of command patches
{
    mmlib_status result = MMLIB_STATUS_FAIL;

    for (uint32 i = 0; i < numCmdPatches; i++)
    {
        // Retrieve actual resource handle from resource info
        mmlib_resource* pResourceInfo = static_cast<mmlib_resource*>(pCmdPatches[i].resource_obj);
        if (pResourceInfo->resource_type == MMLIB_ENC_VIDEO_RESOURCE_TYPE_IMAGE)
        {
            pCmdPatches[i].array_slice = static_cast<uint8>(pResourceInfo->subresource_index);
            pCmdPatches[i].resource_obj = pResourceInfo->handle;
            result = MMLIB_STATUS_OK;
        }
        else if (pResourceInfo->resource_type == MMLIB_ENC_VIDEO_RESOURCE_TYPE_BUFFER)
        {
            pCmdPatches[i].data_offset += static_cast<uint32>(pResourceInfo->offset);
            pCmdPatches[i].resource_obj = pResourceInfo->handle;
            result = MMLIB_STATUS_OK;
        }
    }

    return result;
}

/**************************************************************************************************************
*   patchCommandBuffer
*   @brief
*       Patch command buffer.
***************************************************************************************************************/
mmlib_status patchCommandBuffer(
    mmlib_cmd_patch_info* patchList,
    uint32                  numPatches,
    uint32* pCmdBuf)
{

    if ((nullptr == pCmdBuf) || (nullptr == patchList))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }

    processResourceInfo(patchList, numPatches);

    mmlib_status ret = MMLIB_STATUS_OK;
    for (uint32 i = 0; i < numPatches; i++)
    {
        uint64 value = 0;

        switch (patchList[i].patch_mode)
        {
        case MMLIB_PATCH_MODE_BASE_ADDRESS_HI:
        {
            mmlib_buffer* bufInfo = static_cast<mmlib_buffer*>(patchList[i].resource_obj);
            value = static_cast<uint64>((bufInfo->gpu_address.addr + patchList[i].data_offset) >> 32);
            break;
        }
        case MMLIB_PATCH_MODE_BASE_ADDRESS_LO:
        {
            mmlib_buffer* bufInfo = static_cast<mmlib_buffer*>(patchList[i].resource_obj);
            value = static_cast<uint64>((bufInfo->gpu_address.addr + patchList[i].data_offset) & 0xFFFFFFFF);
            break;
        }
        case MMLIB_PATCH_MODE_LUMA_ADDRESS_HI:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[0].plane_address.address.addr + patchList[i].data_offset) >> 32);
            break;
        }
        case MMLIB_PATCH_MODE_LUMA_ADDRESS_LO:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[0].plane_address.address.addr + patchList[i].data_offset) & 0xFFFFFFFF);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_ADDRESS_HI:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[1].plane_address.address.addr + patchList[i].data_offset) >> 32);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_ADDRESS_LO:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[1].plane_address.address.addr + patchList[i].data_offset) & 0xFFFFFFFF);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_HI:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[2].plane_address.address.addr + patchList[i].data_offset) >> 32);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_V_ADDRESS_LO:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[2].plane_address.address.addr + patchList[i].data_offset) & 0xFFFFFFFF);
            break;
        }
        case MMLIB_PATCH_MODE_BASE_PITCH:
        case MMLIB_PATCH_MODE_LUMA_PITCH:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[0].pitch);
            break;
        }
        case MMLIB_PATCH_MODE_BASE_PITCH_IN_DWORDS:
        {
            // The consumer walks the texture linearly in whole DWORDs.
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            const uint64 pitchInBytes = static_cast<uint64>(surfaceInfo->plane[0].pitch) * MmlibGetSinglePlanePixelSize(surfaceInfo->format);
            if ((surfaceInfo->plane[0].swizzle_mode != MMLIB_PLANE_SWIZZLE_MODE_LINEAR) ||
                (pitchInBytes == 0) ||
                ((pitchInBytes % sizeof(uint32)) != 0) ||
                ((pitchInBytes / sizeof(uint32)) > ENC__QP_MAP_MAX_PITCH_DWORDS))
            {
                return MMLIB_STATUS_INVALID_PARAM;
            }
            value = pitchInBytes / sizeof(uint32);
            break;
        }
        case MMLIB_PATCH_MODE_BASE_IS_8BPP:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            const uint32 pixelSize = MmlibGetSinglePlanePixelSize(surfaceInfo->format);
            if (pixelSize == 0)
            {
                return MMLIB_STATUS_INVALID_PARAM;
            }
            value = (pixelSize == 1) ? 1 : 0;
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_PITCH:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[1].pitch);
            break;
        }
        case MMLIB_PATCH_MODE_SWIZZLE_MODE:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = surfaceInfo->plane[0].swizzle_mode;
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_OFFSET:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = static_cast<uint64>((surfaceInfo->plane[1].plane_address.address.addr -
                surfaceInfo->plane[0].plane_address.address.addr + patchList[i].data_offset) >> 32);
            break;
        }
        case MMLIB_PATCH_MODE_LUMA_ALIGNED_HEIGHT:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[0].height);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_ALIGNED_HEIGHT:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[1].height);
            break;
        }
        case MMLIB_PATCH_MODE_LUMA_ALIGNED_SIZE:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[0].size);
            break;
        }
        case MMLIB_PATCH_MODE_CHROMA_ALIGNED_SIZE:
        {
            mmlib_surface_info* surfaceInfo = static_cast<mmlib_surface_info*>(patchList[i].resource_obj);
            value = (surfaceInfo->plane[1].size);
            break;
        }
        default:
            return MMLIB_STATUS_INVALID_PARAM;
        }


        uint8* pCmdPtr = reinterpret_cast<uint8*>(pCmdBuf) + patchList[i].cmd_buffer_offset;
        if ((patchList[i].data_size % 8) == 0)
        {
            uint64* pCmd = reinterpret_cast<uint64*>(pCmdPtr);
            for (uint32 j = 0; j < patchList[i].data_size / 8; j++)
            {
                pCmd[j] = value;
            }
        }
        else if ((patchList[i].data_size % 4) == 0)
        {
            uint32* pCmd = reinterpret_cast<uint32*>(pCmdPtr);
            for (uint32 j = 0; j < patchList[i].data_size / 4; j++)
            {
                pCmd[j] = static_cast<uint32>(value);
            }
        }
        else if ((patchList[i].data_size % 2) == 0)
        {
            uint16* pCmd = reinterpret_cast<uint16*>(pCmdPtr);
            for (uint32 j = 0; j < patchList[i].data_size / 2; j++)
            {
                pCmd[j] = static_cast<uint16>(value);
            }
        }
        else
        {
            uint8* pCmd = reinterpret_cast<uint8*>(pCmdPtr);
            for (uint32 j = 0; j < patchList[i].data_size; j++)
            {
                pCmd[j] = static_cast<uint8>(value);
            }
        }
    }

    return ret;
}

} // End of namespace MMLibNVE
