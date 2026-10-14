#!/usr/bin/env bash
# shellcheck disable=SC2086 # we want word splitting
# shellcheck disable=SC1091 # paths only become valid at runtime

. "${SCRIPTS_DIR}/setup-test-env.sh"

section_start test_setup "gpu-ratemeter: preparing test setup"

set -ex

if [ -z "$VK_DRIVER" ]; then
   echo 'VK_DRIVER must be set to something like "radeon" or "intel"'
   exit 1
fi

if ! command -v gpu-ratemeter >/dev/null; then
   echo 'gpu-ratemeter is missing from the test image (see .gitlab-ci/container/build-gpu-ratemeter.sh)'
   exit 1
fi

TESTS=(
  "vk.pix"
  "vkd.pix"
  "vkl.pix"
  "vkld.pix"
  "vk.prim"
  "vkd.prim"
  "vkl.prim"
  "vkld.prim"
  "vk.bufbw"
  "-compute vk.bufbw"
  "-transfer vk.bufbw"
  "vk.imgbw"
  "vk.sparsebind"
)

INSTALL=$(realpath -s "$PWD"/install)

# Set up the driver environment.
export LD_LIBRARY_PATH="$INSTALL/lib/:$LD_LIBRARY_PATH"
export EGL_PLATFORM=surfaceless
ARCH=$(uname -m)
export VK_DRIVER_FILES="$INSTALL/share/vulkan/icd.d/${VK_DRIVER}_icd.$ARCH.json"

uncollapsed_section_switch gpu-ratemeter "gpu-ratemeter: run"

set +e
EXIT_CODE=0
for testname in "${TESTS[@]}"; do
  csv="$RESULTS_DIR/gpu-ratemeter-$(echo "$testname" | tr -c 'A-Za-z0-9_.-' '_').csv"

  echo "Running: gpu-ratemeter -no-validator $testname"
  gpu-ratemeter -no-validator -output=$csv $testname
  rc=$?

  if [ "$rc" -ne 0 ]; then
    echo "ERROR: gpu-ratemeter $testname exited with status $rc"
    EXIT_CODE=1
  elif [ "$(wc -l < "$csv")" -lt 2 ]; then
    echo "WARNING: gpu-ratemeter $testname produced no results, skipping"
    rm -f "$csv"
  fi
done
set -e

section_end gpu-ratemeter

exit $EXIT_CODE
