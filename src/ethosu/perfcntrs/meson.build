# Copyright © 2024 Raspberry Pi Ltd
# SPDX-License-Identifier: MIT

ethosu_perfcntrs_sources = [
  'ethosu_perfcntrs.c',
]

libethosu_perfcntrs = static_library(
  'ethosu_perfcntrs',
  ethosu_perfcntrs_sources,
  include_directories : [inc_include, inc_src, inc_ethosu],
#  dependencies: libpanfrost_dep
)

dep_ethosu_perfcntrs = declare_dependency(
  link_with: libethosu_perfcntrs,
  include_directories: [inc_ethosu, inc_src, inc_include]
)

