# Copyright © 2025 Karol Herbst
# SPDX-License-Identifier: MIT

subdir('compiler')

files_libnocl = files(
  'nocl_nir.c',
  'nocl_pipe.c',
  'nocl_private.h',
)

nocl_nir_algebraic_c = custom_target(
  'nocl_nir_algebraic.c',
  input : 'nocl_nir_algebraic.py',
  output : 'nocl_nir_algebraic.c',
  command : [
    prog_python, '@INPUT@',
    '-p', dir_compiler_nir,
    '--out', '@OUTPUT@',
  ],
  depend_files : nir_algebraic_depends,
)

libnocl = static_library(
  'nocl',
  [
    files_libnocl,
    nocl_nir_algebraic_c,
  ],
  include_directories : [
    inc_gallium,
    inc_gallium_aux,
    inc_gallium_winsys,
    inc_util,
  ],
  gnu_symbol_visibility : 'hidden',
  dependencies : [
    dep_libcuda,
    idep_nir,
    idep_nir_to_ptx,
  ],
)

driver_nocl = declare_dependency(
  compile_args : '-DGALLIUM_NOCL',
  dependencies : [
    dep_libcuda,
    idep_libnoclwinsys,
  ],
  link_with : [
    libnocl,
    libnir_to_ptx,
  ],
)
