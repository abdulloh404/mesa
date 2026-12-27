# Copyright 2026 Advanced Micro Devices, Inc.
# SPDX-License-Identifier: MIT

# NVE Component Build

nve_files = files(
  'src/nve_dec.cpp',
  'src/nve_jpeg.cpp',
  'src/mmlib_nve_dec.cpp',
  'src/mmlib_nve_jpeg.cpp',
)

nve_inc = include_directories(
  'inc',
)

# nve component defines
nve_defines = [
  '-DMMLIB_BUILD_NVE=1',
]
