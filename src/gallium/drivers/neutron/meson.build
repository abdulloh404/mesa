# Copyright 2019 Google, Inc
# SPDX-License-Identifier: MIT

files_neutron = files(
  'neutron_device.c',
  'neutron_ml.c',
)

libneutron = static_library(
  'neutron',
  files_neutron,
  include_directories : [inc_gallium_aux, inc_gallium, inc_include, inc_src],
  gnu_symbol_visibility : 'hidden',
  dependencies : [idep_mesautil, dep_libdrm],
)

driver_neutron = declare_dependency(
  compile_args : '-DGALLIUM_NEUTRON',
  link_with : [libneutronwinsys, libneutron]
)
