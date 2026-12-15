/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  enccommandbuilder.h
* @brief header file for EncCommandBuilder independent of codecs.
***************************************************************************************************
*/
#pragma once

#define GET_PATCH_INFO(packageStruct,packageVariable)  ((uint32*)(&packageStruct->packageVariable)), \
                                                        (sizeof(packageStruct->packageVariable))

namespace MMLibNVE
{

class EncCommandBuilder : public BaseClass
{
public:
    struct PatchInfo
    {
        PatchMode       patchMode;
        uint32*         pPatchLocation;
        uint32          patchSize;
    };

    /// default constructor
    EncCommandBuilder(EncUtilClientSettings* pClientSettings, uint32 maxCommandSizeInDwords, uint32 maxNumCommandPatchEntries);

    /// destructor
    virtual ~EncCommandBuilder();

    /// Reset the command buffer and command patch buffer
    virtual void ResetBuffers(void* pCmdBuf, mmlib_cmd_patch_info* pCmdPatchBuf);

    /// Get valid command buffer size in BYTEs***Package sizes are in BYTEs!!!
    uint32  GetCommandDataSize() const { return m_cmdDataSizeInDwords * sizeof(uint32); }

    /// Get number of command patches
    uint32 GetNumCommandPatches() const { return m_resourceCount; }

    /// Build resolve encoder metadata command
    mmlib_status BuildResolveEncoderMetadataCommand(const mmlib_enc_build_resolve_encoder_metadata_command_input* pInput, mmlib_enc_build_resolve_encoder_metadata_command_output* pOutput);

    // Build copy error code command
    mmlib_status BuildCopyErrorCodeCommand(const mmlib_enc_build_copy_error_code_command_input* pInput, mmlib_enc_build_copy_error_code_command_output* pOutput);

protected:
    // Package header
    static constexpr uint32 PackageHeaderSizeInDwords = 2;

    /// Add Header to command buffer and gets pointer to add package data
    mmlib_status PackingRoutine(uint32 packageType, uint32 sizeOfPackageStructure = 0, mmlib_handle* ppPackageStructure = nullptr);

    /// Get the address according to the offset to the start of the IB buffer
    void* OffsetToAddress(uint32 offset) { return reinterpret_cast<uint8*>(m_commandBuffer) + offset; }

    /// Convert PatchMode to mmlib_patch_mode
    mmlib_patch_mode ConvertPatchMode(PatchMode mode);

    /// Add command to CommandPatchlist
    mmlib_status CopyToCommandPatchList(mmlib_handle resourceObj, uint32 numPatches, PatchInfo* pPatchInfoList, uint32 dataOffset = 0);

private:

    /// Get space in command buffer to add encode cmds
    uint32* GetCmdSpace(uint32 sizeInDwords);

    uint32                  m_maxCommandSizeInDwords;
    uint32                  m_maxNumCommandPatchEntries;
    uint32                  m_resourceCount;
    uint32*                 m_commandBuffer;
    uint32                  m_cmdDataSizeInDwords;
    mmlib_cmd_patch_info*   m_commandPatchBuffer;

    DISALLOW_COPY_AND_ASSIGN(EncCommandBuilder);
};

} // End of namespace MMLibNVE
