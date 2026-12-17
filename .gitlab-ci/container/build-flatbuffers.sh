#!/usr/bin/env bash

# When changing this file, you need to bump the following
# .gitlab-ci/image-tags.yml tags:
# DEBIAN_BUILD_TAG

# Builds flatbuffers (the flatc schema compiler and the C++ headers/library
# with its pkg-config file), needed by earthqaic.
# Debian's flatbuffers-compiler package is too old for earthqaic, so we have
# to build from source instead to keep the version in sync with the
# flatbuffers-25-rs subproject (v25.2.10).

set -ex

section_start flatbuffers "Building flatbuffers"

FLATBUFFERS_VERSION="25.2.10"

git clone -b v"$FLATBUFFERS_VERSION" --single-branch --depth 1 https://github.com/google/flatbuffers.git
pushd flatbuffers

cmake -S . -B build \
      -D CMAKE_BUILD_TYPE=Release \
      -D FLATBUFFERS_BUILD_FLATC=ON \
      -D FLATBUFFERS_BUILD_FLATHASH=OFF \
      -D FLATBUFFERS_BUILD_TESTS=OFF
cmake --build build --parallel "${FDO_CI_CONCURRENT:-4}"
cmake --install build --strip

flatc --version
pkg-config --modversion flatbuffers

popd
rm -rf flatbuffers

section_end flatbuffers
