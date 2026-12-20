# Copyright (c) 2026 Apple Inc.
# SPDX-License-Identifier: MIT

# Generate the daemon's Info.plist (with bundle-prefix and version substitutions) and link it directly into the
# Mach-O via -sectcreate __TEXT __info_plist so the binary stands alone, with no bundle wrapper.  Tools like
# `defaults read` / `launchctl plist` still find it via the embedded section.
quartzdriregistryd_info_plist = configure_file(
  input : 'Info.plist.in',
  output : 'quartzdriregistryd-Info.plist',
  configuration : quartz_dri_plist_data,
)

quartzdriregistryd_exe = executable(
  'quartzdriregistryd',
  'QDRIRegistryDaemon.m',
  quartz_dri_shared_sources,
  include_directories : inc_quartzdri,
  objc_args : ['-fobjc-arc'] + quartz_dri_compile_args,
  link_args : [
    '-framework', 'Foundation',
    '-Wl,-sectcreate,__TEXT,__info_plist,' + quartzdriregistryd_info_plist.full_path(),
  ],
  link_depends : quartzdriregistryd_info_plist,
  install : true,
  install_dir : quartz_dri_daemon_dir,
)

# The LaunchAgent plist installs outside $prefix, into /Library/LaunchAgents/.  launchd loads it into the user domain
# of every login and starts the daemon on the first lookup of the Mach service named in 'MachServices'.  A per-user
# agent keeps the registry inside the user's session, which is where the X server and its clients run.  The on-disk
# filename matches the Label so launchctl invocations do not have to special-case it.
launchagent_plist = configure_file(
  input : 'LaunchAgent.plist.in',
  output : quartz_dri_bundle_prefix + '.QuartzDRIRegistry.plist',
  configuration : quartz_dri_plist_data,
)
install_data(launchagent_plist, install_dir : '/Library/LaunchAgents')
