/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

/**
***************************************************************************************************
* @file  encav1headerencoder.cpp
* @brief Contains the implementation for EncAv1HeaderEncoder class.
***************************************************************************************************
*/

#include "encutility.h"
#include "encav1headerencoder.h"
#include "encentropyencoder.h"

using namespace MMLibNVE;

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncAv1HeaderEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1HeaderEncoder::EncAv1HeaderEncoder(EncUtilClientSettings* pClientSettings)
    :
    BaseClass(pClientSettings)
{
}


/**
***************************************************************************************************
*   EncAv1HeaderEncoder::~EncAv1HeaderEncoder
*
*   @brief
*       Constructor
*
*   @return
*       None
*
***************************************************************************************************
*/
EncAv1HeaderEncoder::~EncAv1HeaderEncoder()
{
}


/**
***************************************************************************************************
*   EncAv1HeaderEncoder::GenerateObuInstructions
*
*   @brief
*       Encode ObuFrame
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1HeaderEncoder::GenerateObuInstructions(
    const mmlib_enc_av1_sequence_header_param& sequenceHeaderParams,           ///< [in] sequence header parameters
    const FrameLevelParams&                    frameLevelParams,               ///< [in] frame level parameters
    uint8*                                     pPreFrameObus,                  ///< [in] pointer to pre-frame OBUs
    uint32                                     preFrameObusDataSizeInBytes,    ///< [in] size of pre-frame OBUs in bytes
    uint8*                                     pPostFrameObus,                 ///< [in] pointer to post-frame OBUs
    uint32                                     postFrameObusDataSizeInBytes,   ///< [in] size of post-frame OBUs in bytes
    Av1ObuInstructions*                        pObuInstructions                ///< [out] pointer to retrieve OBU instructions
)
{
    ASSERT_MESSAGE(pObuInstructions != nullptr, L"Invalid pointer");

    bool frameIsIntra = (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME) || (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME);
    bool allowCompound = (frameLevelParams.p_uncompressed_header_param->reference_select == MMLIB_ENC_AV1_REFERENCE_SELECT_COMPOUND);
    uint8 referenceSelect = allowCompound ? 1 : 0;

    EncEntropyDwordOutput entropyOutput(m_pClientSettings, pObuInstructions->bitstream_template, Av1BitstreamTemplateSizeInDword);
    EncAv1ObuEntropyEncoder entropyEncoder(m_pClientSettings, &entropyOutput, pObuInstructions);
    bool codeObuFrameHeader = !frameLevelParams.isObuFrame || (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME);

    entropyEncoder.SetEmulationPrevention(false);

    // Code temporal delimiter
    if (frameLevelParams.p_uncompressed_header_param->code_obu_td)
    {
        bool obuExtensionFlag = frameLevelParams.p_encode_param->code_obu_extension && (frameLevelParams.p_encode_param->temporal_layer_index > 0);

        EncodeObuHeader(entropyEncoder, ObuTemporalDelimiter, obuExtensionFlag, frameLevelParams.p_encode_param->temporal_layer_index, 1);
    //  else {
    //      obu_size = sz - 1 - obu_extension_flag
    //  }
    }

    // Code pre-frame OBUs if any
    if ((pPreFrameObus != nullptr) && (preFrameObusDataSizeInBytes > 0))
    {
        for (uint32 index = 0; index < preFrameObusDataSizeInBytes; index++)
        {
            entropyEncoder.CodeFixedBits(pPreFrameObus[index], 8);
        }
    }

    if (!frameLevelParams.suppressObuFrameHeader || !codeObuFrameHeader)
    {
        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuStart, codeObuFrameHeader ? Av1ObuType::ObuFrameHeader : Av1ObuType::ObuFrame);

    //  obu_header() {                                                                              Type
    //      obu_forbidden_bit                                                                       f(1)
        entropyEncoder.CodeFixedBits(0, 1);
    //      obu_type                                                                                f(4)
        entropyEncoder.CodeFixedBits(codeObuFrameHeader ? ObuFrameHeader : ObuFrame, 4);
    //      obu_extension_flag                                                                      f(1)
        entropyEncoder.CodeFixedBits(frameLevelParams.p_encode_param->code_obu_extension ? 1 : 0, 1);
    //      obu_has_size_field                                                                      f(1)
        entropyEncoder.CodeFixedBits(1, 1);
    //      obu_reserved_1bit                                                                       f(1)
        entropyEncoder.CodeFixedBits(0, 1);
    //      if (obu_extension_flag == 1)
        if (frameLevelParams.p_encode_param->code_obu_extension)
        {
    //          obu_extension_header()
    //          {
    //              temporal_id                                                                     f(3)
            entropyEncoder.CodeFixedBits(frameLevelParams.p_encode_param->temporal_layer_index, 3);
    //              spatial_id                                                                      f(2)
            entropyEncoder.CodeFixedBits(0, 2);
    //              extension_header_reserved_3bits                                                 f(3)
            entropyEncoder.CodeFixedBits(0, 3);
    //          }
    //  }
        }
    //  if (obu_has_size_field) {
    //      obu_size                                                                                leb128()
        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuSize);
    //  }
    //  else {
    //      obu_size = sz - 1 - obu_extension_flag
    //  }


    //  uncompressed_header() {
    //      if (frame_id_numbers_present_flag) {
    //          idLen = (additional_frame_id_length_minus_1 +
    //              delta_frame_id_length_minus_2 + 3)
    //      }
    //      allFrames = (1 << NUM_REF_FRAMES) - 1
    //      if (reduced_still_picture_header) {
    //          show_existing_frame = 0
    //          frame_type = KEY_FRAME
    //          FrameIsIntra = 1
    //          show_frame = 1
    //          showable_frame = 0
    //      }
    //      else {
    //          show_existing_frame                                                                 f(1)
        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME ? 1 : 0, 1);
    //          if (show_existing_frame == 1) {
        if (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME)
        {
    //              frame_to_show_map_idx                                                           f(3)
            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->frame_to_show_map_idx, 3);
    //              if (decoder_model_info_present_flag && !equal_picture_interval) {
    //                  temporal_point_info()
    //              }
    //              refresh_frame_flags = 0
    //              if (frame_id_numbers_present_flag) {
            if (sequenceHeaderParams.frame_id_numbers_present_flag)
            {
    //                  display_frame_id                                                            f(idLen)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->display_frame_id, (sequenceHeaderParams.additional_frame_id_length_minus1 + 1) + (sequenceHeaderParams.delta_frame_id_length_minus2 + 2));
    //              }
            }
    //              frame_type = RefFrameType[frame_to_show_map_idx]
    //              if (frame_type == KEY_FRAME) {
    //                  refresh_frame_flags = allFrames
    //              }
    //              if (film_grain_params_present) {
    //                  load_grain_params(frame_to_show_map_idx)
    //              }
    //              return
    //          }
        }
        else
        {
    //          frame_type                                                                          f(2)
            uint32 frameTypeValue = 0;
            switch (frameLevelParams.p_uncompressed_header_param->frame_type)
            {
            case MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME:
                frameTypeValue = 0;                 // KEY_FRAME
                break;

            case MMLIB_ENC_AV1_FRAME_TYPE_INTER_FRAME:
            case MMLIB_ENC_AV1_FRAME_TYPE_SKIP_FRAME:
                frameTypeValue = 1;                 // INTER_FRAME
                break;

            case MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME:
                frameTypeValue = 2;                 // INTRA_ONLY_FRAME
                break;

            case MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME:
                frameTypeValue = 3;                 // SWITCH_FRAME
                break;

            case MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME:
                // ShowExistingFrame should be processed before this point.
            default:
                ASSERT_MESSAGE(false, L"Unexpecte AV1 frame type.");
                return MMLIB_STATUS_FAIL;
            }
            entropyEncoder.CodeFixedBits(frameTypeValue, 2);
    //          FrameIsIntra = (frame_type == INTRA_ONLY_FRAME ||
    //              frame_type == KEY_FRAME)
    //          show_frame                                                                          f(1)
            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->show_frame, 1);
    //          if (show_frame && decoder_model_info_present_flag && !equal_picture_interval) {
    //              temporal_point_info()
    //          }
    //          if (show_frame) {
    //              showable_frame = frame_type != KEY_FRAME
    //          }
    //          else {
    //              showable_frame                                                                  f(1)
    //          }
            if (!frameLevelParams.p_uncompressed_header_param->show_frame)
            {
                entropyEncoder.CodeFixedBits(1, 1);
            }

            bool errorResilientMode = false;
    //          if (frame_type == SWITCH_FRAME ||
    //              (frame_type == KEY_FRAME && show_frame))
            if ((frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME) || (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME))
            {
                errorResilientMode = true;
            }
    //              error_resilient_mode = 1
    //          else
            else
            {
    //              error_resilient_mode                                                            f(1)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->error_resilient_mode ? 1 : 0, 1);
                errorResilientMode = frameLevelParams.p_uncompressed_header_param->error_resilient_mode;
            }
    //      }
    //      if (frame_type == KEY_FRAME && show_frame) {
    //          for (i = 0; i < NUM_REF_FRAMES; i++) {
    //              RefValid[i] = 0
    //              RefOrderHint[i] = 0
    //          }
    //          for (i = 0; i < REFS_PER_FRAME; i++) {
    //              OrderHints[LAST_FRAME + i] = 0
    //          }
    //      }
    //      disable_cdf_update                                                                      f(1)
            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->disable_cdf_update ? 1 : 0, 1);

            bool allow_screen_content_tools = false;
    //      if (seq_force_screen_content_tools == SELECT_SCREEN_CONTENT_TOOLS) {
            if (!(sequenceHeaderParams.force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE))
            {
    //          allow_screen_content_tools                                                          f(1)
                allow_screen_content_tools = frameLevelParams.p_encode_param->enable_palette_encoding || frameLevelParams.p_uncompressed_header_param->force_integer_mv || frameLevelParams.allowIntraBc;
                entropyEncoder.CodeFixedBits(allow_screen_content_tools ? 1 : 0, 1);
    //      }
            }
    //      else {
    //          allow_screen_content_tools = seq_force_screen_content_tools
    //      }
    //      if (allow_screen_content_tools) {
            if (allow_screen_content_tools)
            {
    //          if (seq_force_integer_mv == SELECT_INTEGER_MV) {
    //              force_integer_mv                                                                f(1)
                if (!frameLevelParams.p_encode_param->enable_screen_content_auto_detection)
                {
                    entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->force_integer_mv ? 1 : 0, 1);
                }
                else
                {
                    entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ForceIntegerMv);
                }
    //          }
    //          else {
    //              force_integer_mv = seq_force_integer_mv
    //          }
    //      }
            }
    //      else {
    //          force_integer_mv = 0
    //      }
    //      if (FrameIsIntra) {
    //          force_integer_mv = 1
    //      }
    //      if (frame_id_numbers_present_flag) {
            if (sequenceHeaderParams.frame_id_numbers_present_flag)
            {
    //          PrevFrameID = current_frame_id
    //          current_frame_id                                                                    f(idLen)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->current_frame_id, (sequenceHeaderParams.additional_frame_id_length_minus1 + 1) + (sequenceHeaderParams.delta_frame_id_length_minus2 + 2));
    //          mark_ref_frames(idLen)
    //      }
            }
    //      else {
    //          current_frame_id = 0
    //      }
            bool frameSizeOverride = false;
    //      if (frame_type == SWITCH_FRAME)
            if (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME)
            {
                frameSizeOverride = true;
            }
    //          frame_size_override_flag = 1
    //      else if (reduced_still_picture_header)
    //          frame_size_override_flag = 0
    //      else
            else
            {
    //          frame_size_override_flag                                                            f(1)
                frameSizeOverride = false;
                entropyEncoder.CodeFixedBits(0, 1);
            }
    //      order_hint                                                                              f(OrderHintBits)
            if (sequenceHeaderParams.enable_order_hint)
            {
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->order_hint, (sequenceHeaderParams.order_hint_bits_minus1 + 1));
            }
    //      OrderHint = order_hint
    //      if (FrameIsIntra || error_resilient_mode) {
    //          primary_ref_frame = PRIMARY_REF_NONE
    //      }
    //      else {
            if (!frameIsIntra && !errorResilientMode)
            {
    //          primary_ref_frame                                                                   f(3)
                entropyEncoder.CodeFixedBits(static_cast<uint32>(frameLevelParams.p_uncompressed_header_param->primary_reference_frame), 3);
    //      }
            }
    //      if (decoder_model_info_present_flag) {
    //          buffer_removal_time_present_flag                                                    f(1)
    //          if (buffer_removal_time_present_flag) {
    //              for (opNum = 0; opNum <= operating_points_cnt_minus_1; opNum++) {
    //                  if (decoder_model_present_for_this_op[opNum]) {
    //                      opPtIdc = operating_point_idc[opNum]
    //                      inTemporalLayer = (opPtIdc >> temporal_id) & 1
    //                      inSpatialLayer = (opPtIdc >> (spatial_id + 8)) & 1
    //                      if (opPtIdc == 0 || (inTemporalLayer && inSpatialLayer)) {
    //                          n = buffer_removal_time_length_minus_1 + 1
    //                              buffer_removal_time[opNum]                                      f(n)
    //                      }
    //                  }
    //              }
    //          }
    //      }
    //      allow_high_precision_mv = 0
    //      use_ref_frame_mvs = 0
    //      allow_intrabc = 0
    //      if (frame_type == SWITCH_FRAME ||
    //          (frame_type == KEY_FRAME && show_frame)) {
    //          refresh_frame_flags = allFrames
    //      }
    //      else {
            if ((frameLevelParams.p_uncompressed_header_param->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_SWITCH_FRAME) && (frameLevelParams.p_uncompressed_header_param->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME))
            {
    //          refresh_frame_flags                                                                 f(8)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->refresh_frame_flags, 8);
    //      }
            }
    //      if (!FrameIsIntra || refresh_frame_flags != allFrames) {
    //          if (error_resilient_mode && enable_order_hint) {
            if ((!frameIsIntra || frameLevelParams.p_uncompressed_header_param->refresh_frame_flags != 0xff) &&
                errorResilientMode && sequenceHeaderParams.enable_order_hint)
            {
    //              for (i = 0; i < NUM_REF_FRAMES; i++) {
                for (uint32 i = 0; i < Av1NumRefFrames; i++)
                {
    //                  ref_order_hint[i]                                                           f(OrderHintBits)
                    entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->ref_order_hint[i], (sequenceHeaderParams.order_hint_bits_minus1 + 1));
    //                  if (ref_order_hint[i] != RefOrderHint[i]) {
    //                      RefValid[i] = 0
    //                  }
    //              }
                }
    //          }
    //      }
            }
    //      if (frame_type == KEY_FRAME) {
            if (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_KEY_FRAME)
            {
    //          frame_size()
                // Note that we turn on frame_size_override_flag only when it is switch frame. Therefore, frame_size() will never be exercised here.
    //          render_size(){
    //              render_and_frame_size_different                                                 f(1)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different ? 1 : 0, 1);
    //              if (render_and_frame_size_different == 1) {
                if (frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different)
                {
    //                  render_width_minus_1                                                        f(16)
                    entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_width_minus1, 16);
    //                      render_height_minus_1                                                   f(16)
                    entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_height_minus1, 16);
                }
    //                      RenderWidth = render_width_minus_1 + 1
    //                      RenderHeight = render_height_minus_1 + 1
    //              }
    //              else {
    //                  RenderWidth = UpscaledWidth
    //                      RenderHeight = FrameHeight
    //              }
    //          }
    //          if (allow_screen_content_tools && UpscaledWidth == FrameWidth) {
                if (allow_screen_content_tools)
                {
    //              allow_intrabc                                                                   f(1)
                    entropyEncoder.CodeFixedBits(frameLevelParams.allowIntraBc, 1);
    //          }
                }
    //      }
            }
    //      else {
            else
            {
    //          if (frame_type == INTRA_ONLY_FRAME) {
                if (frameLevelParams.p_uncompressed_header_param->frame_type == MMLIB_ENC_AV1_FRAME_TYPE_INTRA_ONLY_FRAME)
                {
    //              frame_size()
                    // Note that we turn on frame_size_override_flag only when it is switch frame. Therefore, frame_size() will never be exercised here.
    //              render_size(){
    //                  render_and_frame_size_different                                             f(1)
                    entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different ? 1 : 0, 1);
    //                  if (render_and_frame_size_different == 1) {
                    if (frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different)
                    {
    //                      render_width_minus_1                                                    f(16)
                        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_width_minus1, 16);
    //                          render_height_minus_1                                               f(16)
                        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_height_minus1, 16);
                    }
    //                          RenderWidth = render_width_minus_1 + 1
    //                          RenderHeight = render_height_minus_1 + 1
    //                  }
    //                  else {
    //                      RenderWidth = UpscaledWidth
    //                          RenderHeight = FrameHeight
    //                  }
    //              }
    //              if (allow_screen_content_tools && UpscaledWidth == FrameWidth) {
                    if (allow_screen_content_tools)
                    {
    //                  allow_intrabc                                                               f(1)
                        entropyEncoder.CodeFixedBits(frameLevelParams.allowIntraBc, 1);
    //              }
                    }
    //          }
                }
    //          else {
                else
                {
    //              if (!enable_order_hint) {
    //                  frame_refs_short_signaling = 0
    //              }
    //              else {
                    if (sequenceHeaderParams.enable_order_hint)
                    {
    //                  frame_refs_short_signaling                                                  f(1)
                        entropyEncoder.CodeFixedBits(0, 1);
    //                  if (frame_refs_short_signaling) {
    //                      last_frame_idx                                                          f(3)
    //                      gold_frame_idx                                                          f(3)
    //                      set_frame_refs()
    //                  }
    //              }
                    }
    //              for (i = 0; i < REFS_PER_FRAME; i++) {
                    for (uint32 i = 0; i < static_cast<uint32>(Av1ReferenceFrame::Max); i++)
                    {
    //                  if (!frame_refs_short_signaling)
    //                      ref_frame_idx[i]                                                        f(3)
                        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->ref_frame_idx[i], 3);
                        ASSERT_MESSAGE(frameLevelParams.p_uncompressed_header_param->ref_frame_idx[i] != InvalidReconstructedPictureIndex, L"Invalid referenceFrameIndex");

    //                  if (frame_id_numbers_present_flag) {
                        if (sequenceHeaderParams.frame_id_numbers_present_flag)
                        {
    //                      n = delta_frame_id_length_minus_2 + 2
    //                      delta_frame_id_minus_1                                                  f(n)
                            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->delta_frame_id_minus1[i], (sequenceHeaderParams.delta_frame_id_length_minus2 + 2));
    //                      DeltaFrameId = delta_frame_id_minus_1 + 1
    //                      expectedFrameId[i] = ((current_frame_id + (1 << idLen) -
    //                          DeltaFrameId) % (1 << idLen))
    //                  }
                        }
    //              }
                    }
    //              if (frame_size_override_flag && !error_resilient_mode) {
                    if (frameSizeOverride && !errorResilientMode)
                    {
    //                  frame_size_with_refs() {
    //                      for (i = 0; i < REFS_PER_FRAME; i++) {
    //                          found_ref                                                           f(1)
                        entropyEncoder.CodeFixedBits(1, 1);
    //                              if (found_ref == 1) {
    //                                  UpscaledWidth = RefUpscaledWidth[ref_frame_idx[i]]
    //                                      FrameWidth = UpscaledWidth
    //                                      FrameHeight = RefFrameHeight[ref_frame_idx[i]]
    //                                      RenderWidth = RefRenderWidth[ref_frame_idx[i]]
    //                                      RenderHeight = RefRenderHeight[ref_frame_idx[i]]
    //                                      break
    //                              }
    //                      }
    //                      if (found_ref == 0) {
    //                          frame_size()
    //                              render_size()
    //                      }
    //                      else {
    //                          superres_params()
    //                          compute_image_size()
    //                      }
    //                  }
    //              }
                    }
    //              else {
                    else
                    {
    //                  frame_size() {
    //                      if (frame_size_override_flag) {
                        if (frameSizeOverride)
                        {
    //                          n = frame_width_bits_minus_1 + 1
    //                          frame_width_minus_1                                                 f(n)
                            entropyEncoder.CodeFixedBits(sequenceHeaderParams.max_frame_width_minus1, sequenceHeaderParams.frame_width_bits_minus1 + 1);
    //                          n = frame_height_bits_minus_1 + 1
    //                          frame_height_minus_1                                                f(n)
                            entropyEncoder.CodeFixedBits(sequenceHeaderParams.max_frame_height_minus1, sequenceHeaderParams.frame_height_bits_minus1 + 1);
    //                          FrameWidth = frame_width_minus_1 + 1
    //                          FrameHeight = frame_height_minus_1 + 1
    //                      }
                        }
    //                      else {
    //                          FrameWidth = max_frame_width_minus_1 + 1
    //                              FrameHeight = max_frame_height_minus_1 + 1
    //                      }
    //                      superres_params()
    //                      compute_image_size()
    //                  }
    //                  render_size(){
    //                      render_and_frame_size_different                                         f(1)
                        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different ? 1 : 0, 1);
    //                      if (render_and_frame_size_different == 1) {
                        if (frameLevelParams.p_uncompressed_header_param->render_and_frame_size_different)
                        {
    //                          render_width_minus_1                                                f(16)
                            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_width_minus1, 16);
    //                              render_height_minus_1                                           f(16)
                            entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->render_height_minus1, 16);
                        }
    //                              RenderWidth = render_width_minus_1 + 1
    //                              RenderHeight = render_height_minus_1 + 1
    //                      }
    //                      else {
    //                          RenderWidth = UpscaledWidth
    //                              RenderHeight = FrameHeight
    //                      }
    //                  }
    //              }
                    }
    //              if (force_integer_mv) {
    //                  allow_high_precision_mv = 0
    //              }
    //              else {
                    if ((!frameLevelParams.p_encode_param->enable_screen_content_auto_detection && ((sequenceHeaderParams.force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE) || !frameLevelParams.p_uncompressed_header_param->force_integer_mv)) || frameLevelParams.p_encode_param->enable_screen_content_auto_detection)
                    {
    //                  allow_high_precision_mv                                                     f(1)
                        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::AllowHighPrecisionMv);
    //              }
                    }
    //              read_interpolation_filter()
                    entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ReadInterpolationFilter);
    //              is_motion_mode_switchable                                                       f(1)
                    entropyEncoder.CodeFixedBits(0, 1);
    //              if (error_resilient_mode ||
    //                  !enable_ref_frame_mvs) {
    //                  use_ref_frame_mvs = 0
    //              }
    //              else {
                    if (!frameLevelParams.p_uncompressed_header_param->error_resilient_mode && sequenceHeaderParams.enable_ref_frame_mvs)
                    {
    //                  use_ref_frame_mvs                                                           f(1)
                        entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->use_ref_frame_mvs ? 1 : 0, 1);
                    }
    //              }
    //          }
                }
    //      }
            }
    //      if (!FrameIsIntra) {
    //          for (i = 0; i < REFS_PER_FRAME; i++) {
    //              refFrame = LAST_FRAME + i
    //              hint = RefOrderHint[ref_frame_idx[i]]
    //              OrderHints[refFrame] = hint
    //              if (!enable_order_hint) {
    //                  RefFrameSignBias[refFrame] = 0
    //              }
    //              else {
    //                  RefFrameSignBias[refFrame] = get_relative_dist(hint, OrderHint) > 0
    //              }
    //          }
    //      }
    //      if (reduced_still_picture_header || disable_cdf_update)
    //          disable_frame_end_update_cdf = 1
    //      else
            if (!frameLevelParams.p_uncompressed_header_param->disable_cdf_update)
            {
    //          disable_frame_end_update_cdf                                                        f(1)
                entropyEncoder.CodeFixedBits(frameLevelParams.p_uncompressed_header_param->disable_frame_end_update_cdf ? 1 : 0, 1);
            }
    //      if (primary_ref_frame == PRIMARY_REF_NONE) {
    //          init_non_coeff_cdfs()
    //          setup_past_independence()
    //      }
    //      else {
    //          load_cdfs(ref_frame_idx[primary_ref_frame])
    //          load_previous()
    //      }
    //      if (use_ref_frame_mvs == 1)
    //          motion_field_estimation()

    //      tile_info() {
            if (!frameLevelParams.enableTileConfiguration)
            {
                entropyEncoder.AddObuInstruction(Av1ObuInstructionType::TileInfo);
            }
            else
            {
    //          sbCols = use_128x128_superblock ? ((MiCols + 31) >> 5) : ((MiCols + 15) >> 4)
    //          sbRows = use_128x128_superblock ? ((MiRows + 31) >> 5) : ((MiRows + 15) >> 4)
    //          sbShift = use_128x128_superblock ? 5 : 4
    //          sbSize = sbShift + 2
    //          maxTileWidthSb = MAX_TILE_WIDTH >> sbSize
    //          maxTileAreaSb = MAX_TILE_AREA >> (2 * sbSize)
    //          minLog2TileCols = tile_log2(maxTileWidthSb, sbCols)
    //          maxLog2TileCols = tile_log2(1, Min(sbCols, MAX_TILE_COLS))
    //          maxLog2TileRows = tile_log2(1, Min(sbRows, MAX_TILE_ROWS))
    //          minLog2Tiles = Max(minLog2TileCols, tile_log2(maxTileAreaSb, sbRows * sbCols))
                uint32 maxTileWidthSb = AV1MaxTileWidth >> 6;           // MAX_TILE_WIDTH >> sbSize
                uint32 maxTileAreaSb = AV1MaxTileArea >> (2 * 6);       // MAX_TILE_AREA >> (2 * sbSize)
                uint32 sbCols = (sequenceHeaderParams.max_frame_width_minus1 + 1 + 63) >> 6;  // /64
                uint32 minLog2TileCols = tile_log2(maxTileWidthSb, sbCols);                                 // tile_log2(maxTileWidthSb, sbCols)
                uint32 sbRows = (sequenceHeaderParams.max_frame_height_minus1 + 1 + 63) >> 6; // /64
                uint32 minLog2Tiles = Max(minLog2TileCols, tile_log2(maxTileAreaSb, sbRows * sbCols));      // Max(minLog2TileCols, tile_log2(maxTileAreaSb, sbRows * sbCols))
                uint32 maxLog2TileCols = tile_log2(1, Min(sbCols, 64));                                 // tile_log2(1, Min(sbCols, MAX_TILE_COLS))
                uint32 maxLog2TileRows = tile_log2(1, Min(sbRows, 64));                                 // tile_log2(1, Min(sbRows, MAX_TILE_ROWS))

    //          uniform_tile_spacing_flag                                                           f(1)
                entropyEncoder.CodeFixedBits(frameLevelParams.uniformTileSpacing, 1);

                uint32 tileColsLog2 = CalculateCeilLog2(frameLevelParams.numTileCols);
                uint32 tileRowsLog2 = CalculateCeilLog2(frameLevelParams.numTileRows);

    //          if (uniform_tile_spacing_flag) {
                if (frameLevelParams.uniformTileSpacing)
                {
    //              TileColsLog2 = minLog2TileCols
    //              while (TileColsLog2 < maxLog2TileCols) {
    //                  increment_tile_cols_log2                                                    f(1)
    //                  if (increment_tile_cols_log2 == 1)
    //                      TileColsLog2++
    //                  else
    //                      break
    //              }
                    uint32 log2TileCols = minLog2TileCols;
                    while (log2TileCols < maxLog2TileCols)
                    {
                        uint32 incrementTileColsLog2 = (log2TileCols < tileColsLog2) ? 1 : 0;
                        entropyEncoder.CodeFixedBits(incrementTileColsLog2, 1);   // increment_tile_cols_log2 f(1)
                        if (incrementTileColsLog2 == 1)
                        {
                            log2TileCols++;
                        }
                        else
                        {
                            break;
                        }
                    }
    //              tileWidthSb = (sbCols + (1 << TileColsLog2) - 1) >> TileColsLog2
    //              i = 0
    //              for (startSb = 0; startSb < sbCols; startSb += tileWidthSb) {
    //                  MiColStarts[i] = startSb << sbShift
    //                  i += 1
    //              }
    //              MiColStarts[i] = MiCols
    //              TileCols = i
    //
    //              minLog2TileRows = Max(minLog2Tiles - TileColsLog2, 0)
    //              TileRowsLog2 = minLog2TileRows
    //              while (TileRowsLog2 < maxLog2TileRows) {
    //                  increment_tile_rows_log2                                                    f(1)
    //                  if (increment_tile_rows_log2 == 1)
    //                      TileRowsLog2++
    //                  else
    //                      break
    //              }
                    uint32 minLog2TileRows = Max(minLog2Tiles - log2TileCols, 0);
                    uint32 log2TileRows = minLog2TileRows;
                    while (log2TileRows < maxLog2TileRows)
                    {
                        uint32 incrementTileRowsLog2 = (log2TileRows < tileRowsLog2) ? 1 : 0;
                        entropyEncoder.CodeFixedBits(incrementTileRowsLog2, 1);   // increment_tile_rows_log2 f(1)
                        if (incrementTileRowsLog2 == 1)
                        {
                            log2TileRows++;
                        }
                        else
                        {
                            break;
                        }
                    }
    //              tileHeightSb = (sbRows + (1 << TileRowsLog2) - 1) >> TileRowsLog2
    //              i = 0
    //              for (startSb = 0; startSb < sbRows; startSb += tileHeightSb) {
    //                  MiRowStarts[i] = startSb << sbShift
    //                  i += 1
    //              }
    //              MiRowStarts[i] = MiRows
    //              TileRows = i
                }
    //          } else {
                else
                {
    //              widestTileSb = 0
    //              startSb = 0
    //              for (i = 0; startSb < sbCols; i++) {
    //                  MiColStarts[i] = startSb << sbShift
    //                  maxWidth = Min(sbCols - startSb, maxTileWidthSb)
    //                  width_in_sbs_minus_1                                                        ns(maxWidth)
    //                  sizeSb = width_in_sbs_minus_1 + 1
    //                  widestTileSb = Max(sizeSb, widestTileSb)
    //                  startSb += sizeSb
    //              }
                    uint32 maxWidthInSB = 0;
                    uint32 startSb = 0;

                    for (uint32 i = 0; i < frameLevelParams.numTileCols; i++)
                    {
                        maxWidthInSB = ((sbCols - startSb) > maxTileWidthSb) ? maxTileWidthSb : (sbCols - startSb);
                        entropyEncoder.CodeNs(frameLevelParams.tileWidth[i] - 1, maxWidthInSB);
                        startSb += frameLevelParams.tileWidth[i];
                    }
    //              MiColStarts[i] = MiCols
    //              TileCols = i
    //              TileColsLog2 = tile_log2(1, TileCols)
    //
    //              if (minLog2Tiles > 0)
    //                  maxTileAreaSb = (sbRows * sbCols) >> (minLog2Tiles + 1)
    //              else
    //                  maxTileAreaSb = sbRows * sbCols
    //              maxTileHeightSb = Max(maxTileAreaSb / widestTileSb, 1)
    //
    //              startSb = 0
    //              for (i = 0; startSb < sbRows; i++) {
    //                  MiRowStarts[i] = startSb << sbShift
    //                  maxHeight = Min(sbRows - startSb, maxTileHeightSb)
    //                  height_in_sbs_minus_1                                                       ns(maxHeight)
    //                  sizeSb = height_in_sbs_minus_1 + 1
    //                  startSb += sizeSb
    //              }
                    if (minLog2Tiles > 0)
                    {
                        maxTileAreaSb = (sbRows * sbCols) >> (minLog2Tiles + 1);
                    }
                    else
                    {
                        maxTileAreaSb = sbRows * sbCols;
                    }

                    uint32 maxTileHeightSb = (maxTileAreaSb > frameLevelParams.tileWidth[0]) ? (maxTileAreaSb / frameLevelParams.tileWidth[0]) : 1; // tileWidth[0] should be the max value in the array in current implementation.

                    uint32 maxHeightInSB = 0;
                    startSb = 0;

                    for (uint32 j = 0; j < frameLevelParams.numTileRows; j++)
                    {
                        maxHeightInSB = ((sbRows - startSb) > maxTileHeightSb) ? maxTileHeightSb : (sbRows - startSb);
                        entropyEncoder.CodeNs(frameLevelParams.tileHeight[j] - 1, maxHeightInSB);
                        startSb += frameLevelParams.tileHeight[j];
                    }
    //              MiRowStarts[i] = MiRows
    //              TileRows = i
    //              TileRowsLog2 = tile_log2(1, TileRows)
                }
    //          }
    //          if (TileColsLog2 > 0 || TileRowsLog2 > 0) {
    //              context_update_tile_id                                                          f(TileRowsLog2 + TileColsLog2)
    //              tile_size_bytes_minus_1                                                         f(2)
    //              TileSizeBytes = tile_size_bytes_minus_1 + 1
                if ((tileColsLog2 > 0) || (tileRowsLog2 > 0))
                {
                    entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ContextUpdateTileId);
                    entropyEncoder.CodeFixedBits(frameLevelParams.tileSizeBytes - 1, 2);
                }
    //          }
    //          else {
    //              context_update_tile_id = 0
    //          }
            }
    //      } // end of tile_info()

    //      quantization_params() {
    //          base_q_idx                                                                          f(8)
            entropyEncoder.AddObuInstruction(frameLevelParams.enableChromaDeltaQ ? Av1ObuInstructionType::ChromaDeltaQ : Av1ObuInstructionType::QuantizationParams);
            if (frameLevelParams.enableChromaDeltaQ)
            {
    //          DeltaQYDc = read_delta_q()
                EncodeDeltaQuantizer(entropyEncoder, frameLevelParams.p_uncompressed_header_param->y_dc_delta_q);
    //          if (NumPlanes > 1) {
    //              if (separate_uv_delta_q)
                if (sequenceHeaderParams.separate_uv_delta_q)
                {
    //                  diff_uv_delta                                                               f(1)
                    entropyEncoder.CodeFixedBits(1, 1);
    //              else
    //                  diff_uv_delta = 0
                }
    //              DeltaQUDc = read_delta_q()
                EncodeDeltaQuantizer(entropyEncoder, frameLevelParams.p_uncompressed_header_param->u_dc_delta_q);
    //              DeltaQUAc = read_delta_q()
                EncodeDeltaQuantizer(entropyEncoder, frameLevelParams.p_uncompressed_header_param->u_ac_delta_q);
    //              if (diff_uv_delta) {
                if (sequenceHeaderParams.separate_uv_delta_q)
                {
    //                  DeltaQVDc = read_delta_q()
                    EncodeDeltaQuantizer(entropyEncoder, frameLevelParams.p_uncompressed_header_param->v_dc_delta_q);
    //                  DeltaQVAc = read_delta_q()
                    EncodeDeltaQuantizer(entropyEncoder, frameLevelParams.p_uncompressed_header_param->v_ac_delta_q);
    //              }
    //              else {
    //                  DeltaQVDc = DeltaQUDc
    //                  DeltaQVAc = DeltaQUAc
    //              }
    //          }
                }
    //          using_qmatrix                                                                       f(1)
                entropyEncoder.CodeFixedBits(0, 1);
            }
    //      }
    //      segmentation_params() {
            if (frameLevelParams.enableAutoSegmentation)
            {
                entropyEncoder.AddObuInstruction(Av1ObuInstructionType::SegmentationParams);
            }
            else
            {
    //          segmentation_enabled                                                                f(1)
                entropyEncoder.CodeFixedBits(0, 1);
            }
    //          ...
    //      }
    //      delta_q_params()
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::DeltaQParams);
    //      delta_lf_params()
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::DeltaLfParams);
    //      if (primary_ref_frame == PRIMARY_REF_NONE) {
    //          init_coeff_cdfs()
    //      }
    //      else {
    //          load_previous_segment_ids()
    //      }
    //      CodedLossless = 1
    //      for (segmentId = 0; segmentId < MAX_SEGMENTS; segmentId++) {
    //          qindex = get_qindex(1, segmentId)
    //          LosslessArray[segmentId] = qindex == 0 && DeltaQYDc == 0 &&
    //              DeltaQUAc == 0 && DeltaQUDc == 0 &&
    //              DeltaQVAc == 0 && DeltaQVDc == 0
    //          if (!LosslessArray[segmentId])
    //              CodedLossless = 0
    //          if (using_qmatrix) {
    //              if (LosslessArray[segmentId]) {
    //                  SegQMLevel[0][segmentId] = 15
    //                  SegQMLevel[1][segmentId] = 15
    //                  SegQMLevel[2][segmentId] = 15
    //              }
    //              else {
    //                  SegQMLevel[0][segmentId] = qm_y
    //                  SegQMLevel[1][segmentId] = qm_u
    //                  SegQMLevel[2][segmentId] = qm_v
    //              }
    //          }
    //      }
    //      AllLossless = CodedLossless && (FrameWidth == UpscaledWidth)
    //      loop_filter_params()
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::LoopFilterParams);
    //      cdef_params()
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::CdefParams);
    //      lr_params()
    //      read_tx_mode()
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ReadTxMode);
    //      frame_reference_mode() {
    //              if (FrameIsIntra) {
    //                  reference_select = 0
    //              }
    //              else {
            if (!frameIsIntra)
            {
    //                  reference_select                                                            f(1)
                entropyEncoder.CodeFixedBits(referenceSelect, 1);
    //              }
            }
    //      }
    //      skip_mode_params()
            EncodeSkipModeParams(entropyEncoder, sequenceHeaderParams, frameLevelParams, frameIsIntra, referenceSelect);
    //      if (FrameIsIntra ||
    //          error_resilient_mode ||
    //          !enable_warped_motion)
    //          allow_warped_motion = 0
    //      else
    //          allow_warped_motion                                                                 f(1)
    //      reduced_tx_set f(1)
            entropyEncoder.CodeFixedBits(0, 1);
    //      global_motion_params() {
    //          for (ref = LAST_FRAME; ref <= ALTREF_FRAME; ref++) {
    //              GmType[ref] = IDENTITY
    //                  for (i = 0; i < 6; i++) {
    //                      gm_params[ref][i] = ((i % 3 == 2) ?
    //                          1 << WARPEDMODEL_PREC_BITS : 0)
    //                  }
    //          }
    //          if (FrameIsIntra)
    //              return
            if (!frameIsIntra)
            {
    //          for (ref = LAST_FRAME; ref <= ALTREF_FRAME; ref++) {
                for (uint32 ref = 1 /*LAST_FRAME*/; ref <= 7 /*ALTREF_FRAME*/; ref++)
                {
    //              is_global                                                                       f(1)
                    entropyEncoder.CodeFixedBits(0, 1);
    //              if (is_global) {
    //                  is_rot_zoom                                                                 f(1)
    //                  if (is_rot_zoom) {
    //                      type = ROTZOOM
    //                  }
    //                  else {
    //                      is_translation                                                          f(1)
    //                      type = is_translation ? TRANSLATION : AFFINE
    //                  }
    //              }
    //              else {
    //                  type = IDENTITY
    //              }
    //              GmType[ref] = type
    //              if (type >= ROTZOOM) {
    //                  read_global_param(type, ref, 2)
    //                  read_global_param(type, ref, 3)
    //                  if (type == AFFINE) {
    //                      read_global_param(type, ref, 4)
    //                      read_global_param(type, ref, 5)
    //                  }
    //                  else {
    //                      gm_params[ref][4] = -gm_params[ref][3]
    //                      gm_params[ref][5] = gm_params[ref][2]
    //                  }
    //              }
    //              if (type >= TRANSLATION) {
    //                  read_global_param(type, ref, 0)
    //                  read_global_param(type, ref, 1)
    //              }
    //          }
                }
            }
    //      }
    //      film_grain_params()
    //  }
        }

        if (!codeObuFrameHeader && (frameLevelParams.p_uncompressed_header_param->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME))
        {
            entropyEncoder.AddObuInstruction(Av1ObuInstructionType::TileGroupObu);
        }

        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuEnd);
    }

    if (codeObuFrameHeader && (frameLevelParams.p_uncompressed_header_param->frame_type != MMLIB_ENC_AV1_FRAME_TYPE_SHOW_EXISTING_FRAME))
    {
        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuStart, Av1ObuType::ObuTileGroup);

        //  obu_header() {                                                                              Type
        //      obu_forbidden_bit                                                                       f(1)
        entropyEncoder.CodeFixedBits(0, 1);
        //      obu_type                                                                                f(4)
        entropyEncoder.CodeFixedBits(ObuTileGroup, 4);
        //      obu_extension_flag                                                                      f(1)
        entropyEncoder.CodeFixedBits(frameLevelParams.p_encode_param->code_obu_extension ? 1 : 0, 1);
        //      obu_has_size_field                                                                      f(1)
        entropyEncoder.CodeFixedBits(1, 1);
        //      obu_reserved_1bit                                                                       f(1)
        entropyEncoder.CodeFixedBits(0, 1);
        //      if (obu_extension_flag == 1)
        if (frameLevelParams.p_encode_param->code_obu_extension)
        {
        //          obu_extension_header()
        //          {
        //              temporal_id                                                                     f(3)
            entropyEncoder.CodeFixedBits(frameLevelParams.p_encode_param->temporal_layer_index, 3);
        //              spatial_id                                                                      f(2)
            entropyEncoder.CodeFixedBits(0, 2);
        //              extension_header_reserved_3bits                                                 f(3)
            entropyEncoder.CodeFixedBits(0, 3);
        //          }
        //  }
        }
        //  if (obu_has_size_field) {
        //      obu_size                                                                                leb128()
        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuSize);
        //  }
        //  else {
        //      obu_size = sz - 1 - obu_extension_flag
        //  }

        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::TileGroupObu);

        entropyEncoder.AddObuInstruction(Av1ObuInstructionType::ObuEnd);
    }

    // Code post-frame OBU data if any
    if ((pPostFrameObus != nullptr) && (postFrameObusDataSizeInBytes > 0))
    {
        for (uint32 index = 0; index < postFrameObusDataSizeInBytes; index++)
        {
            entropyEncoder.CodeFixedBits(pPostFrameObus[index], 8);
        }
    }

    entropyEncoder.AddObuInstruction(Av1ObuInstructionType::End);

    return MMLIB_STATUS_OK;
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::CombineObuInstructions
*
*   @brief
*       Combine 2 ObuInstructions together.
*
*   @return
*       mmlib_status
*
***************************************************************************************************
*/
mmlib_status EncAv1HeaderEncoder::CombineObuInstructions(
    Av1ObuInstructions*                 pObuInstructions,               ///< [in/out] pointer to OBU instructions
    const Av1ObuInstructions&           obuInstructionsNext             ///< [in] Next OBU instructions
)
{
    mmlib_status   status = MMLIB_STATUS_OK;
    uint32      index = 0;
    uint32      numOfInstructionsTotal = 0;
    uint32      numOfBitsInDwordsTotal = 0;
    uint32      numOfBitsInDwordsNext = 0;
    const uint32    bitsPerDword = sizeof(uint32) * BitsPerByte;

    // Count number of bits in pObuInstructions, Av1ObuInstructionType::End will be skipped
    for (index = 0; pObuInstructions->instructions[index].obuInstructionType != Av1ObuInstructionType::End; index++)
    {
        numOfBitsInDwordsTotal += (pObuInstructions->instructions[index].numBits + bitsPerDword - 1) / bitsPerDword;
    }
    numOfInstructionsTotal = index;

    // Append instructions and bitstream_template in obuInstructionsNext to pObuInstructions, - including Av1ObuInstructionType::End
    for (index = 0; ;/*obuInstructionsNext.instructions[index].obuInstructionType != Av1ObuInstructionType::End;*/ index++)
    {
        if (numOfInstructionsTotal > Av1MaxNumObuInstructions)
        {
            status = MMLIB_STATUS_BUFFER_INSUFFICIENT;
            break;
        }

        pObuInstructions->instructions[numOfInstructionsTotal] = obuInstructionsNext.instructions[index];
        numOfInstructionsTotal++;

        if (obuInstructionsNext.instructions[index].numBits > 0)
        {
            uint32 numOfBitsInDwordsTemp = (obuInstructionsNext.instructions[index].numBits + bitsPerDword - 1) / bitsPerDword;

            if ((numOfBitsInDwordsTotal + numOfBitsInDwordsTemp) > Av1BitstreamTemplateSizeInDword)
            {
                status = MMLIB_STATUS_BUFFER_INSUFFICIENT;
                break;
            }

            // Copy from obuInstructionsNext.bitstream_template[] to pObuInstructions->bitstream_template[]
            MemCpy(&pObuInstructions->bitstream_template[numOfBitsInDwordsTotal], &obuInstructionsNext.bitstream_template[numOfBitsInDwordsNext], numOfBitsInDwordsTemp * sizeof(uint32));

            numOfBitsInDwordsTotal += numOfBitsInDwordsTemp;
            numOfBitsInDwordsNext += numOfBitsInDwordsTemp;
        }

        if (obuInstructionsNext.instructions[index].obuInstructionType == Av1ObuInstructionType::End)
        {
            break;
        }
    }

    return status;
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncodeSequenceHeader
*
*   @brief
*       Encode sequence header
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1HeaderEncoder::EncodeSequenceHeader(
    const mmlib_enc_av1_sequence_header_param& sequenceHeaderParams,
    uint8*                                     pBuffer,
    uint32*                                    pSize
)
{
    EncEntropyByteOutput headerOutputByte(m_pClientSettings, pBuffer, *pSize);

    EncEntropyEncoder entropyEncoder(m_pClientSettings, &headerOutputByte);

    entropyEncoder.SetEmulationPrevention(false);


    //  obu_header() {                                                          Type
    //      obu_forbidden_bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_type                                                            f(4)
    entropyEncoder.CodeFixedBits(ObuSequenceHeader, 4);
    //      obu_extension_flag                                                  f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_has_size_field                                                  f(1)
    entropyEncoder.CodeFixedBits(1, 1);
    //      obu_reserved_1bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      if (obu_extension_flag == 1)
    //          obu_extension_header()
    //  }
    //  if (obu_has_size_field) {
    //      obu_size                                                            leb128()
    entropyEncoder.CodeFixedBits(0, ObuSizeBytes * BitsPerByte);        // We keep space for obu_size here.
    //  }
    //  else {
    //      obu_size = sz - 1 - obu_extension_flag
    //  }

    //  sequence_header_obu() {
    //      seq_profile                                                         f(3)
    uint32 seq_profile = 0;
    switch (sequenceHeaderParams.profile)
    {
    case MMLIB_ENC_AV1_PROFILE_MAIN:
        seq_profile = 0;
        break;
    case MMLIB_ENC_AV1_PROFILE_HIGH:
        seq_profile = 1;
        break;
    // case Av1Profile::Av1Profile_Professional:
    //     seq_profile = 2;
    //     break;
    default:
        // assert for unknown profile
        ASSERT_MESSAGE(false, L"Unknown profile:%d", sequenceHeaderParams.profile);
        break;
    }

    entropyEncoder.CodeFixedBits(seq_profile, 3);
    //      still_picture                                                       f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      reduced_still_picture_header                                        f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      if (reduced_still_picture_header) {
    //          timing_info_present_flag = 0
    //          decoder_model_info_present_flag = 0
    //          initial_display_delay_present_flag = 0
    //          operating_points_cnt_minus_1 = 0
    //          operating_point_idc[0] = 0
    //          seq_level_idx[0]                                                f(5)
    //          seq_tier[0] = 0
    //          decoder_model_present_for_this_op[0] = 0
    //          initial_display_delay_present_for_this_op[0] = 0
    //      }
    //      else {
    //          timing_info_present_flag                                        f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.p_timing_info != nullptr ? 1 : 0, 1);
    //          if (timing_info_present_flag) {
    if (sequenceHeaderParams.p_timing_info != nullptr)
    {
    //              timing_info()
    //              {
    //                  num_units_in_display_tick                               f(32)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.p_timing_info->num_units_in_display_tick, 32);
    //                  time_scale                                              f(32)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.p_timing_info->time_scale, 32);
    //                   equal_picture_interval                                 f(1)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.p_timing_info->equal_picture_interval & 0x1, 1);
    //                  if (equal_picture_interval)
    //                      num_ticks_per_picture_minus_1                       uvlc()
        if ((sequenceHeaderParams.p_timing_info->equal_picture_interval & 0x1) != 0)
        {
            entropyEncoder.CodeUvlc(sequenceHeaderParams.p_timing_info->num_ticks_per_picture_minus1);
        }
    //              }
    //              decoder_model_info_present_flag                             f(1)
        entropyEncoder.CodeFixedBits(0, 1);
    //              if (decoder_model_info_present_flag) {
    //                  decoder_model_info()
    //              }
    //          }
    //          else {
    }
    //              decoder_model_info_present_flag = 0
    //          }

    //          initial_display_delay_present_flag                              f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //          operating_points_cnt_minus_1                                    f(5)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.operating_point_count - 1, 5);
    //          for (i = 0; i <= operating_points_cnt_minus_1; i++) {
    for(uint32 i = 0; i < sequenceHeaderParams.operating_point_count; i++)
    {
    //              operating_point_idc[i]                                      f(12)

        // The coding strategy of operating_point_idc
        // If maxNumTemporalLayers equals to 1, code operating_point_idc[0] with 0. This requires
        // the obu_extension_flag of all other OBUs to be coded as 0.
        // If maxNumTemporalLayers is greater than 1, , code operating_point_idc[i] from all temporal layer enabled to only base layer enabled.
        uint32 operatingPointIdc = 0;
        if (sequenceHeaderParams.operating_point_count > 1)
        {
            operatingPointIdc = (1 << (sequenceHeaderParams.operating_point_count - i)) - 1;
            operatingPointIdc |= 0x100; // Always code spatial layer 0.
        }
        entropyEncoder.CodeFixedBits(operatingPointIdc, 12);
    //              seq_level_idx[i]                                            f(5)
        entropyEncoder.CodeFixedBits(static_cast<uint32>(sequenceHeaderParams.p_operating_points[0].level), 5);
    //              if (seq_level_idx[i] > 7) {
        if(static_cast<uint32>(sequenceHeaderParams.p_operating_points[0].level) > 7)
        {
    //                  seq_tier[i]                                             f(1)
            entropyEncoder.CodeFixedBits(0, 1);
    //              }
        }
    //              else {
    //                  seq_tier[i] = 0
    //              }
    //              if (decoder_model_info_present_flag) {
    //                  decoder_model_present_for_this_op[i]                    f(1)
    //                  if (decoder_model_present_for_this_op[i]) {
    //                      operating_parameters_info(i)
    //                  }
    //              }
    //              else {
    //                  decoder_model_present_for_this_op[i] = 0
    //              }
    //              if (initial_display_delay_present_flag) {
    //                  initial_display_delay_present_for_this_op[i]            f(1)
    //                  if (initial_display_delay_present_for_this_op[i]) {
    //                      initial_display_delay_minus_1[i]                    f(4)
    //                  }
    //              }
    //          }
    //      }
    }
    //      operatingPoint = choose_operating_point()
    //      OperatingPointIdc = operating_point_idc[operatingPoint]
    //      frame_width_bits_minus_1                                            f(4)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.frame_width_bits_minus1, 4);
    //      frame_height_bits_minus_1                                           f(4)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.frame_height_bits_minus1, 4);
    //      n = frame_width_bits_minus_1 + 1
    //      max_frame_width_minus_1                                             f(n)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.max_frame_width_minus1, sequenceHeaderParams.frame_width_bits_minus1 + 1);
    //      n = frame_height_bits_minus_1 + 1
    //      max_frame_height_minus_1                                            f(n)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.max_frame_height_minus1, sequenceHeaderParams.frame_height_bits_minus1 + 1);
    //      if (reduced_still_picture_header)
    //          frame_id_numbers_present_flag = 0
    //      else
    //          frame_id_numbers_present_flag                                   f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.frame_id_numbers_present_flag, 1);
    //      if (frame_id_numbers_present_flag) {
    if (sequenceHeaderParams.frame_id_numbers_present_flag)
    {
    //          delta_frame_id_length_minus_2                                   f(4)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.delta_frame_id_length_minus2, 4);
    //          additional_frame_id_length_minus_1                              f(3)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.additional_frame_id_length_minus1, 3);
    //      }
    }
    //      use_128x128_superblock                                              f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      enable_filter_intra                                                 f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      enable_intra_edge_filter                                            f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      if (reduced_still_picture_header) {
    //          enable_interintra_compound = 0
    //          enable_masked_compound = 0
    //          enable_warped_motion = 0
    //          enable_dual_filter = 0
    //          enable_order_hint = 0
    //          enable_jnt_comp = 0
    //          enable_ref_frame_mvs = 0
    //          seq_force_screen_content_tools = SELECT_SCREEN_CONTENT_TOOLS
    //          seq_force_integer_mv = SELECT_INTEGER_MV
    //          OrderHintBits = 0
    //      }
    //      else {
    //          enable_interintra_compound                                      f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //          enable_masked_compound                                          f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //          enable_warped_motion                                            f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //          enable_dual_filter                                              f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //          enable_order_hint                                               f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.enable_order_hint ? 1 : 0, 1);
    //          if (enable_order_hint) {
    if (sequenceHeaderParams.enable_order_hint)
    {
    //              enable_jnt_comp                                             f(1)
        entropyEncoder.CodeFixedBits(0, 1);
    //              enable_ref_frame_mvs                                        f(1)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.enable_ref_frame_mvs ? 1 : 0, 1);
    //          }
    }
    //          else {
    //              enable_jnt_comp = 0
    //              enable_ref_frame_mvs = 0
    //          }
    //          seq_choose_screen_content_tools                                 f(1)
    entropyEncoder.CodeFixedBits((sequenceHeaderParams.force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE) ? 0 : 1, 1);
    //          if (seq_choose_screen_content_tools) {
    //              seq_force_screen_content_tools = SELECT_SCREEN_CONTENT_TOOLS
    //          }
    //          else {
    if ((sequenceHeaderParams.force_screen_content_tools == MMLIB_ENC_AV1_FORCE_SCREEN_CONTENT_TOOLS_DISABLE))
    {
    //              seq_force_screen_content_tools                              f(1)
        entropyEncoder.CodeFixedBits(0, 1);
    //          }
    }
    //          if (seq_force_screen_content_tools > 0) {
    else
    {
    //              seq_choose_integer_mv                                       f(1)
        entropyEncoder.CodeFixedBits(1, 1);
    //              if (seq_choose_integer_mv) {
    //                  seq_force_integer_mv = SELECT_INTEGER_MV
    //              }
    //              else {
    //                  seq_force_integer_mv                                    f(1)
    //              }
    //          }
    //          else {
    //              seq_force_integer_mv = SELECT_INTEGER_MV
    //          }
    }
    //          if (enable_order_hint) {
    if(sequenceHeaderParams.enable_order_hint)
    {
    //              order_hint_bits_minus_1                                     f(3)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.order_hint_bits_minus1, 3);
    //              OrderHintBits = order_hint_bits_minus_1 + 1
    //          }
    }
    //          else {
    //              OrderHintBits = 0
    //          }
    //      }
    //      enable_superres                                                     f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      enable_cdef                                                         f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.enable_cdef ? 1 : 0, 1);
    //      enable_restoration                                                  f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      color_config() {
    //          high_bitdepth                                                   f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.bit_depth == MMLIB_BIT_DEPTH_10 ? 1 : 0, 1);
    ASSERT_MESSAGE(sequenceHeaderParams.profile == MMLIB_ENC_AV1_PROFILE_MAIN || sequenceHeaderParams.profile == MMLIB_ENC_AV1_PROFILE_HIGH, L"Professional profile is not supported.");
    //          if (seq_profile == 2 && high_bitdepth) {
    //              twelve_bit                                                  f(1)
    //              BitDepth = twelve_bit ? 12 : 10
    //          }
    //          else if (seq_profile <= 2) {
    //              BitDepth = high_bitdepth ? 10 : 8
    //          }
    //          if (seq_profile == 1) {
    //              mono_chrome = 0
    //          }
    //          else {
    //              mono_chrome                                                 f(1)
    if (sequenceHeaderParams.profile != MMLIB_ENC_AV1_PROFILE_HIGH)
    {
        entropyEncoder.CodeFixedBits(0, 1);
    }
    //          }
    //          NumPlanes = mono_chrome ? 1 : 3
    //          color_description_present_flag                                  f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.code_color_descriptions ? 1 : 0, 1);
    //          if (color_description_present_flag) {
    if(sequenceHeaderParams.code_color_descriptions)
    {
    //              color_primaries                                             f(8)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.color_primaries, 8);
    //              transfer_characteristics                                    f(8)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.transfer_characteristics, 8);
    //              matrix_coefficients                                         f(8)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.matrix_coefficients, 8);
    //          }
    }
    //          else {
    //              color_primaries = CP_UNSPECIFIED
    //              transfer_characteristics = TC_UNSPECIFIED
    //              matrix_coefficients = MC_UNSPECIFIED
    //          }
    //          if (mono_chrome) {
    //              color_range                                                 f(1)
    //              subsampling_x = 1
    //              subsampling_y = 1
    //              chroma_sample_position = CSP_UNKNOWN
    //              separate_uv_delta_q = 0
    //              return
    //          }
    //          else if (color_primaries == CP_BT_709 &&
    //                  transfer_characteristics == TC_SRGB &&
    //                  matrix_coefficients == MC_IDENTITY) {
    //              color_range = 1
    //              subsampling_x = 0
    //              subsampling_y = 0
    //          }
    //          else {
    //              color_range                                                 f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.color_range, 1);
    //              if (seq_profile == 0) {
    //                  subsampling_x = 1
    //                  subsampling_y = 1
    //              }
    //              else if (seq_profile == 1) {
    //                  subsampling_x = 0
    //                  subsampling_y = 0
    //              }
    //              else {
    //                  if (BitDepth == 12) {
    //                      subsampling_x                                       f(1)
    //                      if (subsampling_x)
    //                          subsampling_y                                   f(1)
    //                      else
    //                          subsampling_y = 0
    //                  }
    //                  else {
    //                      subsampling_x = 1
    //                      subsampling_y = 0
    //                  }
    //              }
    //              if (subsampling_x && subsampling_y) {
    if (sequenceHeaderParams.profile == MMLIB_ENC_AV1_PROFILE_MAIN)
    {
    //                  chroma_sample_position                                  f(2)
        entropyEncoder.CodeFixedBits(sequenceHeaderParams.chroma_sample_position, 2);
    //              }
    }
    //          }
    //          separate_uv_delta_q                                             f(1)
    entropyEncoder.CodeFixedBits(sequenceHeaderParams.separate_uv_delta_q ? 1 : 0, 1);
    //      }
    //      film_grain_params_present                                           f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //  }

    // trailing_one_bit
    entropyEncoder.CodeFixedBits(1, 1);
    entropyEncoder.ByteAlign();

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    // Write the obu_size which starts from second byte with size of two bytes.
    EncEntropyByteOutput obuSizeOutput(m_pClientSettings, pBuffer + ObuSizeOffset, 2);
    EncEntropyEncoder obuSizeEncoder(m_pClientSettings, &obuSizeOutput);
    obuSizeEncoder.SetEmulationPrevention(false);
    obuSizeEncoder.CodeLeb128(*pSize - (ObuSizeOffset + ObuSizeBytes), true, ObuSizeBytes);
    entropyEncoder.Flush();
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncodeHdrColorLightLevel
*
*   @brief
*       Encode HDR color light level
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1HeaderEncoder::EncodeHdrColorLightLevel(
    const mmlib_enc_av1_hdr_content_light_level_param& hdrContentLightLevelParam,
    uint8*                                             pBuffer,
    uint32*                                            pSize
)
{
    constexpr uint32 METADATA_TYPE_HDR_CLL = 1;

    EncEntropyByteOutput metadataOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &metadataOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //  obu_header() {                                                          Type
    //      obu_forbidden_bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_type                                                            f(4)
    entropyEncoder.CodeFixedBits(ObuMetadata, 4);
    //      obu_extension_flag                                                  f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_has_size_field                                                  f(1)
    entropyEncoder.CodeFixedBits(1, 1);
    //      obu_reserved_1bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      if (obu_extension_flag == 1)
    //          obu_extension_header()
    //  }
    //  if (obu_has_size_field) {
    //      obu_size                                                            leb128()
    entropyEncoder.CodeFixedBits(0, ObuSizeBytes * BitsPerByte);        // We keep space for obu_size here.
    //  }
    //  else {
    //      obu_size = sz - 1 - obu_extension_flag
    //  }

    //  metadata_obu() {                                                        Type
    //      metadata_type                                                       leb128()
    entropyEncoder.CodeLeb128(METADATA_TYPE_HDR_CLL, true, MetadataTypeBytes);
    //      if (metadata_type == METADATA_TYPE_ITUT_T35)
    //          metadata_itut_t35()
    //      else if (metadata_type == METADATA_TYPE_HDR_CLL)
    //          metadata_hdr_cll() {
    //              max_cll                                                     f(16)
    entropyEncoder.CodeFixedBits(hdrContentLightLevelParam.max_content_light_level, 16);
    //              max_fall                                                    f(16)
    entropyEncoder.CodeFixedBits(hdrContentLightLevelParam.max_frame_average_light_level, 16);
    //          }

    // trailing_one_bit
    entropyEncoder.CodeFixedBits(1, 1);
    entropyEncoder.ByteAlign();

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    // Write the obu_size which starts from second byte with size of two bytes.
    EncEntropyByteOutput obuSizeOutput(m_pClientSettings, pBuffer + ObuSizeOffset, 2);
    EncEntropyEncoder obuSizeEncoder(m_pClientSettings ,&obuSizeOutput);
    obuSizeEncoder.SetEmulationPrevention(false);
    obuSizeEncoder.CodeLeb128(*pSize - (ObuSizeOffset + ObuSizeBytes), true, ObuSizeBytes);
    entropyEncoder.Flush();
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncodeHdrMasteringDisplayColorVolume
*
*   @brief
*       Encode HDR mastering display color volume
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1HeaderEncoder::EncodeHdrMasteringDisplayColorVolume(
    const mmlib_enc_av1_hdr_mastering_display_colour_volume_param& hdrDisplayColourVolumeParam,
    uint8*                                                         pBuffer,
    uint32*                                                        pSize
)
{
    constexpr uint32 METADATA_TYPE_HDR_MDCV = 2;

    EncEntropyByteOutput metadataOutputByte(m_pClientSettings, pBuffer, *pSize);
    EncEntropyEncoder entropyEncoder(m_pClientSettings, &metadataOutputByte);

    entropyEncoder.SetEmulationPrevention(false);

    //  obu_header() {                                                          Type
    //      obu_forbidden_bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_type                                                            f(4)
    entropyEncoder.CodeFixedBits(ObuMetadata, 4);
    //      obu_extension_flag                                                  f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      obu_has_size_field                                                  f(1)
    entropyEncoder.CodeFixedBits(1, 1);
    //      obu_reserved_1bit                                                   f(1)
    entropyEncoder.CodeFixedBits(0, 1);
    //      if (obu_extension_flag == 1)
    //          obu_extension_header()
    //  }
    //  if (obu_has_size_field) {
    //      obu_size                                                            leb128()
    entropyEncoder.CodeFixedBits(0, ObuSizeBytes * BitsPerByte);        // We keep space for obu_size here.
    //  }
    //  else {
    //      obu_size = sz - 1 - obu_extension_flag
    //  }

    //  metadata_obu() {                                                        Type
    //      metadata_type                                                       leb128()
    entropyEncoder.CodeLeb128(METADATA_TYPE_HDR_MDCV, true, MetadataTypeBytes);
    //      if (metadata_type == METADATA_TYPE_ITUT_T35)
    //          metadata_itut_t35()
    //      else if (metadata_type == METADATA_TYPE_HDR_CLL)
    //          metadata_hdr_cll()
    //      else if (metadata_type == METADATA_TYPE_HDR_MDCV)
    //          metadata_hdr_mdcv() {
    //              for (i = 0; i < 3; i++) {
    for (uint32 i = 0; i < NumColourPrimaries; i++)
    {
    //                  primary_chromaticity_x[i]                               f(16)
        entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.primary_chromaticity_x[i], 16);
    //                  primary_chromaticity_y[i]                               f(16)
        entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.primary_chromaticity_y[i], 16);
    //              }
    }
    //              white_point_chromaticity_x                                  f(16)
    entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.white_point_chromaticity_x, 16);
    //              white_point_chromaticity_y                                  f(16)
    entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.white_point_chromaticity_y, 16);
    //              luminance_max                                               f(32)
    entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.luminance_max, 32);
    //              luminance_min                                               f(32)
    entropyEncoder.CodeFixedBits(hdrDisplayColourVolumeParam.luminance_min, 32);
    //          }

    // trailing_one_bit
    entropyEncoder.CodeFixedBits(1, 1);
    entropyEncoder.ByteAlign();

    entropyEncoder.Flush();

    *pSize = AlignValue(entropyEncoder.GetBitsOutput(), BitsPerByte) / BitsPerByte;

    // Write the obu_size which starts from second byte with size of two bytes.
    EncEntropyByteOutput obuSizeOutput(m_pClientSettings, pBuffer + ObuSizeOffset, 2);
    EncEntropyEncoder obuSizeEncoder(m_pClientSettings, &obuSizeOutput);
    obuSizeEncoder.SetEmulationPrevention(false);
    obuSizeEncoder.CodeLeb128(*pSize - (ObuSizeOffset + ObuSizeBytes), true, ObuSizeBytes);
    entropyEncoder.Flush();
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncodeDeltaQuantizer
*
*   @brief
*       Encode Delta quantizer (i.e. read_delta_q)
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1HeaderEncoder::EncodeDeltaQuantizer(
    EncAv1ObuEntropyEncoder &entropyEncoder,            ///< [in] Entropy encoder instance
    int32                    deltaQ                     ///< [in] Delta Quantizer value
)
{
    //          read_delta_q() {                                                  Type
    //              delta_coded                                                   f(1)
    entropyEncoder.CodeFixedBits(deltaQ != 0? 1 : 0, 1);
    //              if (delta_coded) {
    //                  delta_q                                                   su(1 + 6)
    if (deltaQ != 0)
    {
        entropyEncoder.CodeFixedBits(deltaQ, 7);
    }
    //              } else {
    //                  delta_q = 0
    //              }
    //              return delta_q
    //          }
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::EncodeSkipModeParams
*
*   @brief
*       Encode Skip mode params
*
*   @return
*       None
*
***************************************************************************************************
*/
void EncAv1HeaderEncoder::EncodeSkipModeParams(
    EncAv1ObuEntropyEncoder&                    entropyEncoder,         ///< [in] Entropy encoder instance
    const mmlib_enc_av1_sequence_header_param&  sequenceHeaderParams,   ///< [in] sequence header params
    const FrameLevelParams&                     frameLevelParams,       ///< [in] frame level params
    bool                                        frameIsIntra,           ///< [in] FrameIsIntra
    uint8                                       referenceSelect         ///< [in] reference_select
)
{
    const mmlib_enc_av1_uncompressed_header_param* pHeader = frameLevelParams.p_uncompressed_header_param;
    uint32 skipModeFrames[Av1NumSkipModeFrames] = {};
    bool skipModeAllowed = GetSkipModeFrames(frameIsIntra,
                                             referenceSelect != 0,
                                             sequenceHeaderParams.enable_order_hint,
                                             sequenceHeaderParams.order_hint_bits_minus1 + 1,
                                             pHeader->order_hint,
                                             pHeader->ref_frame_idx,
                                             pHeader->ref_order_hint,
                                             skipModeFrames);

    //          if (skipModeAllowed) {
    //              skip_mode_present f(1)
    if (skipModeAllowed)
    {
        entropyEncoder.CodeFixedBits(pHeader->skip_mode_present, 1);
    }
    //          } else {
    //              skip_mode_present = 0
    //          }
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::GetRelativeDist
*
*   @brief
*       Signed distance between two order hints, per AV1 spec get_relative_dist()
*
*   @return
*       int32
*
***************************************************************************************************
*/
int32 EncAv1HeaderEncoder::GetRelativeDist(
    uint32 orderHintBits,       ///< [in] OrderHintBits
    uint32 a,                   ///< [in] order hint a
    uint32 b                    ///< [in] order hint b
)
{
    uint32 diff = a - b;
    uint32 m = 1u << (orderHintBits - 1);
    return static_cast<int32>(diff & (m - 1)) - static_cast<int32>(diff & m);
}

/**
***************************************************************************************************
*   EncAv1HeaderEncoder::GetSkipModeFrames
*
*   @brief
*       Derive skipModeAllowed and SkipModeFrame[] per AV1 spec 5.9.22 skip_mode_params().
*       SkipModeFrame[] entries are reference indices (mmlib_enc_av1_reference_frame, i.e. LAST = 0).
*
*   @return
*       true if skip mode is allowed for the frame, in which case pSkipModeFrames is filled.
*
***************************************************************************************************
*/
bool EncAv1HeaderEncoder::GetSkipModeFrames(
    bool          frameIsIntra,       ///< [in] FrameIsIntra
    bool          referenceSelect,    ///< [in] reference_select
    bool          enableOrderHint,    ///< [in] enable_order_hint
    uint32        orderHintBits,      ///< [in] OrderHintBits
    uint32        orderHint,          ///< [in] OrderHint of the current frame
    const uint32* pRefFrameIdx,       ///< [in] ref_frame_idx[REFS_PER_FRAME]
    const uint32* pRefOrderHint,      ///< [in] RefOrderHint[NUM_REF_FRAMES]
    uint32*       pSkipModeFrames     ///< [out] SkipModeFrame[2]
)
{
    if (frameIsIntra || !referenceSelect || !enableOrderHint)
    {
        return false;
    }

    constexpr uint32 NumRefsPerFrame = MMLIB_ENC_AV1_REFERENCE_FRAME_MAX;
    int32  forwardIdx = -1;
    int32  backwardIdx = -1;
    uint32 forwardHint = 0;
    uint32 backwardHint = 0;

    // ref_frame_idx[i] is coded as f(3); use the coded value so the derivation matches the bitstream
    constexpr uint32 RefFrameIdxMask = MMLIB_ENC_AV1_NUM_REF_FRAMES - 1;
    static_assert((MMLIB_ENC_AV1_NUM_REF_FRAMES & RefFrameIdxMask) == 0, "NUM_REF_FRAMES must be a power of two");

    for (uint32 i = 0; i < NumRefsPerFrame; i++)
    {
        uint32 refHint = pRefOrderHint[pRefFrameIdx[i] & RefFrameIdxMask];
        int32  dist = GetRelativeDist(orderHintBits, refHint, orderHint);
        if (dist < 0)
        {
            if ((forwardIdx < 0) || (GetRelativeDist(orderHintBits, refHint, forwardHint) > 0))
            {
                forwardIdx = static_cast<int32>(i);
                forwardHint = refHint;
            }
        }
        else if (dist > 0)
        {
            if ((backwardIdx < 0) || (GetRelativeDist(orderHintBits, refHint, backwardHint) < 0))
            {
                backwardIdx = static_cast<int32>(i);
                backwardHint = refHint;
            }
        }
    }

    // SkipModeFrame[] holds reference indices (LAST = 0), i.e. the spec's value minus LAST_FRAME
    bool skipModeAllowed = false;

    //  if (forwardIdx < 0) {
    //      skipModeAllowed = 0
    if (forwardIdx < 0)
    {
        skipModeAllowed = false;
    }
    //  } else if (backwardIdx >= 0) {
    //      skipModeAllowed = 1
    //      SkipModeFrame[0] = LAST_FRAME + Min(forwardIdx, backwardIdx)
    //      SkipModeFrame[1] = LAST_FRAME + Max(forwardIdx, backwardIdx)
    else if (backwardIdx >= 0)
    {
        skipModeAllowed = true;
        pSkipModeFrames[0] = static_cast<uint32>(Min(forwardIdx, backwardIdx));
        pSkipModeFrames[1] = static_cast<uint32>(Max(forwardIdx, backwardIdx));
    }
    //  } else {
    else
    {
        //  secondForwardIdx = -1
        //  for (i = 0; i < REFS_PER_FRAME; i++) {
        //      refHint = RefOrderHint[ref_frame_idx[i]]
        //      if (get_relative_dist(refHint, forwardHint) < 0) {
        //          if (secondForwardIdx < 0 || get_relative_dist(refHint, secondForwardHint) > 0) {
        //              secondForwardIdx = i
        //              secondForwardHint = refHint
        //          }
        //      }
        //  }
        int32  secondForwardIdx = -1;
        uint32 secondForwardHint = 0;
        for (uint32 i = 0; i < NumRefsPerFrame; i++)
        {
            uint32 refHint = pRefOrderHint[pRefFrameIdx[i] & RefFrameIdxMask];
            if (GetRelativeDist(orderHintBits, refHint, forwardHint) < 0)
            {
                if ((secondForwardIdx < 0) || (GetRelativeDist(orderHintBits, refHint, secondForwardHint) > 0))
                {
                    secondForwardIdx = static_cast<int32>(i);
                    secondForwardHint = refHint;
                }
            }
        }

        //  if (secondForwardIdx < 0) {
        //      skipModeAllowed = 0
        if (secondForwardIdx < 0)
        {
            skipModeAllowed = false;
        }
        //  } else {
        //      skipModeAllowed = 1
        //      SkipModeFrame[0] = LAST_FRAME + Min(forwardIdx, secondForwardIdx)
        //      SkipModeFrame[1] = LAST_FRAME + Max(forwardIdx, secondForwardIdx)
        //  }
        else
        {
            skipModeAllowed = true;
            pSkipModeFrames[0] = static_cast<uint32>(Min(forwardIdx, secondForwardIdx));
            pSkipModeFrames[1] = static_cast<uint32>(Max(forwardIdx, secondForwardIdx));
        }
    }
    //  }

    return skipModeAllowed;
}

void EncAv1HeaderEncoder::EncodeObuHeader(
    EncEntropyEncoder& entropyEncoder,
    uint32             obuType,
    bool               obuExtensionFlag,
    uint32             temporalId,
    uint32             obuSizeFieldInBytes,
    uint32*            pSizeOffset
)
{
    entropyEncoder.SetEmulationPrevention(false);
    entropyEncoder.CodeFixedBits(0, 1); // obu_forbidden_bit
    entropyEncoder.CodeFixedBits(obuType, 4); // obu_type
    entropyEncoder.CodeFixedBits(obuExtensionFlag ? 1 : 0, 1); // obu_extension_flag
    entropyEncoder.CodeFixedBits(1, 1); // obu_has_size_field
    entropyEncoder.CodeFixedBits(0, 1); // obu_reserved_1bit
    if (obuExtensionFlag)
    {
        entropyEncoder.CodeFixedBits(temporalId, 3); // temporal_id
        entropyEncoder.CodeFixedBits(0, 2); // spatial_id
        entropyEncoder.CodeFixedBits(0, 3); // extension_header_reserved_3bits
    }
    entropyEncoder.CodeFixedBits(0, obuSizeFieldInBytes * 8); // obu_size (placeholder)

    if (pSizeOffset)
    {
        *pSizeOffset = obuExtensionFlag ? 2 : 1;
    }
}
