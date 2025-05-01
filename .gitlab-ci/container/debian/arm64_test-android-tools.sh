#!/usr/bin/env bash

ANDROID_ARCH=arm64 \
BUILD_CONTAINER=true \
DEBIAN_ARCH=amd64 \
. .gitlab-ci/container/debian/test-android.sh
