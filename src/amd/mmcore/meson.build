# Copyright 2026 Advanced Micro Devices, Inc.
# SPDX-License-Identifier: MIT

# MMCore top-level build file

cpp_args_mmcore = cpp.get_supported_arguments([
])

c_args_mmcore = cc.get_supported_arguments([
])

# Combine all sources
mmcore_files = []
mmcore_generated_files = []
mmcore_inc_dirs = []
mmcore_defines = []

# Collect sources from mmlib components
subdir('mmlib')
# Add mmlib components
mmcore_files += mmlib_files
mmcore_generated_files += mmlib_generated_files
mmcore_inc_dirs += mmlib_inc_dirs
mmcore_defines += mmlib_component_defines


c_args_mmcore += mmcore_defines
cpp_args_mmcore += mmcore_defines

# Build single MMCore library
libmmcore = static_library(
  'mmcore',
  [ mmcore_files, mmcore_generated_files ],
  install : false,
  cpp_args : cpp_args_mmcore,
  c_args : c_args_mmcore,
  include_directories : mmcore_inc_dirs,
  dependencies: [],
)

# Define dependency
dep_libmmcore = declare_dependency(
  link_with : libmmcore,
  include_directories : mmcore_inc_dirs,
  compile_args : mmlib_component_defines,
)

# Export include directories for Mesa
inc_amd_mmcore = mmcore_inc_dirs
