/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1tileconfig.h
* @brief header file for EncAv1TileConfig class and related helper classes.
***************************************************************************************************
*/

#ifndef _ENCAV1TILECONFIG_H
#define _ENCAV1TILECONFIG_H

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
class EncAv1TileConfig : public BaseClass
{
public:

    // Constructor
    EncAv1TileConfig(EncUtilClientSettings* pClientSettings, uint32 frameWidthInSBs, uint32 frameHeightInSBs);

    // Destructor
    virtual ~EncAv1TileConfig() {}
    void GetTileConfigParams(TileConfigParams& tileConfigParams);

protected:
    struct TileSplit
    {
        uint32                          numTile1;
        uint32                          numTile2;
        uint32                          tileSizeInSB1;
        uint32                          tileSizeInSB2;
    };

    void CalcTileSplitInfo(uint32 frameSizeInSBs, uint32 numTilesTotal, bool& uniformTileSpacingFlag, TileSplit& tileSplitInfo);

    uint32 m_frameWidthInSBs;
    uint32 m_frameHeightInSBs;
};

} // End of namespace MMLibNVE

#endif  //_ENCAV1TILECONFIG_H
