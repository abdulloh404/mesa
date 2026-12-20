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
