# Copyright © 2026 Igalia, S.L.
# SPDX-License-Identifier: MIT

nir_optest_cases_c = custom_target(
  'nir_optest_cases.c',
  input : 'nir_optest_cases.py',
  output : 'nir_optest_cases.c',
  command : [prog_python, '@INPUT@', '--out', '@OUTPUT@'],
  depend_files : files('../nir_opcodes.py'),
)

libnir_optest = static_library(
  'nir_optest',
  ['nir_optest.c', 'nir_optest_gtest.cpp', nir_optest_cases_c],
  include_directories : [inc_include, inc_src],
  dependencies : [idep_nir, idep_mesautil, idep_gtest],
  c_args : [no_override_init_args],
  gnu_symbol_visibility : 'hidden',
  build_by_default : false,
)

idep_nir_optest = declare_dependency(
  link_with : libnir_optest,
  include_directories : include_directories('.'),
  dependencies : [idep_nir, idep_gtest],
)
