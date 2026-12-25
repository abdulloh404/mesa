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

if with_tests
  test(
    'etnaviv_blit_tests',
    executable(
      'etnaviv_blit_tests',
      files('tests/blit-test.cpp'),
      gnu_symbol_visibility : 'hidden',
      include_directories: [
        inc_etnaviv,
      ],
      dependencies: [idep_gtest, idep_mesautil, idep_etna_common],
      link_with : [libetnaviv_blit],
    ),
    suite : ['etnaviv'],
    protocol : 'gtest',
  )
endif
