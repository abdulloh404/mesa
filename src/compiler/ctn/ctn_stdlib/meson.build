# Copyright © 2026 Valve Corporation
# SPDX-License-Identifier: MIT

ctn_intrin_helpers_h = custom_target(
  'ctn_nir_intrinsics.h',
  input : 'ctn_nir_intrinsics_h.py',
  output : 'ctn_nir_intrinsics.h',
  command : [prog_python, '@INPUT@', '--out', '@OUTPUT@'],
  env: { 'PYTHONPATH': meson.project_source_root() / 'src/compiler/nir' },
  capture : false,
  depend_files : files('../../nir/nir_intrinsics.py'),
)

ctn_includes = [
 include_directories('.'),
 inc_include, inc_src, inc_compiler, inc_nir, inc_util,
]

ctn_preprocess_flags = [ '-nostdinc', '-DC_TO_NIR=1' ]
