/*
 * Copyright 2026 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

// This is the interface defines for NVE MMLIB encoder
#ifndef _MMLIB_NVE_ENC_H
#define _MMLIB_NVE_ENC_H

#include "mmlib.h"
#include "mmlib_encode.h"

bool mmlib_api_entry mmlib_nve_enc_is_operation_supported(const mmlib_handle engine_context_obj,            // in: Engine context object
    mmlib_enc_operation operation);                                                                         // in: Encode operation

mmlib_status mmlib_api_entry mmlib_nve_enc_query_caps(const mmlib_handle engine_context_obj,                // in: Engine context object
    const mmlib_enc_query_caps_input* p_input,                                                              // in: Query caps input
    mmlib_enc_query_caps_output* p_output);                                                                 // in/out: Query caps output

mmlib_status mmlib_api_entry mmlib_nve_enc_query_encode_context_sizes(const mmlib_handle engine_context_obj,// in: Engine context object
    const mmlib_enc_query_encode_context_sizes_input* p_input,                                              // in: Query encode context sizes input
    mmlib_enc_query_encode_context_sizes_output* p_output);                                                 // out: Query encode context sizes output

mmlib_status mmlib_api_entry mmlib_nve_enc_get_color_format_conversion_metadata(const mmlib_handle engine_context_obj,  // in: Engine context object
    mmlib_enc_get_color_format_conversion_metadata_output* p_output);                                                   // out: Get color format conversion metadata output

mmlib_status mmlib_api_entry mmlib_nve_enc_build_resolve_encoder_metadata_command(const mmlib_handle engine_context_obj,    // in: Engine context object
    const mmlib_enc_build_resolve_encoder_metadata_command_input* p_input,                                                  // in: Build resolve encoder metadata command input
    mmlib_enc_build_resolve_encoder_metadata_command_output* p_output);                                                     // in/out: Build resolve encoder metadata command output

mmlib_status mmlib_api_entry mmlib_nve_enc_build_copy_error_code_command(const mmlib_handle engine_context_obj, // in: Engine context object
    const mmlib_enc_build_copy_error_code_command_input* p_input,                                               // in: Build copy error code command input
    mmlib_enc_build_copy_error_code_command_output* p_output);                                                  // in/out: Build copy error code command output

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_create_encoder(const mmlib_handle engine_context_obj,        // in: Engine context object
    const mmlib_enc_avc_create_encoder_input* p_input,                                                      // in: Create AVC encoder input
    mmlib_enc_avc_create_encoder_output* p_output);                                                         // out: Create AVC encoder output

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_destroy_encoder(const mmlib_handle engine_context_obj,       // in: Engine context object
    mmlib_handle encoder_obj);                                                                              // in: AVC encoder object

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_code_header(const mmlib_handle engine_context_obj,           // in: Engine context object
    mmlib_enc_avc_code_header_input* p_input,                                                               // in: AVC code header input
    mmlib_enc_avc_code_header_output* p_output);                                                            // in/out: AVC code header output

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_build_rate_quality_init_command(const mmlib_handle encoder_obj,  // in: AVC encoder object
    mmlib_enc_avc_build_rate_quality_init_command_input* p_input,                                               // in: Build AVC rate quality init command input
    mmlib_enc_avc_build_rate_quality_init_command_output* p_output);                                            // in/out: Build AVC rate quality init command output

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_build_encode_command(const mmlib_handle encoder_obj,         // in: AVC encoder object
    mmlib_enc_avc_build_encode_command_input* p_input,                                                      // in: Build AVC encode command input
    mmlib_enc_avc_build_encode_command_output* p_output);                                                   // in/out: Build AVC encode command output

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_initialize_feedback_buffer(const mmlib_hw_info* p_hw_info,    // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the AVC feedback buffer
    uint32 num_feedback_slots);                                                                             // in: Number of feedback slots

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_read_feedback_write_index(const mmlib_hw_info* p_hw_info,     // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the AVC feedback buffer
    uint32 num_feedback_slots,                                                                              // in: Number of feedback slots
    uint32* p_feedback_write_index);                                                                        // out: Pointer to the AVC feedback write index

mmlib_status mmlib_api_entry mmlib_nve_enc_avc_read_feedback(
    const mmlib_enc_avc_read_feedback_input* p_input,                                                       // in: Read AVC feedback input
    mmlib_enc_avc_read_feedback_output* p_output);                                                          // out: Read AVC feedback output

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_create_encoder(const mmlib_handle engine_context_obj,       // in: Engine context object
    const mmlib_enc_hevc_create_encoder_input* p_input,                                                     // in: Create HEVC encoder input
    mmlib_enc_hevc_create_encoder_output* p_output);                                                        // out: Create HEVC encoder output

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_destroy_encoder(const mmlib_handle engine_context_obj,      // in: Engine context object
    mmlib_handle encoder_obj);                                                                              // in: HEVC encoder object

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_code_header(const mmlib_handle engine_context_obj,          // in: Engine context object
    mmlib_enc_hevc_code_header_input* p_input,                                                              // in: HEVC code header input
    mmlib_enc_hevc_code_header_output* p_output);                                                           // in/out: HEVC code header output

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_build_rate_quality_init_command(const mmlib_handle encoder_obj, // in: HEVC encoder object
    mmlib_enc_hevc_build_rate_quality_init_command_input* p_input,                                              // in: Build HEVC rate quality init command input
    mmlib_enc_hevc_build_rate_quality_init_command_output* p_output);                                           // in/out: Build HEVC rate quality init command output

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_build_encode_command(const mmlib_handle encoder_obj,        // in: HEVC encoder object
    mmlib_enc_hevc_build_encode_command_input* p_input,                                                     // in: Build HEVC encode command input
    mmlib_enc_hevc_build_encode_command_output* p_output);                                                  // in/out: Build HEVC encode command output

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_initialize_feedback_buffer(const mmlib_hw_info* p_hw_info,   // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the HEVC feedback buffer
    uint32 num_feedback_slots);                                                                             // in: Number of feedback slots

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_read_feedback_write_index(const mmlib_hw_info* p_hw_info,    // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the HEVC feedback buffer
    uint32 num_feedback_slots,                                                                              // in: Number of feedback slots
    uint32* p_feedback_write_index);                                                                        // out: Pointer to the HEVC feedback write index

mmlib_status mmlib_api_entry mmlib_nve_enc_hevc_read_feedback(
    const mmlib_enc_hevc_read_feedback_input* p_input,                                                      // in: Read HEVC feedback input
    mmlib_enc_hevc_read_feedback_output* p_output);                                                         // out: Read HEVC feedback output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_query_tile_configuration(const mmlib_handle engine_context_obj,  // in: Engine context object
    mmlib_enc_av1_query_tile_configuration_input* p_input,                                                      // in: Query tile configuration input
    mmlib_enc_av1_query_tile_configuration_output* p_output);                                                   // out: Query tile configuration output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_get_cdf_default_table_data(const mmlib_handle engine_context_obj,    // in: Engine context object
    uint32* p_data_size,                                                                                            // out: Pointer to retrieve the size of the CDF default table data
    const void** pp_data);                                                                                          // out: Pointer to retrieve the pointer to the CDF default table data

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_create_encoder(const mmlib_handle engine_context_obj,        // in: Engine context object
    const mmlib_enc_av1_create_encoder_input* p_input,                                                      // in: Create AV1 encoder input
    mmlib_enc_av1_create_encoder_output* p_output);                                                         // out: Create AV1 encoder output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_destroy_encoder(const mmlib_handle engine_context_obj,       // in: Engine context object
    mmlib_handle encoder_obj);                                                                              // in: AV1 encoder object

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_code_header(const mmlib_handle engine_context_obj,           // in: Engine context object
    mmlib_enc_av1_code_header_input* p_input,                                                               // in: AV1 code header input
    mmlib_enc_av1_code_header_output* p_output);                                                            // in/out: AV1 code header output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_build_rate_quality_init_command(const mmlib_handle encoder_obj,  // in: AV1 encoder object
    mmlib_enc_av1_build_rate_quality_init_command_input* p_input,                                               // in: Build AV1 rate quality init command input
    mmlib_enc_av1_build_rate_quality_init_command_output* p_output);                                            // in/out: Build AV1 rate quality init command output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_build_encode_command(const mmlib_handle encoder_obj,         // in: AV1 encoder object
    mmlib_enc_av1_build_encode_command_input* p_input,                                                      // in: Build AV1 encode command input
    mmlib_enc_av1_build_encode_command_output* p_output);                                                   // in/out: Build AV1 encode command output

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_initialize_feedback_buffer(const mmlib_hw_info* p_hw_info,    // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the AV1 feedback buffer
    uint32 num_feedback_slots);                                                                             // in: Number of feedback slots

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_read_feedback_write_index(const mmlib_hw_info* p_hw_info,     // in: Hardware info for routing
    void* p_feedback_buffer,                                                                                // in: Pointer to the AV1 feedback buffer
    uint32 num_feedback_slots,                                                                              // in: Number of feedback slots
    uint32* p_feedback_write_index);                                                                        // out: Pointer to the AV1 feedback write index

mmlib_status mmlib_api_entry mmlib_nve_enc_av1_read_feedback(
    const mmlib_enc_av1_read_feedback_input* p_input,                                                       // in: Read AV1 feedback input
    mmlib_enc_av1_read_feedback_output* p_output);                                                          // out: Read AV1 feedback output

#endif
