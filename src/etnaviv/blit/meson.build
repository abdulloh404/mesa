# Copyright © 2026 Igalia S.L.
# SPDX-License-Identifier: MIT

libetnaviv_blit = static_library(
  'libetnaviv_blit',
  files(
    'etna_blit.h',
    'etna_blt.c',
    'etna_blt.h',
    'etna_rs.c',
    'etna_rs.h',
  ),
  include_directories: [
    inc_etnaviv,
  ],
  dependencies: [idep_mesautil, idep_etna_common],
  gnu_symbol_visibility : 'hidden',
  build_by_default : false,
)
