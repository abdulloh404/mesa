# Copyright © 2020 Collabora, Ltd.
# Author: Antonio Caggiano <antonio.caggiano@collabora.com>
# Author: Robert Beckett <bob.beckett@collabora.com>
# SPDX-License-Identifier: MIT

pps_ethosu_sources = [
  'ethosu_pps_driver.cc'
]

pps_ethosu_includes = [inc_include, inc_src, inc_tool, inc_ethosu]

pps_ethosu_lib = static_library(
  'pps-ethosu',
  sources: pps_ethosu_sources,
  include_directories: pps_ethosu_includes,
  dependencies: [dep_libdrm, dep_perfetto, dep_ethosu_perfcntrs],
)

compile_args_pps_ethosu = ['-DPPS_ETHOSU']

pps_ethosu_dep = declare_dependency(
  link_with: pps_ethosu_lib,
  include_directories: pps_ethosu_includes,
  compile_args: compile_args_pps_ethosu
)

pps_datasources += pps_ethosu_dep
if not with_datasources.contains('ethosu')
  with_datasources += 'ethosu'
endif
