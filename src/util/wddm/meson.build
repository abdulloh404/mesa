# Copyright 2026 anonymix007
# SPDX-License-Identifier: MIT

# Windows uses the D3DKMT headers from the SDK. On WSL, the thunks are in
# libdxcore.so, the Windows types come from DirectX-Headers and the D3DKMT
# headers from include/winddk, which must not shadow the SDK on Windows.
_wddm_ext_deps = []
_wddm_inc = []
_wddm_prefix = ''
if not with_platform_windows
  _wddm_ext_deps += dep_dxheaders
  _wddm_inc += inc_winddk
  _wddm_prefix = '#include <wsl/winadapter.h>'
endif

if not cc.has_header('d3dkmthk.h', prefix : _wddm_prefix,
                     include_directories : _wddm_inc,
                     dependencies : _wddm_ext_deps)
  subdir_done()
endif

_libmesa_wddm = static_library(
  '_mesa_wddm',
  files('wddm.c'),
  include_directories : [inc_include, inc_util, _wddm_inc],
  dependencies : [idep_mesautil, _wddm_ext_deps],
  build_by_default : false,
)

idep_wddm = declare_dependency(
  link_with: _libmesa_wddm,
  include_directories : include_directories('.'),
  dependencies : [idep_mesautil, _wddm_ext_deps],
)
