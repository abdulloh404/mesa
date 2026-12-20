# Copyright © 2017 Jon Turney
# SPDX-License-Identifier: MIT

# library for native GL on macos
files_libappleglx = files(
  'applegl/apple_cgl.c',
  'applegl/apple_cgl.h',
  'appledri.c',
  'appledri.h',
  'appledristr.h',
  'applegl/apple_glapi.c',
  'applegl/apple_glx.c',
  'applegl/apple_glx_context.c',
  'applegl/apple_glx_context.h',
  'applegl/apple_glx_drawable.c',
  'applegl/apple_glx_drawable.h',
  'applegl/apple_glx.h',
  'applegl/apple_glx_log.c',
  'applegl/apple_glx_log.h',
  'applegl/apple_glx_pbuffer.c',
  'applegl/apple_glx_pixmap.c',
  'applegl/apple_glx_surface.c',
  'applegl/apple_glx_swap_interval.c',
  'applegl/apple_visual.c',
  'applegl/apple_visual.h',
  'applegl/apple_xgl_api.h',
  'applegl/apple_xgl_api_read.c',
  'applegl/apple_xgl_api_stereo.c',
  'applegl/apple_xgl_api_viewport.c',
)

dep_xplugin = null_dep
dep_coregraphics = null_dep
if with_dri_platform == 'apple'
  # Only Darwin enables the Objective-C compiler, and src/glx/meson.build configures this directory on every platform.
  files_libappleglx += files(
    'applegl/apple_glx_surface_mask.h',
    'applegl/apple_glx_surface_mask.m',
  )
  dep_xplugin = meson.get_compiler('c').find_library('Xplugin')
  dep_coregraphics = dependency('appleframeworks', modules : ['CoreGraphics', 'Foundation', 'QuartzCore'])
endif

libappleglx = static_library(
  'glxapple',
  [files_libappleglx, main_dispatch_h],
  include_directories: [inc_mesa, inc_glx, inc_src, inc_include, inc_glapi, inc_gallium, inc_loader],
  c_args: ['-DGL_SILENCE_DEPRECATION'],
  objc_args: ['-DGL_SILENCE_DEPRECATION'],
  dependencies: [dep_xext, dep_xplugin, dep_coregraphics],
  gnu_symbol_visibility : 'hidden',
  build_by_default: false,
)
