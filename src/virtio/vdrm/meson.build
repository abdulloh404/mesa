# Copyright 2023 Google LLC
# SPDX-License-Identifier: MIT

inc_virtio_vdrm = include_directories('.')

libvdrm_c_args = [
  no_override_init_args,
  soong_compat_c_args,
] + cc.get_supported_arguments([
  '-Werror=gnu-pointer-arith',
])
if with_amdgpu_virtio
  libvdrm_c_args += ['-DENABLE_DRM_AMDGPU']
endif

libvdrm_files = [
  'vdrm.c',
  'vdrm.h',
]

libvdrm_incs = [
  inc_include,
  inc_src,
  inc_virtio,
  inc_virtio_gpu,
]

libvdrm_deps = [
  dep_libdrm,
  dep_valgrind,
  idep_mesautil,
]

if with_platform_windows
  libvdrm_files += [
    'vdrm_virtgpu_win32.c',
  ]
  libvdrm_deps += [idep_wddm]
  libvdrm_incs += [inc_winddk]
else
  libvdrm_files += [
    'vdrm_virtgpu.c',
    'vdrm_vpipe.c',
  ]
endif

libvdrm = static_library(
  'libvdrm',
  libvdrm_files,
  include_directories : libvdrm_incs,
  c_args : libvdrm_c_args,
  gnu_symbol_visibility: 'hidden',
  dependencies: libvdrm_deps,
  link_with: [
    _libmesa_util,
  ],
  build_by_default: false,
)
