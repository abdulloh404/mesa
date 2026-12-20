# Copyright © 2017 Jon Turney
# SPDX-License-Identifier: MIT

# library for native GL on macos
files_libappleglx = files(
  'applegl/apple_cgl.c',
  'applegl/apple_cgl.h',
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
  'applegl/apple_xgl_api_flush.c',
  'applegl/apple_xgl_api_read.c',
  'applegl/apple_xgl_api_stereo.c',
  'applegl/apple_xgl_api_viewport.c',
)

dep_xplugin = null_dep
dep_coregraphics = null_dep
inc_quartzdri_client = []
if with_dri_platform == 'apple'
  # Only Darwin enables the Objective-C compiler, and src/glx/meson.build configures this directory on every platform.
  files_libappleglx += files(
    'applegl/apple_glx_iosurface.h',
    'applegl/apple_glx_iosurface.m',
    'applegl/apple_glx_surface_mask.h',
    'applegl/apple_glx_surface_mask.m',
  )
  dep_xplugin = meson.get_compiler('c').find_library('Xplugin')
  dep_coregraphics = dependency('appleframeworks', modules : ['CoreGraphics', 'Foundation', 'IOSurface', 'QuartzCore'])
  # libGL loads libQuartzDRI.dylib with dlopen at run time (qdri_loader), so that it still works where the library is
  # absent.  The include path finds <QuartzDRI/QDRIRing.h> in the tree.
  inc_quartzdri_client = [inc_quartzdri, inc_qdri_loader]
endif

if with_dri_platform == 'apple' and get_option('build-tests')
  # Exercises the ring, the backing and the registry round trip without an X server.  Run it through
  # src/apple/dri/tests/run-with-agent.sh.
  test_iosurface_present = executable(
    'test_iosurface_present',
    ['applegl/iosurface-tests/test_iosurface_present.m', 'applegl/apple_glx_iosurface.m'],
    include_directories : [inc_quartzdri, inc_qdri_loader, inc_include, inc_src, include_directories('applegl')],
    objc_args : ['-DGL_SILENCE_DEPRECATION'] + quartz_dri_compile_args,
    link_with : [libquartzdri, libqdri_loader],
    link_args : ['-framework', 'Foundation', '-framework', 'IOSurface', '-framework', 'CoreGraphics',
                 '-framework', 'ApplicationServices', '-framework', 'OpenGL'],
    install : false,
  )

  test(
    'test_iosurface_present',
    find_program('sh'),
    args : [quartz_dri_test_run, quartzdriregistryd_exe, '60', test_iosurface_present],
    suite : 'quartzdri',
    timeout : 120,
  )
endif

libappleglx = static_library(
  'glxapple',
  [files_libappleglx, main_dispatch_h],
  include_directories: [inc_mesa, inc_glx, inc_src, inc_include, inc_glapi, inc_gallium, inc_loader,
                        inc_quartzdri_client],
  c_args: ['-DGL_SILENCE_DEPRECATION'],
  objc_args: ['-DGL_SILENCE_DEPRECATION'],
  link_with: with_dri_platform == 'apple' ? [libqdri_loader] : [],
  dependencies: [dep_xext, dep_xplugin, dep_coregraphics],
  gnu_symbol_visibility : 'hidden',
  build_by_default: false,
)
