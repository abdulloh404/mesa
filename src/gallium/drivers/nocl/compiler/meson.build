# Copyright © 2025 Karol Herbst
# SPDX-License-Identifier: MIT

prog_cbindgen = find_program(
  'cbindgen',
  required : true,
  native : true,
  version : '>= 0.25'
)

libnir_to_ptx_h = custom_target(
  'libnir_to_ptx_h',
  input : [files('cbindgen.toml'), 'lib.rs'],
  output : ['nir_to_ptx.h'],
  command : [
    prog_cbindgen, '-q', '--config', '@INPUT0@', '--lang', 'c',
    '--output', '@OUTPUT0@', '--depfile', '@DEPFILE@',
    '--', '@INPUT1@',
  ],
  depfile : 'nir_to_ptx.h.d',
)

files_libnir_to_ptx = files(
  'lib.rs',
)

libnir_to_ptx = static_library(
  'nir_to_ptx',
  [files_libnir_to_ptx],
  gnu_symbol_visibility : 'hidden',
  rust_abi : 'c',
  dependencies : [
    idep_compiler_rs,
  ],
)

idep_nir_to_ptx = declare_dependency(
  sources : [
    libnir_to_ptx_h
  ],
  link_with : [
    libnir_to_ptx,
  ]
)
