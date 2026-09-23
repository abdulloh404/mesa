# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT

libthameswinsys = static_library(
  'thameswinsys',
  files('thames_drm_winsys.c'),
  include_directories : [
    inc_src, inc_include,
    inc_gallium, inc_gallium_aux, inc_gallium_drivers,
  ],
  gnu_symbol_visibility : 'hidden',
  dependencies: [dep_libdrm, idep_mesautil],
)
