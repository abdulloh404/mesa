/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encentropyencoder.h
* @brief header file for EncEntropyEncoder class and related helper classes.
***************************************************************************************************
*/

#ifndef _ENCENTROPYENCODER_NVE_H
#define _ENCENTROPYENCODER_NVE_H

#include "enccommondefines.h"

namespace MMLibNVE
{

/**
***************************************************************************************************
* @brief This class defines the base of entropy byte output.
*
* This class supports entropy byte output
*
***************************************************************************************************
*/
class EncEntropyOutput: public BaseClass
{
public:

    // Constructor
    EncEntropyOutput(EncUtilClientSettings* pClientSettings): BaseClass(pClientSettings) {}

    // Destructor
    virtual ~EncEntropyOutput() {}

    /// Output one byte
    virtual mmlib_status OutputOneByte(uint8 byte) = 0;

    /// Flush pending data
    virtual mmlib_status Flush() = 0;

    /// Reset
    virtual void Reset() = 0;
    /// Copy data to output buffer
    virtual mmlib_status CopyData(const uint8* pData, uint32 dataSize) = 0;
};


/**
***************************************************************************************************
* @brief This class defines entropy byte output for slice header.
*
* This class supports entropy byte output for slice header
*
***************************************************************************************************
*/
class EncEntropyDwordOutput : public EncEntropyOutput
{
public:

    /// Constructor
    EncEntropyDwordOutput(EncUtilClientSettings* pClientSettings,uint32* pOutputBuffer, uint32 outputSize);

    /// Destructor
    virtual ~EncEntropyDwordOutput() {};

    /// Output one byte
    virtual mmlib_status OutputOneByte(uint8 byte);

    /// Flush pending data
    virtual mmlib_status Flush();

    /// Reset
    virtual void Reset();

    virtual mmlib_status CopyData(
        const uint8* pData,
        uint32       dataSize)
    {
        return MMLIB_STATUS_UNSUPPORTED;
    }

protected:
    uint32*              m_pOutputBuffer;              ///< output buffer
    uint32               m_outputBufferSize;           ///< output buffer size in number of DWORDs
    uint32               m_outputCount;                ///< output data count in number of DWORDs
    uint32               m_byteIndex;                  ///< byte index in DWORDs starting from MSB
    static const uint32  IndexToShifts[4];             ///< index to shifts translation

private:
    EncEntropyDwordOutput() = delete;
};


/**
***************************************************************************************************
* @brief This class defines entropy byte output for general header.
*
* This class supports entropy byte output for general header
*
***************************************************************************************************
*/
class EncEntropyByteOutput : public EncEntropyOutput
{
public:

    /// Constructor
    EncEntropyByteOutput(EncUtilClientSettings* pClientSettings,uint8* pOutputBuffer, uint32 outputBufferSize);


    /// Destructor
    virtual ~EncEntropyByteOutput() {};

    /// Output one byte
    virtual mmlib_status OutputOneByte(uint8 byte);

    /// Flush pending data
    virtual mmlib_status Flush() { return MMLIB_STATUS_OK; };

    /// Reset
    virtual void Reset();
    virtual mmlib_status CopyData(const uint8* pData, uint32 dataSize);

protected:

    uint8*            m_pOutputBuffer;            ///< output buffer
    const uint32      m_outputBufferSize;         ///< output buffer size in number of bytes
    uint32            m_outputCount;              ///< output data count in number of bytes

private:
    EncEntropyByteOutput();
};


/**
***************************************************************************************************
* @brief This class implements entropy encoder.
*
* This class implements entropy encoder
*
***************************************************************************************************
*/
class EncEntropyEncoder : public BaseClass
{
public:

    /// Constructor
    EncEntropyEncoder(EncUtilClientSettings* pClientSettings,EncEntropyOutput* pOutput);

    /// Destructor
    virtual ~EncEntropyEncoder() {};

    /// Turn on/off emulation prevention
    void SetEmulationPrevention(bool enable);

    /// Code fixed bits
    mmlib_status CodeFixedBits(uint32 value, uint32 numBits);

    /// code Ue
    mmlib_status CodeUe(uint32 value);

    /// code Se
    mmlib_status CodeSe(int32 value);

    /// code uvlc
    mmlib_status CodeUvlc(uint32 value);

    /// code leb128
    mmlib_status CodeLeb128(uint32 value, bool fixedLength, uint32 numBytes);

    ///  code ns
    mmlib_status CodeNs(uint32 value, uint32 maxNum);

    mmlib_status CodeLe(uint32 value, uint32 numBytes);

    /// Force byte align
    mmlib_status ByteAlign();

    /// Flush pending data
    mmlib_status Flush();

    /// Reset
    void Reset();

    /// Get number bits output
    uint32 GetBitsOutput() { return m_bitsOutput; }

    mmlib_status CopyData(const uint8* pData, uint32 dataSize);

protected:

    EncEntropyOutput*                   m_pOutput;                          ///< output buffer
    bool                                m_emulationPreventionEnabled;       ///< is emulation prevent enabled?

    uint32                              m_shifter;                          ///< 32bit shifter
    uint32                              m_bitsInShifter;                    ///< number of bits in shifter
    uint32                              m_bitsOutput;                       ///< number of bits output
    uint32                              m_numZeros;                         ///< number of consecutive zero bits

    /// Determine if insert an emulation prevention byte
    mmlib_status DetermineEmulationPreventionByte(uint8 currentByte);

private:
    EncEntropyEncoder() = delete;

    DISALLOW_COPY_AND_ASSIGN(EncEntropyEncoder);
};

struct Av1ObuInstructions;

class EncAv1ObuEntropyEncoder : public EncEntropyEncoder
{
public:
    EncAv1ObuEntropyEncoder(EncUtilClientSettings* pClientSettings,EncEntropyOutput* pOutput, Av1ObuInstructions* pObuInstructions);
    virtual ~EncAv1ObuEntropyEncoder();

    mmlib_status AddObuInstruction(Av1ObuInstructionType instructionType, Av1ObuType obuType = Av1ObuType::ObuFrame);



protected:
    Av1ObuInstructions*                 m_pObuInstructions;
    uint32                              m_instructionIndex;
    uint32                              m_bitsCopied;

private:
    DISALLOW_COPY_AND_ASSIGN(EncAv1ObuEntropyEncoder);
};

} // End of namespace MMLibNVE

#endif  //_ENCENTROPYENCODER_NVE_H
