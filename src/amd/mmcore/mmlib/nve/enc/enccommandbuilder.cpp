/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enccommandbuilder.cpp
* @brief Contains the implementation for EncCommandBuilder class and related helper classes.
***************************************************************************************************
*/

#include "nve/nve_enc_fw_if_d3d.h"
#include "encutility.h"
#include "enccommandbuilder.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncCommandBuilder::EncCommandBuilder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncCommandBuilder::EncCommandBuilder(
    EncUtilClientSettings*       pClientSettings,
    uint32                       maxCommandSizeInDwords,
    uint32                       maxNumCommandPatchEntries
)
    :
    BaseClass(pClientSettings),
    m_maxCommandSizeInDwords(maxCommandSizeInDwords),
    m_maxNumCommandPatchEntries(maxNumCommandPatchEntries),
    m_resourceCount(0),
    m_commandBuffer(nullptr),
    m_cmdDataSizeInDwords(0),
    m_commandPatchBuffer(nullptr)
    //m_pEngineInfoPackage(nullptr)
{
}


/**
***************************************************************************************************
*   EncCommandBuilder::~EncCommandBuilder
*
*   @brief
*       Destrutor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncCommandBuilder::~EncCommandBuilder()
{

}

/**
***************************************************************************************************
*   EncCommandBuilder::ResetBuffers
*
*   @brief
*       reset command buffer and command patch buffer
*
*   @return
*       none
*
***************************************************************************************************
*/
void EncCommandBuilder::ResetBuffers(void* pCmdBuf, CmdPatchEntry* pCmdPatchBuf)
{
    ASSERT_MESSAGE((pCmdBuf != nullptr) || (pCmdPatchBuf != nullptr), L"nullptr detected");

    // reset the size
    m_cmdDataSizeInDwords = 0;
    m_resourceCount = 0;

    // reset engine info package
    //m_pEngineInfoPackage = nullptr;

    // reset cmd buffer
    m_commandBuffer = static_cast<uint32*>(pCmdBuf);
    if (m_commandBuffer != nullptr)
    {
        MemSet(m_commandBuffer, 0, sizeof(uint32) * m_maxCommandSizeInDwords);
    }

    // reset cmd patch buffer
    m_commandPatchBuffer = pCmdPatchBuf;
    if (m_commandPatchBuffer != nullptr)
    {
        MemSet(m_commandPatchBuffer, 0, sizeof(CmdPatchEntry) * m_maxNumCommandPatchEntries);
    }
}

/**
***************************************************************************************************
*   EncCommandBuilder::GetCmdSpace
*
*   @brief
*      Gets the ptr in the command buffer to write package cmd if space is available
*
*   @return
*       uint32*
*
***************************************************************************************************
*/
uint32* EncCommandBuilder::GetCmdSpace(uint32 sizeInDwords)
{
    if ((sizeInDwords + m_cmdDataSizeInDwords) > m_maxCommandSizeInDwords)
    {
        ASSERT_MESSAGE(false, L"insufficient cmdbuffer space\n");
        return nullptr;
    }

    uint32* const pSpace = (m_commandBuffer + m_cmdDataSizeInDwords);
    m_cmdDataSizeInDwords += sizeInDwords;

    return pSpace;
}

