# Copyright © 2026 Igalia, S.L.
# SPDX-License-Identifier: MIT

# The NIR opcode tests setup for ir3, for computerator.
libfreedreno_optest = static_library(
  'freedreno_optest',
  ['ir3_optest.c', freedreno_xml_header_files],
  include_directories : [inc_freedreno, inc_include, inc_src],
  link_with : [libfreedreno_ir3, libfreedreno_common],
  dependencies : [idep_nir, idep_mesautil, idep_nir_optest],
  gnu_symbol_visibility : 'hidden',
  build_by_default : false,
)

idep_freedreno_optest = declare_dependency(
  link_with : libfreedreno_optest,
  include_directories : include_directories('.'),
  dependencies : idep_nir_optest,
)
