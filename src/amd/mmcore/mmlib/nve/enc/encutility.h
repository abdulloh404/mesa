/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef _ENCUTILITY_NVE_H
#define _ENCUTILITY_NVE_H

#ifdef __linux__
#define _CDECL
#elif _WIN32
#define _CDECL __cdecl
#endif
#define TO_UNICODE(s) TO_UNICODE_(s)
#define TO_UNICODE_(s) L ## s
#include "enccommondefines.h"
#include "mmlib.h"
#include <cstddef>

#ifdef _WIN32
void* _CDECL operator new(_size_t size, MMLibNVE::EncUtilClientSettings*) noexcept;
#else
void* _CDECL operator new(size_t size, MMLibNVE::EncUtilClientSettings*) noexcept;
#endif
void  _CDECL operator delete(void* ptr, MMLibNVE::EncUtilClientSettings*) noexcept;


#define GLOBAL_MEM_ALLOC(_size,_allocator) _allocator->Alloc(_size)

#define GLOBAL_NEW(_className,_allocator) new (_allocator) _className

#define GLOBAL_MEM_DEALLOC(pMem,_allocator) { _allocator->Dealloc(pMem); pMem=nullptr;}

#define GLOBAL_DELETE(_className,_ptr, _allocator)  \
{                                                   \
    if (_ptr != nullptr)                            \
    {                                               \
        _ptr->~_className();                        \
    }                                               \
    _allocator->Dealloc(_ptr);                      \
    _ptr = nullptr;                                 \
}

