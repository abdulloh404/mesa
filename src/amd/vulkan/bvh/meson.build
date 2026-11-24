# Copyright © 2022 Konstantin Seurer
# SPDX-License-Identifier: MIT

# source file, output name, defines
bvh_shaders = [
  [
    'copy_addrs.comp',
    'copy_addrs',
  ],
  [
    'copy.comp',
    'copy',
  ],
  [
    'encode_gfx12.comp',
    'encode_gfx12',
  ],[
    'encode_triangles_gfx12.comp',
    'encode_triangles_gfx12',
  ],
  [
    'encode.comp',
    'encode',
  ],
  [
    'update.comp',
    'update',
  ],
  [
    'update_gfx12.comp',
    'update_gfx12',
  ],
  [
    'leaf.comp',
    'radv_leaf',
  ],
]

bvh_include_dir = dir_source_root + '/src/amd/vulkan/bvh'
vk_bvh_include_dir = dir_source_root + '/src/vulkan/runtime/bvh'

bvh_includes = files(
  'bvh_helpers.h',
  'bvh_defines.h',
  'encode.h',
  'update.h',
  vk_bvh_include_dir + '/vk_bvh_helpers.h',
  vk_bvh_include_dir + '/vk_bvh_defines.h',
)

bvh_spv = []
foreach s : bvh_shaders
  command = [
    prog_glslang, '-V', '-I' + bvh_include_dir, '-I' + vk_bvh_include_dir, '-I' + spirv_include_dir, '--target-env', 'spirv1.5',
    '-x', '-o', '@OUTPUT@', '@INPUT@', glslang_depfile, glslang_quiet,
  ] + (with_mesa_debug ? ['-g'] : [])
  command += vk_glsl_shader_preamble

  _bvh_name = '@0@.spv.h'.format(s[1])
  bvh_spv += custom_target(
    _bvh_name,
    input : s[0],
    output : _bvh_name,
    command : command,
    depfile : f'@_bvh_name@.d',
    depend_files: bvh_includes
  )
endforeach

bvh_c_shaders = [
  'header',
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
