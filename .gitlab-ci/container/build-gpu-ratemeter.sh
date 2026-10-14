#!/usr/bin/env bash

# When changing this file, you need to bump the following
# .gitlab-ci/image-tags.yml tags:
# DEBIAN_TEST_VK_TAG

set -uex

section_start gpu-ratemeter "Building gpu-ratemeter"

GPU_RATEMETER_VERSION=e5ddb7b4261f3956f85dd356c644b004de77d7c5

git clone  https://gitlab.freedesktop.org/mesa/gpu-ratemeter.git \
    --single-branch \
    -b main \
    --no-checkout \
    /gpu-ratemeter

pushd /gpu-ratemeter

git checkout "$GPU_RATEMETER_VERSION"
meson setup _build --prefix /usr/local --buildtype release
ninja -C _build
# gpu-ratemeter's meson.build does not mark the executable installable.
install -m755 -D _build/gpu-ratemeter /usr/local/bin/gpu-ratemeter

popd
rm -rf /gpu-ratemeter

section_end gpu-ratemeter