/**
***************************************************************************************************
*   EncCommandBuilder::PackingRoutine
*
*   @brief
*       Routine of IB packaging
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncCommandBuilder::PackingRoutine(
    uint32          packageType,                    ///< [in] package type
    uint32          sizeOfPackageStructure,         ///< [in] size of package structure in BYTEs
    mmlib_handle*   ppPackageStructure              ///< [out] pointer to receive pointer to package structure
)
{
    mmlib_status status = MMLIB_STATUS_OUT_OF_MEM;

    // TODO assert required for argument validation
    uint32 packageSizeInDwords = sizeOfPackageStructure / sizeof(uint32) + PackageHeaderSizeInDwords;
    uint32* pCmdBufPtr = GetCmdSpace(packageSizeInDwords);

    if (pCmdBufPtr != nullptr)
    {
        *pCmdBufPtr++ = packageSizeInDwords * sizeof(uint32);
        *pCmdBufPtr++ = packageType;
        if (ppPackageStructure != nullptr)
        {
            *ppPackageStructure = pCmdBufPtr;
        }
        status = MMLIB_STATUS_OK;
    }
    return status;
}

/**
***************************************************************************************************
*   EncCommandBuilder::CopyToCommandPatchList
*
*   @brief
*       Routine of copy Resource/patch info to Command Patch list
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncCommandBuilder::CopyToCommandPatchList(
    mmlib_handle    resourceObj,
    uint32          numPatches,
    PatchInfo*      pPatchInfoList,
    uint32          dataOffset
)
{
    mmlib_status status = MMLIB_STATUS_OUT_OF_MEM;

    const uint32 requiredSize = sizeof(CmdPatchEntry) * (m_resourceCount + numPatches);
    if (requiredSize > m_maxNumCommandPatchEntries * sizeof(CmdPatchEntry))
    {
        ASSERT_MESSAGE(false, L"Too many command patch entries!");
    }
    else
    {
        CmdPatchEntry* pCmdPatchInfo = m_commandPatchBuffer + m_resourceCount;
        for (uint32 i = 0; i < numPatches; i++)
        {
            pCmdPatchInfo->cmd_buffer_offset = (pPatchInfoList->pPatchLocation - m_commandBuffer) * static_cast<uint32>(sizeof(uint32));
            pCmdPatchInfo->data_size = pPatchInfoList->patchSize;
            pCmdPatchInfo->patch_mode = pPatchInfoList->patchMode;
            pCmdPatchInfo->resource_obj = resourceObj;
            pCmdPatchInfo->data_offset = dataOffset;
            pPatchInfoList++;
            pCmdPatchInfo++;
            m_resourceCount++;
        }
        status = MMLIB_STATUS_OK;
    }

    return status;
}

/**
***************************************************************************************************
*   EncCommandBuilder::BuildResolveEncoderMetadataCommand
*
*   @brief
*       Build resolve encoder metadata command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncCommandBuilder::BuildResolveEncoderMetadataCommand(
    const mmlib_enc_build_resolve_encoder_metadata_command_input* pInput,
    mmlib_enc_build_resolve_encoder_metadata_command_output*      pOutput)
{
    ASSERT_MESSAGE(pOutput->p_cmd_buffer != nullptr, L"EncCommandBuilder::BuildResolveEncoderMetadataCommand(): pOutput->p_cmd_buffer is nullptr. ");
    CmdPatchEntry patchInfoList[MaxNumCommonCommandPatchEntries]{};
    ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    enc_d3d12_resolve_output_metadata_t* pD3d12ResolveOutputMetadataPackage = nullptr;
    mmlib_status status = PackingRoutine(IB_OP__D3D12_RESOLVE_OUTPUT_METADATA, sizeof(enc_d3d12_resolve_output_metadata_t), reinterpret_cast<void**>(&pD3d12ResolveOutputMetadataPackage));
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncCommandBuilder::BuildResolveEncoderMetadataCommand(): Failed to add resolve output metadata IB package.");
        return status;
    }
    pD3d12ResolveOutputMetadataPackage->output_format_version = pInput->resolved_layout_format_version;

    PatchInfo patchInfoListEntries[] =
    {
        { PatchMode::BaseAddressHi, GET_PATCH_INFO(pD3d12ResolveOutputMetadataPackage, feedback_buffer_address_hi) },
        { PatchMode::BaseAddressLo, GET_PATCH_INFO(pD3d12ResolveOutputMetadataPackage, feedback_buffer_address_lo) }
    };
    status = CopyToCommandPatchList(pInput->hardware_layout_buffer, sizeof(patchInfoListEntries) / sizeof(PatchInfo), patchInfoListEntries, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncCommandBuilder::BuildResolveEncoderMetadataCommand(): Failed to copy command patch list of feedback buffer");
        return status;
    }

    patchInfoListEntries[0] = { PatchMode::BaseAddressHi, GET_PATCH_INFO(pD3d12ResolveOutputMetadataPackage, metadata_buffer_address_hi) };
    patchInfoListEntries[1] = { PatchMode::BaseAddressLo, GET_PATCH_INFO(pD3d12ResolveOutputMetadataPackage, metadata_buffer_address_lo) };
    status = CopyToCommandPatchList(pInput->resolved_layout_buffer, sizeof(patchInfoListEntries) / sizeof(PatchInfo), patchInfoListEntries, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncCommandBuilder::BuildResolveEncoderMetadataCommand(): Failed to copy command patch list of metadata buffer");
        return status;
    }

    pOutput->cmd_data_size = GetCommandDataSize();
    uint32 numPatches = GetNumCommandPatches();
    if (numPatches > 0)
    {
        status = patchCommandBuffer(patchInfoList, numPatches, static_cast<uint32*>(pOutput->p_cmd_buffer));
    }

    return status;
}

/**
***************************************************************************************************
*   EncCommandBuilder::BuildCopyErrorCodeCommand
*
*   @brief
*       Build copy error code command
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncCommandBuilder::BuildCopyErrorCodeCommand(
    const mmlib_enc_build_copy_error_code_command_input* pInput,
    mmlib_enc_build_copy_error_code_command_output*      pOutput)
{
    ASSERT_MESSAGE(pOutput->p_cmd_buffer != nullptr, L"EncCommandBuilder::BuildCopyErrorCodeCommand(): pOutput->p_cmd_buffer is nullptr. ");
    CmdPatchEntry patchInfoList[MaxNumCommonCommandPatchEntries]{};
    ResetBuffers(pOutput->p_cmd_buffer, patchInfoList);

    enc_d3d12_copy_error_code_t* pD3d12CopyErrorCodePackage = nullptr;
    mmlib_status status = PackingRoutine(IB_OP__D3D12_COPY_ERROR_CODE, sizeof(enc_d3d12_copy_error_code_t), reinterpret_cast<void**>(&pD3d12CopyErrorCodePackage));
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncCommandBuilder::BuildCopyErrorCodeCommand(): Failed to add copy error code IB package.");
        return status;
    }

    pD3d12CopyErrorCodePackage->error_code = pInput->error_code;

    PatchInfo patchInfoListEntries[] =
    {
        { PatchMode::BaseAddressHi, GET_PATCH_INFO(pD3d12CopyErrorCodePackage, feedback_buffer_address_hi) },
        { PatchMode::BaseAddressLo, GET_PATCH_INFO(pD3d12CopyErrorCodePackage, feedback_buffer_address_lo) }
    };
    status = CopyToCommandPatchList(pInput->hardware_layout_buffer, sizeof(patchInfoListEntries) / sizeof(PatchInfo), patchInfoListEntries, 0);
    if (status != MMLIB_STATUS_OK)
    {
        ASSERT_MESSAGE(false, L"EncCommandBuilder::BuildCopyErrorCodeCommand(): Failed to copy command patch list of feedback buffer");
        return status;
    }

    pOutput->cmd_data_size = GetCommandDataSize();
    uint32 numPatches = GetNumCommandPatches();
    if (numPatches > 0)
    {
        status = patchCommandBuffer(patchInfoList, numPatches, static_cast<uint32*>(pOutput->p_cmd_buffer));
    }

    return status;
}
