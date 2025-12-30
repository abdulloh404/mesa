# Copyright © 2022 Valve Corporation
# SPDX-License-Identifier: MIT

radv_annotate_layer = custom_target(
  'radv_annotate',
  input : [files('radv_annotate_layer_gen.py'), vk_api_xml],
  output : ['radv_annotate_layer.c'],
  command : [
    prog_python, '@INPUT0@', '--xml', '@INPUT1@',
    '--out-c', '@OUTPUT0@',
    '--beta', with_vulkan_beta.to_string(),
  ],
  depend_files : [files('radv_annotate_layer_gen.py'), vk_dispatch_table_gen_depend_files],
)

hud_shaders = [
  'hud.frag',
  'hud.vert',
]

hud_spv = []
foreach s : hud_shaders
  _name = f'@s@.spv.h'
  hud_spv += custom_target(
    _name,
    input : s,
    output : _name,
    command : [
      prog_glslang, '-V', '-x', '-o', '@OUTPUT@', '@INPUT@', glslang_quiet,
      glslang_depfile,
    ],
    depfile : f'@_name@.d',
  )
endforeach
