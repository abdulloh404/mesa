# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT

files_thames = files(
  'codegen/thames_add.c',
  'codegen/thames_coefs.c',
  'codegen/thames_conv_coefs.c',
  'codegen/thames_conv_config.c',
  'codegen/thames_conv_emit.c',
  'codegen/thames_conv_schedule.c',
  'codegen/thames_conv_walk.c',
  'codegen/thames_dw_coefs.c',
  'codegen/thames_dw_config.c',
  'codegen/thames_dw_emit.c',
  'codegen/thames_dw_schedule.c',
  'codegen/thames_dw_walk.c',
  'codegen/thames_graph.c',
  'codegen/thames_nchw.c',
  'codegen/thames_nchw_rgb.c',
  'codegen/thames_transfer_emit.c',
  'codegen/thames_units.c',
  'thames_arena.c',
  'thames_device.c',
  'thames_fault.c',
  'thames_lower.c',
  'thames_ml.c',
  'thames_transfer.c',
)

libthames = static_library(
  'thames',
  [files_thames, c7x_encoder[1]],
  include_directories : [
    inc_gallium_aux, inc_gallium, inc_include, inc_src,
    include_directories('../../../thames'),
    include_directories('../../../thames/asm'),
  ],
  gnu_symbol_visibility : 'hidden',
  dependencies : [idep_mesautil, dep_libdrm],
)

driver_thames = declare_dependency(
  compile_args : '-DGALLIUM_THAMES',
  link_with : [libthameswinsys, libthames, libthames_asm]
)
