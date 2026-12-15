# Copyright 2026 Advanced Micro Devices, Inc.
# SPDX-License-Identifier: MIT

# MMLib Component Collection
# Collects sources from components, library is built at mmcore level

# Collect all component files and includes
mmlib_files = []
mmlib_generated_files = []
mmlib_inc_dirs = [include_directories('inc')]
mmlib_component_defines = []

# NVE
subdir('nve')
if is_variable('nve_files')
  mmlib_files += nve_files
  mmlib_inc_dirs += nve_inc
  mmlib_component_defines += nve_defines
endif
