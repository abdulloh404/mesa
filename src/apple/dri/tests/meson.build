# Copyright (c) 2026 Apple Inc.
# SPDX-License-Identifier: MIT

quartz_dri_test_run = files('run-with-agent.sh')

# name, source, extra link frameworks, daemon TTL in seconds
quartz_dri_tests = [
  ['test_dictionary_transfer', 'test_dictionary_transfer.m', [], 60],
  ['test_mach_port_transfer', 'test_mach_port_transfer.m', [], 60],
  ['test_iosurface_translation', 'test_iosurface_translation.m', ['IOSurface'], 60],
  ['test_layer_host', 'test_layer_host.m', ['IOSurface', 'CoreGraphics', 'QuartzCore'], 60],
  ['test_registry_semantics', 'test_registry_semantics.m', [], 60],
  ['test_registry_sync', 'test_registry_sync.m', [], 60],
  ['test_ring', 'test_ring.m', ['IOSurface', 'CoreGraphics', 'QuartzCore'], 60],
  ['test_ttl_expiry', 'test_ttl_expiry.m', [], 2],
]

foreach t : quartz_dri_tests
  link_args = ['-framework', 'Foundation']
  foreach framework : t[2]
    link_args += ['-framework', framework]
  endforeach

  test_exe = executable(
    t[0],
    t[1],
    include_directories : inc_quartzdri,
    objc_args : ['-fobjc-arc'] + quartz_dri_compile_args,
    link_with : libquartzdri,
    link_args : link_args,
    install : false,
  )

  test(
    t[0],
    find_program('sh'),
    args : [quartz_dri_test_run, quartzdriregistryd_exe, t[3].to_string(), test_exe],
    suite : 'quartzdri',
    timeout : 60,
  )
endforeach

# The module tests import the library the way a client that finds the installed module map does.  The directory
# src/apple/dri holds QuartzDRI/module.modulemap, so '-I src/apple/dri' stands in for '-I <prefix>/include'.  The
# private module adds the initializer that the tests use to reach a private daemon.
quartz_dri_private_modulemap = files('QuartzDRIPrivate.modulemap')
quartz_dri_module_cache = meson.current_build_dir() / 'module-cache'

test_objc_module = executable(
  'test_objc_module',
  'test_objc_module.m',
  include_directories : inc_quartzdri,
  objc_args : [
    '-fobjc-arc',
    '-fmodules',
    '-fmodules-cache-path=' + quartz_dri_module_cache,
    '-fmodule-map-file=' + quartz_dri_private_modulemap[0].full_path(),
    '-Wno-incomplete-umbrella',
  ] + quartz_dri_compile_args,
  link_with : libquartzdri,
  link_args : ['-framework', 'Foundation'],
  install : false,
)

test(
  'test_objc_module',
  find_program('sh'),
  args : [quartz_dri_test_run, quartzdriregistryd_exe, '60', test_objc_module],
  suite : 'quartzdri',
  timeout : 120,
)

# The Swift test builds only where a Swift compiler exists.
swiftc = find_program('swiftc', required : false)
if swiftc.found()
  swift_arch = host_machine.cpu_family() == 'aarch64' ? 'arm64' : host_machine.cpu_family()
  libquartzdri_dir = fs.parent(libquartzdri.full_path())

  test_swift_client = custom_target(
    'test_swift_client',
    input : 'test_swift_client.swift',
    output : 'test_swift_client',
    command : [
      swiftc,
      '-swift-version', '5',
      '-target', swift_arch + '-apple-macos12.0',
      '-module-cache-path', meson.current_build_dir() / 'swift-module-cache',
      '-I', meson.project_source_root() / meson.current_source_dir() / '..',
      '-Xcc', '-Wno-incomplete-umbrella',
      '-Xcc', '-fmodule-map-file=' + quartz_dri_private_modulemap[0].full_path(),
      '-L', libquartzdri_dir,
      '-lQuartzDRI',
      '-Xlinker', '-rpath', '-Xlinker', libquartzdri_dir,
      '@INPUT@',
      '-o', '@OUTPUT@',
    ],
    depends : libquartzdri,
    build_by_default : true,
  )

  test(
    'test_swift_client',
    find_program('sh'),
    args : [quartz_dri_test_run, quartzdriregistryd_exe, '60', test_swift_client],
    suite : 'quartzdri',
    timeout : 120,
  )
else
  message('swiftc not found, skipping the Swift module test')
endif
