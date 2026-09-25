# Copyright © 2025 Karol Herbst
# SPDX-License-Identifier: MIT

libnocl_cuda = static_library(
  'nocl_cuda',
  [
    'nocl_cuda.c',
    'nocl_cuda_public.h',
  ],
  include_directories : [
    inc_util,
    inc_gallium,
    inc_gallium_aux,
  ],
  dependencies : [
    dep_libcuda,
  ],
)

idep_libnoclwinsys = declare_dependency(
  include_directories : [
    include_directories('.'),
  ],
  link_with : [libnocl_cuda],
)
