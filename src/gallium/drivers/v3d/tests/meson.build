# SPDX-License-Identifier: MIT

v3d_gbm_import = executable(
  'v3d-gbm-import',
  'v3d-gbm-import.c',
  dependencies : [dep_gbm, dep_libdrm],
)

foreach scenario : [
  'p030-sand128',
  'nv12-sand128',
  'nv12-linear',
  'nv12-shared',
  'nv12-sand128-param',
  'xrgb8888',
]
  test(
    'v3d-gbm-' + scenario,
    v3d_gbm_import,
    args : [scenario],
    depends : [dri_gbm],
    env : {'GBM_BACKENDS_PATH' : dri_gbm_dir},
    suite : ['v3d', 'gbm'],
  )
endforeach
