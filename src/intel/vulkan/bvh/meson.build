# Copyright © 2022 Konstantin Seurer
# Copyright © 2024 Intel Corporation
# SPDX-License-Identifier: MIT

bvh_shaders = [
  'copy.c',
  'encode.c',
  'header.c',
  'pair_triangles.c',
  'update.c',
]

# A mapping: [filename version, GFX_VERx10 define version]
gfx_versions = [
  ['125', '125'],
  ['20', '200'],
  ['30', '300'],
  ['35', '350'],
]

foreach shader : bvh_shaders
  foreach gfx: gfx_versions
    file_name_ver = gfx[0]
    define_ver = gfx[1]

    extra_flags = [ '-DGFX_VERx10=' + define_ver ]

    shader_name = shader.split('.')[0]
    preproc_name = 'gfx' + file_name_ver + '_' + shader_name + '_peproc.c'
    output_name = 'gfx' + file_name_ver + '_' + shader_name + '_nir.bin'
    # By doing this, encode.comp with DGFX_VERx10=300 will be compiled to gfx30_encode_nir.bin
    # So the genX(encode)_nir.bin in genX_acceleration_structure.c can find the right file

    shader_preproc = meson.get_compiler('c').preprocess(
      shader,
      include_directories: [ ctn_includes + vk_bvh_include_dirs ],
      compile_args: ctn_preprocess_flags + extra_flags,
      output: preproc_name,
      depends: prog_ctn
    )

    bvh_spv += custom_target(
      output_name,
      input : shader_preproc,
      output : output_name,
      command : [prog_ctn, '-h', '@INPUT@', '-o', '@OUTPUT@'],
    )
   endforeach
endforeach
