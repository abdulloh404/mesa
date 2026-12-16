# Copyright © 2026 Valve Corporation
#
# SPDX-License-Identifier: MIT

shaders = [
  [
    'renderer.vert',
    'renderer_vert',
  ],
  [
    'renderer.frag',
    'renderer_frag',
  ],
  [
    'trace_rays.rahit',
    'trace_rays_rahit',
  ],
  [
    'trace_rays.rchit',
    'trace_rays_rchit',
  ],
  [
    'trace_rays.rgen',
    'trace_rays_rgen',
  ],
  [
    'trace_rays.rint',
    'trace_rays_rint',
  ],
  [
    'trace_rays.rmiss',
    'trace_rays_rmiss',
  ],
]

shader_includes = files(
)

spv_shaders = []
foreach s : shaders
  command = [
    prog_glslang, '-V', '--target-env', 'spirv1.5',
    '-x', '-o', '@OUTPUT@', '@INPUT@', glslang_depfile, glslang_quiet,
  ]

  _spv_name = '@0@.spv.h'.format(s[1])
  spv_shaders += custom_target(
    _spv_name,
    input : s[0],
    output : _spv_name,
    command : command,
    depfile : f'@_spv_name@.d',
    depend_files: shader_includes
  )
endforeach
