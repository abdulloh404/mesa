/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encentropyencoder.cpp
* @brief Contains the implementation for EncEntropyEncoder class and related helper classes.
***************************************************************************************************
*/

#include "encutility.h"
#include "encentropyencoder.h"

using namespace MMLibNVE;

const uint32 EncEntropyDwordOutput::IndexToShifts[4] = {24, 16, 8, 0};

/**
***************************************************************************************************
*   EncEntropyDwordOutput::EncEntropyDwordOutput
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncEntropyDwordOutput::EncEntropyDwordOutput(
    EncUtilClientSettings* pClientSettings,
    uint32*                pOutputBuffer,      ///< [in] pointer to output buffer
    uint32                 outputBufferSize    ///< [in] buffer size
    )
    :
    EncEntropyOutput(pClientSettings),
    m_pOutputBuffer(pOutputBuffer),
    m_outputBufferSize(outputBufferSize),
    m_outputCount(0),
    m_byteIndex(0)
{
    Reset();
}


/**
***************************************************************************************************
*   EncEntropyDwordOutput::OutputOneByte
*
*   @brief
*       Output one byte
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyDwordOutput::OutputOneByte(
    uint8                                       byte                ///< [in] the byte to output
    )
{
    if(m_outputCount >= m_outputBufferSize)
    {
        ASSERT_MESSAGE(false, L"Insufficient header buffer size.\n");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    m_pOutputBuffer[m_outputCount] |= (static_cast<uint32>(byte) << IndexToShifts[m_byteIndex]);
    m_byteIndex++;
    if(m_byteIndex >= 4)
    {
        m_byteIndex = 0;
        m_outputCount++;
    }

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncEntropyDwordOutput::Flush
*
*   @brief
*       Flush pending data
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyDwordOutput::Flush()
{
    if(m_byteIndex > 0)
    {
        m_outputCount++;
        m_byteIndex = 0;
    }

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncEntropyDwordOutput::Reset
*
*   @brief
*       Reset
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncEntropyDwordOutput::Reset()
{
    m_outputCount = 0;
    m_byteIndex = 0;
    MemSet(m_pOutputBuffer, 0, m_outputBufferSize * sizeof(uint32));
}


/**
***************************************************************************************************
*   EncEntropyByteOutput::EncEntropyByteOutput
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncEntropyByteOutput::EncEntropyByteOutput(
    EncUtilClientSettings* pClientSettings,
    uint8*                 pOutputBuffer,      ///< [in] pointer to output buffer
    uint32                 outputBufferSize    ///< [in] buffer size
    )
    :
    EncEntropyOutput(pClientSettings),
    m_pOutputBuffer(pOutputBuffer),
    m_outputBufferSize(outputBufferSize),
    m_outputCount(0)
{
    Reset();
}

/**
***************************************************************************************************
*   EncEntropyByteOutput::OutputOneByte
*
*   @brief
*       Output one byte
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyByteOutput::OutputOneByte(
    uint8                                       byte                ///< [in] byte to output
    )
{
    if(m_outputCount >= m_outputBufferSize)
    {
        ASSERT_MESSAGE(false, L"Insufficient header buffer size.");
        return MMLIB_STATUS_INVALID_PARAM;
    }

    m_pOutputBuffer[m_outputCount] = byte;
    m_outputCount++;

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncEntropyByteOutput::Reset
*
*   @brief
*       Reset
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncEntropyByteOutput::Reset()
{
    m_outputCount = 0;
    MemSet(m_pOutputBuffer, 0, m_outputBufferSize);
}

mmlib_status EncEntropyByteOutput::CopyData(
    const uint8* pData,
    uint32       dataSize)
{
    if ((pData == nullptr) || (dataSize == 0) || ((dataSize + m_outputCount) >= m_outputBufferSize))
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }
    MemCpy(m_pOutputBuffer + m_outputCount, pData, dataSize);
    m_outputCount += dataSize;
    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncEntropyEncoder::EncEntropyEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncEntropyEncoder::EncEntropyEncoder(
    EncUtilClientSettings* pClientSettings,
    EncEntropyOutput*      pOutput          ///< [in] Pointer to the output object
)
    :
    BaseClass(pClientSettings),
    m_pOutput(pOutput),
    m_emulationPreventionEnabled(false),
    m_shifter(0),
    m_bitsInShifter(0),
    m_bitsOutput(0),
    m_numZeros(0)
{
    Reset();
}


/**
***************************************************************************************************
*   EncEntropyEncoder::SetEmulationPrevention
*
*   @brief
*       Turn on/off emulation prevention
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncEntropyEncoder::SetEmulationPrevention(
    bool                                        enable              ///< [in] Enable emulation prevention
    )
{
    if(enable != m_emulationPreventionEnabled)
    {
        m_emulationPreventionEnabled = enable;
        m_numZeros = 0;
    }
};


/**
***************************************************************************************************
*   EncEntropyEncoder::CodeFixedBits
*
*   @brief
*       Code fixed bits
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeFixedBits(
    uint32                                        value,              ///< [in] value
    uint32                                        numBits             ///< [in] number of bits
    )
{
    uint32 bitsToPack = 0;

    while(numBits > 0)
    {
        uint32 valueToPack = value & (0xffffffff >> (32 - numBits));

        // Decide number of bits to pack according to the available room in shifter.
        bitsToPack = numBits > (32 - m_bitsInShifter) ? (32 - m_bitsInShifter) : numBits;

        if (bitsToPack < numBits)
        {
            valueToPack = valueToPack >> (numBits - bitsToPack); // LSBs are not used in packing so shift out these bits
        }
        // Pack bits to shifter from MSB to LSB
        m_shifter |= valueToPack << (32 - m_bitsInShifter - bitsToPack);

        // Update number of remaining bits and number of bits in shifter.
        numBits -= bitsToPack;
        m_bitsInShifter += bitsToPack;

        // Move bytes from shifter to output
        while(m_bitsInShifter >= 8)
        {
            uint8 outputByte = static_cast<uint8>(m_shifter >> 24);
            m_shifter <<= 8;

            // Insert emulation prevention byte if needed
            mmlib_status result = DetermineEmulationPreventionByte(outputByte);
            if(result != MMLIB_STATUS_OK)
            {
                return result;
            }

            result = m_pOutput->OutputOneByte(outputByte);
            if(result != MMLIB_STATUS_OK)
            {
                return result;
            }

            m_bitsInShifter -= 8;
            m_bitsOutput += 8;

        }
    }

    // Note that at this point, there should be less or equal to 8 bits in shifter

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncEntropyEncoder::CodeUe
*
*   @brief
*       code Ue
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeUe(
    uint32                                        value               ///< [in] value
    )
{
    //find closest value of 2^x that is less than v
    int32 x = -1;
    uint32 ueCode = value + 1;

    value += 1;

    while(value)
    {
        value = value >> 1;
        x += 1;
    }

    uint32 ueCodeLen = (x << 1) + 1;

    return CodeFixedBits(ueCode, ueCodeLen);
}


/**
***************************************************************************************************
*   EncEntropyEncoder::CodeSe
*
*   @brief
*       code Se
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeSe(
    int32                                           value               ///< [in] value
    )
{
    uint32 v = 0;

    if(value == 0)
    {
        v = 0;
    }
    else
    {
        v = value < 0 ? ( static_cast<uint32>(0 - value) << 1) : ((static_cast<uint32>(value) << 1) - 1);
    }

    return CodeUe(v);
}


/**
***************************************************************************************************
*   EncEntropyEncoder::CodeUvlc
*
*   @brief
*       code uvlc for AV1
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeUvlc(
    uint32                                         value               ///< [in] value
    )
{
    // BitsOf(value+1)-1 is the leadingZeros

    uint32 numBits = 0;
    uint64 valuePlus1 = static_cast<uint64>(value) + 1;

    for (numBits = 0; (static_cast<uint64>(1) << numBits) <= valuePlus1; numBits++);

    uint32 leadingZeros = numBits - 1;

    // Code leading zeros
    CodeFixedBits(0, leadingZeros);

    // Code "done"
    CodeFixedBits(1, 1);

    // Code value
    CodeFixedBits(valuePlus1, leadingZeros);

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncEntropyEncoder::CodeLeb128
*
*   @brief
*       code leb128 for AV1
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeLeb128(
    uint32                                          value,              ///< [in] value
    bool                                            fixedLength,        ///< [in] determine if code in fixed number of bytes
    uint32                                          numBytes            ///< [in] the number of bytes if fixedLenght is true
    )
{
    uint8 leb128Byte = 0;
    do
    {
        leb128Byte = (value & 0x7f);
        value = value >> 7;
        if ((!fixedLength && (value > 0)) || (fixedLength && (numBytes > 1)))
        {
            leb128Byte |= 0x80;
        }
        CodeFixedBits(leb128Byte, 8);
        numBytes--;
    } while ((leb128Byte & 0x80) > 0);

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncEntropyEncoder::CodeNs
*
*   @brief
*       Code ns for AV1  (Unsigned encoded integer with maximum number of values n, refer to AV1 spec for detail)
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::CodeNs(
    uint32                                          value,              ///< [in] value
    uint32                                          maxNum              ///< [in] the maximun number
    )
{
    //  FloorLog2( x ) {
    //      s = 0
    uint32 x = maxNum;
    uint32 w = 0;
    //      while (x != 0) {
    //          x = x >> 1
    //          s++
    //      }
    //      return s - 1
    //  }
    while (x != 0)
    {
        x = x >> 1;
        w++;
    }

    //  ns( n ) {                                   Type
    //      w = FloorLog2(n) + 1
    //      m = (1 << w) - n
    uint32 m = (1 << w) - maxNum;
    //      v                                       f(w - 1)
    //      if (v < m)
    //          return v
    //      extra_bit                               f(1)
    //      return (v << 1) - m + extra_bit
    //  }
    if (value < m)
    {
        CodeFixedBits(value, w - 1);
    }
    else
    {
        uint32 diff = value - m;
        CodeFixedBits((((diff >> 1) + m) << 1) + (diff & 0x1), w);
    }

    return MMLIB_STATUS_OK;
}

// code le(n) for AV1
mmlib_status EncEntropyEncoder::CodeLe(
    uint32                                          value,              ///< [in] value
    uint32                                          numBytes
)
{
    mmlib_status status = MMLIB_STATUS_OK;
    uint32 numPaddingZeros = (32 - m_bitsInShifter) % 8;
    if (numPaddingZeros == 0)    // according to av1 spec le should be byte aligned
    {
        for (uint32 i = 0; i < numBytes; i++)
        {
            CodeFixedBits(value & 0xFF, 8);
            value >>= 8;
        }
    }
    else
    {
        status = MMLIB_STATUS_FAIL;
    }
    return status;
}
/**
***************************************************************************************************
*   EncEntropyEncoder::ByteAlign
*
*   @brief
*       Force byte align
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::ByteAlign()
{
    uint32 numPaddingZeros = (32 - m_bitsInShifter) % 8;

    if(numPaddingZeros > 0)
    {
        return CodeFixedBits(0, numPaddingZeros);
    }

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncEntropyEncoder::Flush
*
*   @brief
*       Flush pending data
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::Flush()
{
    if(m_bitsInShifter == 0)
    {
        return m_pOutput->Flush();
    }

    // At this point, there should be less or equal to 8 bits to output
    uint8 outputByte = static_cast<uint8>(m_shifter >> 24);

    // Insert emulation prevention byte if needed
    mmlib_status result = DetermineEmulationPreventionByte(outputByte);
    if(result != MMLIB_STATUS_OK)
    {
        return result;
    }

    result = m_pOutput->OutputOneByte(outputByte);
    if(result != MMLIB_STATUS_OK)
    {
        return result;
    }

    m_bitsOutput += m_bitsInShifter;

    m_shifter = 0;
    m_bitsInShifter = 0;
    m_numZeros = 0;

    return m_pOutput->Flush();
}


/**
***************************************************************************************************
*   EncEntropyEncoder::Reset
*
*   @brief
*       Reset
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncEntropyEncoder::Reset()
{
    m_emulationPreventionEnabled = false;
    m_shifter = 0;
    m_bitsInShifter = 0;
    m_bitsOutput = 0;
    m_numZeros = 0;

    m_pOutput->Reset();
}


/**
***************************************************************************************************
*   EncEntropyEncoder::DetermineEmulationPreventionByte
*
*   @brief
*       Determine if insert an emulation prevention byte
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncEntropyEncoder::DetermineEmulationPreventionByte(
    uint8                                       currentByte         ///< [in] value of current byte
    )
{
    if(m_emulationPreventionEnabled)
    {
        if((m_numZeros >= 2) && ((currentByte == 0x00) || (currentByte == 0x01) || (currentByte == 0x02) || (currentByte == 0x03)))
        {
            mmlib_status result = m_pOutput->OutputOneByte(0x03);
            if(result != MMLIB_STATUS_OK)
            {
                return result;
            }

            m_bitsOutput += 8;

            m_numZeros = 0;
        }

        m_numZeros = currentByte == 0 ? (m_numZeros + 1) : 0;
    }

    return MMLIB_STATUS_OK;
}


/**
***************************************************************************************************
*   EncAv1ObuEntropyEncoder::EncAv1ObuEntropyEncoder
*
*   @brief
*       Constructor
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
EncAv1ObuEntropyEncoder::EncAv1ObuEntropyEncoder(
    EncUtilClientSettings* pClientSettings,
    EncEntropyOutput*      pOutput,
    Av1ObuInstructions*    pObuInstructions
)
    :
    EncEntropyEncoder(pClientSettings,pOutput),
    m_pObuInstructions(pObuInstructions),
    m_instructionIndex(0),
    m_bitsCopied(0)
{
}


/**
***************************************************************************************************
*   EncAv1ObuEntropyEncoder::~EncAv1ObuEntropyEncoder
*
*   @brief
*       Destructor
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
EncAv1ObuEntropyEncoder::~EncAv1ObuEntropyEncoder()
{

}


/**
***************************************************************************************************
*   EncAv1ObuEntropyEncoder::AddObuInstruction
*
*   @brief
*       Add an OBU instruction.
*
*   @note
*       A copy instruction is automatically added if necessary
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1ObuEntropyEncoder::AddObuInstruction(
    Av1ObuInstructionType   instructionType,            ///< [in] instruction type
    Av1ObuType              obuType                     ///< [in] OBU type. Used only when instructionType is Av1ObuInstructionType::ObuStart
)
{
    Flush();

    uint32 numBits = GetBitsOutput() - m_bitsCopied;

    if (numBits > 0)
    {
        m_pObuInstructions->instructions[m_instructionIndex].obuInstructionType = Av1ObuInstructionType::Copy;
        m_pObuInstructions->instructions[m_instructionIndex].numBits = numBits;
        m_bitsCopied = GetBitsOutput();
        m_instructionIndex++;
    }

    // We don't need to add copy instruction again since the copy instruction has been added.
    if (instructionType != Av1ObuInstructionType::Copy)
    {
        m_pObuInstructions->instructions[m_instructionIndex].obuInstructionType = instructionType;
        m_pObuInstructions->instructions[m_instructionIndex].obuType = obuType;
        m_instructionIndex++;
    }

    return MMLIB_STATUS_OK;
}

// =====================================================================================================================
// Copies data to the output buffer. The data size should be byte aligned.
mmlib_status EncEntropyEncoder::CopyData(
    const uint8* pData,       // [in] pointer to data to copy
    uint32       dataSize     // [in] size of data to copy in bytes
    )
{
    if (pData == nullptr || dataSize == 0)
    {
        return MMLIB_STATUS_INVALID_PARAM;
    }
    if (m_bitsInShifter != 0)
    {
        ASSERT_MESSAGE(false, L"should be byte aligned.");
        return MMLIB_STATUS_INVALID_PARAM;
    }
    mmlib_status status = m_pOutput->CopyData(pData, dataSize);
    if (status == MMLIB_STATUS_OK)
    {
        m_bitsOutput += dataSize * 8;
    }
    return status;
}
