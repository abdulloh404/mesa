/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1tileconfig.cpp
* @brief Contains the implementation for EncAv1TileConfig class and related helper classes.
***************************************************************************************************
*/

#include "encutility.h"
#include "encav1tileconfig.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncAv1TileConfig::EncAv1TileConfig
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1TileConfig::EncAv1TileConfig(EncUtilClientSettings* pClientSettings,
    uint32 frameWidthInSBs,
    uint32 frameHeightInSBs)
    :
    BaseClass(pClientSettings),
    m_frameWidthInSBs(frameWidthInSBs),
    m_frameHeightInSBs(frameHeightInSBs)
{
}

void EncAv1TileConfig::GetTileConfigParams(TileConfigParams& tileConfigParams)
{
    bool bUniformTileSpacingCol;
    bool bUniformTileSpacingRow;
    TileSplit tileSplit;

    CalcTileSplitInfo(m_frameWidthInSBs, tileConfigParams.numTileCols, bUniformTileSpacingCol, tileSplit);
    for (uint32 i = 0; i < tileSplit.numTile1; i++)
    {
        tileConfigParams.tileWidth[i] = tileSplit.tileSizeInSB1;
    }
    for (uint32 i = 0; i < tileSplit.numTile2; i++)
    {
        tileConfigParams.tileWidth[tileSplit.numTile1 + i] = tileSplit.tileSizeInSB2;
    }

    CalcTileSplitInfo(m_frameHeightInSBs, tileConfigParams.numTileRows, bUniformTileSpacingRow, tileSplit);
    for (uint32 j = 0; j < tileSplit.numTile1; j++)
    {
        tileConfigParams.tileHeight[j] = tileSplit.tileSizeInSB1;
    }
    for (uint32 j = 0; j < tileSplit.numTile2; j++)
    {
        tileConfigParams.tileHeight[tileSplit.numTile1 + j] = tileSplit.tileSizeInSB2;
    }

    tileConfigParams.bUniformTileSpacing = (bUniformTileSpacingCol == true) && (bUniformTileSpacingRow == true);

}

/**
***************************************************************************************************
*   Av1UveEncoder::CalcTileSplitInfo
*
*   @brief
*       Calculate tile split info
*
*       Split into tiles, including to identify if it is uniform tile spacing.
*       Generally we will have 2 group of tiles.
*       Take height as an example, we will have
*           (1) group 1, "numTile1" tile rows with "tileSizeInSB1" tile height.
*           (2) group 2, "numTile2" tile rows with "tileSizeInSB2" tile height.
*
*       To be uniform tile spacing, 2 conditions need to meet,
*            (1) number of tiles is power of 2
*            (2) all tiles are the same size except for the ones at the right and bottom edge which can be smaller.
*       We calculate as below,
*            If "numTilesTotal" is power of 2,
*                check if it can be successfully split into "numTilesTotal", with condition(2) satisfied,
*                        (see detailed comments in front of the implementation describing how to check.)
*                    if yes, it is uniform,
*                    otherwise, it is non-uniform;
*            Otherwise, if "numTilesTotal" is not power of 2, it is non-uniform;
*                For non-uniform, try to split into tile rows evenly.
*
*       As the result, we get :
*            uniformTileSpacingFlag      - true:uniform / flase:non-uniform
*            numTile1, tileSizeInSB1     - top tile row(s) number and each tile row's height.
*                                                            for uniform, (numTile1 == "numTilesTotal" - 1)
*            numTile2, tileSizeInSB2     - bottom tile row(s) number and each tile row's height.
*                                                            (numTile1 + numTile2) == "numTilesTotal",
*                                                            for uniform, (numTile2 == 1)
*                                                            for non-uniform, (tileSizeInSB2 == (tileSizeInSB1 - 1))
*
*   @return
*       uniformTileSpacingFlag, tile split info
*
***************************************************************************************************
*/
void EncAv1TileConfig::CalcTileSplitInfo(
    uint32          frameSizeInSBs,                     ///< [in] frame width or height in SBs
    uint32          numTilesTotal,                      ///< [in] number of vertical or horizontal tiles
    bool& uniformTileSpacingFlag,             ///< [out] uniform tile spacing flag
    TileSplit& tileSplitInfo                       ///< [out] tile split info
)
{
    // Initialize for 1 tile case.
    uniformTileSpacingFlag = true;
    tileSplitInfo.numTile1 = 1;
    tileSplitInfo.numTile2 = 0;
    tileSplitInfo.tileSizeInSB1 = frameSizeInSBs;
    tileSplitInfo.tileSizeInSB2 = 0;

    if (numTilesTotal > 1)
    {
        uniformTileSpacingFlag = false;
        tileSplitInfo.tileSizeInSB1 = frameSizeInSBs / numTilesTotal;
        uint32 remainder = frameSizeInSBs % numTilesTotal;

        if ((1UL << CalculateCeilLog2(numTilesTotal)) == numTilesTotal)   // numTilesTotal is power of 2
        {
            if (remainder > 0)
            {
                // check if it can be uniform tile spacing, and calculate each tile's (width or) height.
                //     To be uniform, (1)Tile#0 ~ #(numTilesTotal-2) should be of the same (width or) height;
                //                    (2)(width or) height of #(numTilesTotal-1) <= (width or) height of Tile#0 ~ #(numTilesTotal-2)
                //     The idea is to adjust 9width or) height of Tile#0 ~ #(numTilesTotal-2) to "tileSplitInfo.tileSizeInSB1 + 1",
                //     At this point before adjusting, the (right most tile column's width or) bottom tile row's height is "tileSplitInfo.tileSizeInSB1", remainder is "remainder",
                //         as the (right most tile column or) bottom tile row needs to have at least 1 SB (column or) row,
                //         maximum ("tileSplitInfo.tileSizeInSB1" + "remainder" - 1) SB (column or) rows can be adjusted to Tile#0 ~ #(numTilesTotal-2)
                if ((tileSplitInfo.tileSizeInSB1 + remainder - 1) >= (numTilesTotal - 1))
                {
                    uniformTileSpacingFlag = true;
                    tileSplitInfo.tileSizeInSB2 = tileSplitInfo.tileSizeInSB1 + remainder - (numTilesTotal - 1);
                    tileSplitInfo.tileSizeInSB1 += 1;
                    tileSplitInfo.numTile1 = numTilesTotal - 1;
                    tileSplitInfo.numTile2 = 1;
                }
            }
            else
            {
                uniformTileSpacingFlag = true;
                // tileSplitInfo.tileSizeInSB1 = frameSizeInSBs / numTilesTotal; // unchanged
                // tileSplitInfo.tileSizeInSB2 = 0;                              // unchanged
                tileSplitInfo.numTile1 = numTilesTotal;
                tileSplitInfo.numTile2 = 0;
            }
        }

        if (!uniformTileSpacingFlag)
        {
            // Try to split tile rows evenly
            tileSplitInfo.tileSizeInSB2 = tileSplitInfo.tileSizeInSB1;
            tileSplitInfo.tileSizeInSB1 += 1;
            tileSplitInfo.numTile1 = remainder;
            tileSplitInfo.numTile2 = numTilesTotal - tileSplitInfo.numTile1;
        }
    }

}