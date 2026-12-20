# Copyright (c) 2026 Apple Inc.
# SPDX-License-Identifier: MIT

assert(host_machine.system() == 'darwin', 'QuartzDRI is macOS-only')

# Reverse-DNS namespace used for bundle identifiers, the XPC Mach service name, the os_log subsystem, and the NSError
# domain.  Configurable so an XQuartz build can ship as 'org.xquartz.*' while the upstream default is 'com.mesa.*'.
# The same value flows into the plist files (via configure_file) and into the source (via -DQDRI_BUNDLE_PREFIX).
quartz_dri_bundle_prefix = get_option('bundle-prefix')
quartz_dri_plist_data = configuration_data()
quartz_dri_plist_data.set('bundle_prefix', quartz_dri_bundle_prefix)

# Bundle versions are derived from the project version.  CFBundleShortVersionString carries the full marketing string
# (e.g. '26.2.0-devel'); CFBundleVersion strips any trailing pre-release tag (e.g. '-devel') so it always parses as a
# triple of integers, which is what launchd / spctl expect.
quartz_dri_short_version = meson.project_version()
quartz_dri_plist_data.set('bundle_short_version', quartz_dri_short_version)
quartz_dri_plist_data.set('bundle_version', quartz_dri_short_version.split('-')[0])

# Absolute path the LaunchAgent plist's ProgramArguments points at (the full install path of quartzdriregistryd).
quartz_dri_daemon_dir = get_option('libexecdir')
quartz_dri_plist_data.set('launchd_program', get_option('prefix') / quartz_dri_daemon_dir / 'quartzdriregistryd')

quartz_dri_compile_args = ['-DQDRI_BUNDLE_PREFIX="' + quartz_dri_bundle_prefix + '"']

subdir('QuartzDRI')

# The loader of libGL.  libGL loads libQuartzDRI.dylib with dlopen at run time, so that it still works where the
# library is absent.  The default path is the installed one.  AppleGL and zink link this one copy.
inc_qdri_loader = include_directories('loader')
libqdri_loader = static_library(
  'qdri_loader',
  ['loader/qdri_loader.c', 'loader/qdri_loader.h'],
  c_args : ['-DQDRI_LIBRARY_PATH="' + get_option('prefix') / get_option('libdir') / 'libQuartzDRI.dylib' + '"'],
  gnu_symbol_visibility : 'hidden',
  build_by_default : false,
)
subdir('quartzdriregistryd')
if get_option('build-tests')
  subdir('tests')
endif
