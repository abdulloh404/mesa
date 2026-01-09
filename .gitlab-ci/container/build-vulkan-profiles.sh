#!/usr/bin/env bash

# When changing this file, you need to bump the following
# .gitlab-ci/image-tags.yml tags:
# DEBIAN_TEST_GL_TAG

set -ex

uncollapsed_section_start vulkan-validation "Building Vulkan profiles"

PROFILES_TAG="v1.4.337"

mkdir Vulkan-Profiles
pushd Vulkan-Profiles
git init
git remote add origin https://github.com/KhronosGroup/Vulkan-Profiles.git
git fetch --depth 1 origin "$PROFILES_TAG"
git checkout FETCH_HEAD

cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DUPDATE_DEPS=ON -DBUILD_TESTS=OFF -DBUILD_WERROR=OFF -S . -B build
ninja -C build -j"${FDO_CI_CONCURRENT:-4}"
cmake --install build --strip
popd
rm -rf Vulkan-Profiles

section_end vulkan-validation
