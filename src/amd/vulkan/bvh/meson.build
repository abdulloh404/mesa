# Copyright © 2022 Konstantin Seurer
# SPDX-License-Identifier: MIT

bvh_c_shaders = [
  'encode',
  'encode_gfx12',
  'encode_triangles_gfx12',
  'header',
  'copy',
  'copy_addrs',
  'leaf',
  'update',
  'update_gfx12',
]

bvh_c_bins = []
foreach s : bvh_c_shaders
  _src_name = '@0@.c'.format(s)
  _preproc_name = '@0@_preproc.c'.format(s)
  _binary_name = '@0@_nir.bin'.format(s)

  shader_preproc = meson.get_compiler('c').preprocess(
    _src_name,
    include_directories: [ ctn_includes, include_directories('../../../vulkan/runtime/bvh') ],
    compile_args: ctn_preprocess_flags,
    output: _preproc_name,
    depends: prog_ctn
  )

  bvh_c_bins += custom_target(
    _binary_name,
    input : shader_preproc,
    output : _binary_name,
    command : [prog_ctn, '-h', '@INPUT@', '-o', '@OUTPUT@'],
  )
endforeach
