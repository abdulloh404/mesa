#!/usr/bin/env bash

ANDROID_ARCH=arm64 \
TEST_CONTAINER=true \
DEBIAN_ARCH=arm64 \
. .gitlab-ci/container/debian/test-android.sh
