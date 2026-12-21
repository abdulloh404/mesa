# Copyright © 2026 Mesa contributors
# SPDX-License-Identifier: MIT

files_libptx = files(
  'ptx.h',
  'ptx_private.h',
  'ptx_fatbin.c',
  'ptx_lexer.c',
  'ptx_parser.c',
  'ptx_debug.c',
  'ptx_to_nir.c',
  'ptx_to_nir_alu.c',
  'ptx_to_nir_mma.c',
)

libptx = static_library(
  'ptx',
  files_libptx,
  include_directories : [inc_include, inc_src],
  c_args : [c_msvc_compat_args, no_override_init_args],
  gnu_symbol_visibility : 'hidden',
  dependencies : [idep_nir, idep_mesautil, dep_zstd, dep_lz4],
  build_by_default : false,
)

idep_ptx = declare_dependency(
  dependencies : [idep_nir, idep_mesautil],
  link_with : libptx,
  include_directories : include_directories('.'),
)

ptx2nir = executable(
  'ptx2nir',
  files('ptx2nir.c'),
  dependencies : [dep_m, idep_ptx, idep_mesautil],
  include_directories : [inc_include, inc_src],
  c_args : [c_msvc_compat_args, no_override_init_args],
  gnu_symbol_visibility : 'hidden',
  build_by_default : with_tools.contains('nir'),
  install : with_tools.contains('nir'),
)

if with_tests
  test(
    'ptx_tests',
    executable(
      'ptx_tests',
      files('tests/ptx_tests.cpp'),
      cpp_args : [cpp_msvc_compat_args],
      gnu_symbol_visibility : 'hidden',
      include_directories : [inc_include, inc_src],
      dependencies : [dep_thread, idep_gtest, idep_ptx, idep_nir, idep_mesautil, dep_zstd, dep_lz4],
    ),
    suite : ['compiler', 'ptx'],
    protocol : 'gtest',
    timeout : 120,
  )
endif
