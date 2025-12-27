pps_amd_lib = static_library(
  'amd-gpu',
  files(
    'amd_pps_driver.cc',
    'amd_pps_driver.h',
    'amd_pps_perf.h',
    'amd_pps_perf.cc',
  ),
  include_directories: [
    inc_tool,
    inc_src,
    inc_amd,
    inc_include,
    inc_amd_common,
    inc_util,
    inc_gallium,
    inc_gallium_aux,
  ],
  dependencies: [
    dep_libdrm_amdgpu,
    dep_perfetto,
    dep_valgrind,
    idep_amdgfxregs_h,
  ],
)

pps_flags = ['-DPPS_AMD']
if with_amdgpu_virtio
  pps_flags += '-DHAVE_AMDGPU_VIRTIO'
endif

pps_amd_dep = declare_dependency(
  link_with: [
    pps_amd_lib,
    libamdgpu_addrlib,
    libamd_common,
  ],
  dependencies: [
    idep_mesautil,
    ],
  include_directories: [
    inc_tool,
    inc_src,
    inc_amd_common,
  ],
  compile_args: pps_flags,
)

pps_datasources += pps_amd_dep
pps_includes += [
  inc_include,
  inc_amd,
]
