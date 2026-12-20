#!/bin/sh -e
#
# Copyright (c) 2026 Apple Inc.
# SPDX-License-Identifier: MIT
#
# Run one test against a private instance of the registry agent.  launchd serves the instance from a throwaway
# LaunchAgent under a unique Mach service name, so the test needs no installed plist and cannot disturb a real daemon.
#
# Usage: run-with-agent.sh <daemon-binary> <ttl-seconds> <test-binary> [test-arguments...]

if [ "$#" -lt 3 ]; then
    echo "usage: $0 <daemon-binary> <ttl-seconds> <test-binary> [args...]" >&2
    exit 2
fi

# launchd starts the daemon from another directory, so it needs an absolute path.
daemon="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
ttl="$2"
shift 2

uid=$(id -u)
# An ssh session has no GUI domain.  The user domain is always there.
if launchctl print "gui/${uid}" >/dev/null 2>&1; then
    domain="gui/${uid}"
else
    domain="user/${uid}"
fi

workdir=$(mktemp -d "${TMPDIR:-/tmp}/quartzdri-test.XXXXXX")
service="com.mesa.test.QuartzDRIRegistry.$$.$(basename "${workdir}")"
plist="${workdir}/${service}.plist"

cat > "${plist}" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>Label</key>
    <string>${service}</string>
    <key>ProgramArguments</key>
    <array>
        <string>${daemon}</string>
        <string>--service-name</string>
        <string>${service}</string>
        <string>--ttl-seconds</string>
        <string>${ttl}</string>
    </array>
    <key>MachServices</key>
    <dict>
        <key>${service}</key>
        <true/>
    </dict>
    <key>EnableTransactions</key>
    <true/>
    <key>ThrottleInterval</key>
    <integer>1</integer>
</dict>
</plist>
PLIST

cleanup() {
    launchctl bootout "${domain}/${service}" >/dev/null 2>&1 || true
    rm -rf "${workdir}"
}
trap cleanup EXIT

launchctl bootstrap "${domain}" "${plist}"

QUARTZ_DRI_TEST_SERVICE="${service}" "$@"
