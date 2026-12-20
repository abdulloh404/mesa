# Copyright (c) 2026 Apple Inc.
# SPDX-License-Identifier: MIT

# Consumers reach the public headers as '<QuartzDRI/QuartzDRI.h>'.  The parent directory of this subdir is the include
# path that makes the directory name 'QuartzDRI' act as the header directory, in the tree and after the install.
inc_quartzdri = include_directories('..')

# The directory that receives the public headers.  Clients compile with -I$prefix/include (the parent of this
# directory) and link with -L$prefix/lib -lQuartzDRI.
quartz_dri_header_dir = get_option('includedir') / 'QuartzDRI'

# The daemon compiles these files in as well, so it needs no link against the library.
quartz_dri_shared_sources = files('QDRIRegistryErrors.m')
quartz_dri_client_sources = files(
  'QDRIIOSurface.m',
  'QDRILayer.m',
  'QDRIRegistry.m',
  'QDRIRing.m',
)

quartz_dri_public_headers = files(
  'QuartzDRI.h',
  'QDRIIOSurface.h',
  'QDRILayer.h',
  'QDRIRegistry.h',
  'QDRIRegistryErrors.h',
  'QDRIRing.h',
)

# A plain dylib.  An absolute install_dir makes meson use the absolute path of the installed file as the install name.
# The hardened X server loads it when the file carries the Team ID of the X server.
libquartzdri = shared_library(
  'QuartzDRI',
  quartz_dri_client_sources + quartz_dri_shared_sources,
  include_directories : inc_quartzdri,
  objc_args : ['-fobjc-arc'] + quartz_dri_compile_args,
  dependencies : dependency('appleframeworks', modules : ['CoreGraphics', 'CoreVideo', 'Foundation', 'IOSurface']),
  # Metal and QuartzCore are weak, so a process that never hosts a layer (the X server) does not load them.
  link_args : ['-weak_framework', 'Metal', '-weak_framework', 'QuartzCore'],
  install : true,
  install_dir : get_option('prefix') / get_option('libdir'),
)

install_headers(quartz_dri_public_headers, files('module.modulemap'), install_dir : quartz_dri_header_dir)
