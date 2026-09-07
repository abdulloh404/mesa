#!/usr/bin/env bash
#
# Force a fixed AMD GPU clock state for stable benchmarking.
#
# Writes a performance level to 'power_dpm_force_performance_level' for every
# amdgpu card found in the system.
#
# Usage:
#   amd-gpu-freq.sh              # use profile_peak (default)
#   amd-gpu-freq.sh -s <level>   # use a specific level
#
# Valid levels: auto, low, high, manual, profile_standard,
#               profile_min_sclk, profile_min_mclk, profile_peak
#
# SPDX-License-Identifier: MIT
#

level="profile_peak"

if [ "$1" = "-s" ] || [ "$1" = "--set-level" ]; then
    level="$2"
elif [ $# -ne 0 ]; then
    echo "usage: $(basename "$0") [-s <level>]" >&2
    exit 1
fi

echo "Forcing AMD GPU performance level: $level"

# 'power_dpm_force_performance_level' only exists on amdgpu.
for sysfs in /sys/class/drm/card[0-9]*/device/power_dpm_force_performance_level; do
    test -e "$sysfs" || continue
    echo "$level" > "$sysfs"
done