#ifdef DEBUG
#define GLOBAL_LOG_MESSAGE(pClientSettings,level,format, ...) \
{ \
    if(pClientSettings)\
    {\
        pClientSettings->FormatDebugInput(TO_UNICODE(__FILE__), __LINE__, level, format);\
        DBGPRINT m_debugPrintFunc = pClientSettings->GetDbgPrintCB();\
        void* m_debugPrintInput = pClientSettings->GetDbgPrintInput();\
        if(m_debugPrintFunc)\
        {\
            m_debugPrintFunc(m_debugPrintInput,##__VA_ARGS__);\
        }\
    }\
}
#else // for release build we should only restrict non critical message to go through
#define GLOBAL_LOG_MESSAGE(pClientSettings,level,format, ...)\
{ \
    if(pClientSettings)\
    {\
        if(level <= DbgLogLevel::DbgLogLevel_Error)\
        {\
            pClientSettings->FormatDebugInput(TO_UNICODE(__FILE__), __LINE__, level, format);\
            DBGPRINT m_debugPrintFunc = pClientSettings->GetDbgPrintCB();\
            void* m_debugPrintInput = pClientSettings->GetDbgPrintInput();\
            if(m_debugPrintFunc)\
            {\
                m_debugPrintFunc(m_debugPrintInput,##__VA_ARGS__);\
            }\
        }\
    }\
}
#endif // DEBUG


#define GLOBAL_ASSERT_MESSAGE(pClientSettings,_assert_, format, ...) \
{ \
    if (!(_assert_)) /* when _assert_ flag is false means assertion happened */ \
    { \
        GLOBAL_LOG_MESSAGE(pClientSettings,DbgLogLevel_Assert, format, ##__VA_ARGS__); \
    } \
}

#define MemCpy(dst, src, size) m_pClientSettings->MemoryCpy(dst, src, size)

#define MemSet(pMemory,value, size)  m_pClientSettings->MemorySet(pMemory, value, size)

#define LOG_MESSAGE(level, format, ...) GLOBAL_LOG_MESSAGE(m_pClientSettings,level,format,##__VA_ARGS__)



#define ASSERT_MESSAGE(_assert_, format, ...) GLOBAL_ASSERT_MESSAGE(m_pClientSettings,_assert_,format,##__VA_ARGS__)

#define MEM_ALLOC(_size) GLOBAL_MEM_ALLOC(_size,m_pClientSettings)

#define NEW(_className) GLOBAL_NEW(_className,m_pClientSettings)

#define MEM_DEALLOC(pMem) GLOBAL_MEM_DEALLOC(pMem,m_pClientSettings)

#define DELETE(_className,_ptr)  GLOBAL_DELETE(_className,_ptr,m_pClientSettings)

#define MMLIB_ENC_NOT_IMPLEMENTED() ASSERT_MESSAGE(false,L"Not Implemented", L"");

/// Include in the private section of a class declaration in order to disallow use of the copy constructor and
/// assignment operator for that class.
#define DISALLOW_COPY_AND_ASSIGN(_typename) \
    _typename(const _typename&);                \
    _typename& operator =(const _typename&);

#ifndef GET_LO_32BITS
#define GET_LO_32BITS(x)  ((uint32)((x) & 0xFFFFFFFF))
#endif

#ifndef GET_HI_32BITS
#define GET_HI_32BITS(x)  ((uint32)(((x) >> 32) & 0xFFFFFFFF))
#endif

namespace MMLibNVE
{

/// Determines if a value is a power of two.
constexpr bool IsPowerOfTwo(
    uint64 value)  ///< Value to check.
{
    return (value == 0) ? false : ((value & (value - 1)) == 0);
};

constexpr uint32 AlignUp(
    uint32 value,
    uint32 alignment)
{
    return (value + (alignment - 1)) & ~(alignment - 1);
}


void EncSetLogLevel(DbgLogLevel level);

// This function calculates log2 of a power of 2 value
uint32 EncCalculateLog2(uint32 input);
uint32 EncGetMaxBits(uint32 number);
// This function calculates Ceil(log2(input))
inline uint32 CalculateCeilLog2(uint32 input) { uint32 i = 0; while ((0x1ul << i) < input) i++; return i; }
inline uint32 tile_log2(uint32 blk_size, uint32 target) { uint32 k; for (k = 0; (blk_size << k) < target; k++) {} return k; }
inline int32 Max(int32 input1, int32 input2) { return (input1 > input2 ? input1 : input2); }
inline int32 Min(int32 input1, int32 input2) { return (input1 < input2 ? input1 : input2); }

/// Rounds the specified uint 'value' up to the nearest value meeting the specified 'alignment'.  Only power of 2
/// alignments are supported by this function.
///
/// @returns Aligned value.
template <typename T>
constexpr T Pow2Align(
    T      value,      ///< Value to align.
    uint64 alignment)  ///< Desired alignment (must be a power of 2).
{
    return ((value + static_cast<T>(alignment) - 1) & ~(static_cast<T>(alignment) - 1));
}

// Adapter function to convert a client allocation function to the signature required by mmlib_allocator.
// mmlib_allocator expects (void* ctx, _size_t size), but client provides memAllocCB(size_t size).
template<typename T>
void* mmlib_api_entry AdapterMemAllocT(void* ctx, size_t size)
{
    auto* clientSettings = static_cast<const T*>(ctx);
    if (clientSettings && clientSettings->memAllocCB)
        return clientSettings->memAllocCB(size);
    return nullptr;
}

/// Returns the rate control entry configured for a temporal layer, or nullptr.
template <typename T>
const T* FindTemporalLayerParam(
    T* const* ppParams,         ///< Array of pointers to layer or picture parameters (may be nullptr).
    uint32    numParams,        ///< Number of entries in ppParams.
    uint32    temporalLayer)    ///< Temporal layer to look for.
{
    const T* pParam = nullptr;
    for (uint32 entry = 0; (ppParams != nullptr) && (entry < numParams); entry++)
    {
        if ((ppParams[entry] != nullptr) && (ppParams[entry]->temporal_layer_index == temporalLayer))
        {
            pParam = ppParams[entry];
        }
    }
    return pParam;
}

// Adapter function to convert a client free function to the signature required by mmlib_allocator.
// mmlib_allocator expects (void* ctx, void* ptr), but client provides memFreeCB(void* ptr).
template<typename T>
uint32 mmlib_api_entry AdapterMemFreeT(void* ctx, void* ptr)
{
    auto* clientSettings = static_cast<const T*>(ctx);
    if (clientSettings && clientSettings->memFreeCB)
        clientSettings->memFreeCB(ptr);
    return 0;
}

typedef enum _MmlibEnc_DbgLogLevel
{
    MmlibEnc_DbgLogLevel_Assert = 1,
    MmlibEnc_DbgLogLevel_Error = 2,
    MmlibEnc_DbgLogLevel_Warning = 3,
    MmlibEnc_DbgLogLevel_Info = 4,
    MmlibEnc_DbgLogLevel_Detailed = 5
} MmlibEnc_DbgLogLevel;

// DbgPrintInput
typedef struct
{
    const wchar_t* filepath;
    unsigned line;
    bool isAssert;
    const wchar_t* format;
} MmlibEnc_InputDbgPrintInput;

// DbgPrintExInput
typedef struct
{
    const wchar_t*          filepath;
    unsigned                line;
    MmlibEnc_DbgLogLevel    level;
    const wchar_t*          format;
} MmlibEnc_InputDbgPrintExInput;

struct MmlibEncRuntimeSettings
{
    const mmlib_allocator* pAllocator = nullptr;
    const mmlib_logger* pLogger = nullptr;
};

class MmlibEncUtilClientSettings : public EncUtilClientSettings
{
public:

    MmlibEncUtilClientSettings(MmlibEncRuntimeSettings* pRuntimeSettings);

    ~MmlibEncUtilClientSettings();

    void* Alloc(_size_t size);

    void Dealloc(void* pMem);

    void MemoryCpy(void* dst, const void* src, _size_t size);

    void MemorySet(void* pMemory, int32 value, _size_t size);

    void FormatDebugInput(const wchar_t* filepath, uint32 line_, DbgLogLevel level_, const wchar_t* format);

    const mmlib_allocator& GetAllocator() const { return m_allocator; }

protected:
    mmlib_allocator m_allocator;
    const mmlib_logger* m_pLogger;

    MmlibEnc_InputDbgPrintInput m_mmlibEncDebugInput;
    MmlibEnc_DbgLogLevel ConvertLogLevel(DbgLogLevel level);
};

EncUtilClientSettings* CreateClientSettings(MmlibEncRuntimeSettings* pCBs);
void DestroyClientSettings(EncUtilClientSettings* pClientSettings);

// TODO clean up
mmlib_patch_mode ConvertPatchMode(const PatchMode patchMode);

// Command buffer patching utilities
mmlib_status processResourceInfo(mmlib_cmd_patch_info* pCmdPatches, uint32 numCmdPatches);
mmlib_status patchCommandBuffer(mmlib_cmd_patch_info* patchList, uint32 numPatches, uint32* pCmdBuf);

typedef void* (mmlib_api_entry* ENCMEMALLOC)(size_t size);
typedef void (mmlib_api_entry* ENCMEMFREE)(void* pMemory);
typedef void (mmlib_api_entry* ENCMEMCPY)(void* pDst, const void* pSrc, size_t size);
typedef void (mmlib_api_entry* ENCMEMSET)(void* pMemory, int value, size_t size);

typedef void (mmlib_api_entry* ENCDBGPRINT)(MmlibEnc_InputDbgPrintInput* pInput, ...);
typedef void (mmlib_api_entry* ENCDBGPRINTEX)(MmlibEnc_InputDbgPrintExInput* pInput, ...);
typedef mmlib_status(mmlib_api_entry* ENCQUERYSETTING)(/*const EC_QuerySettingParam* pInput*/);

} // End of namespace MMLibNVE

#endif // _ENCUTILITY_NVE_H
