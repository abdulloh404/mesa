#!/usr/bin/env bash
# shellcheck disable=SC2086 # we want word splitting
# shellcheck disable=SC1091 # paths only become valid at runtime

. "${SCRIPTS_DIR}/setup-test-env.sh"

section_switch prepare-artifacts "artifacts: prepare"

set -e
set -o xtrace

CROSS_FILE=/cross_file-"$CROSS".txt

# Delete unused bin and includes from artifacts to save space.
rm -rf /install/bin /install/include
rm -f /install/lib/*.a

# Strip the drivers in the artifacts to cut 80% of the artifacts size.
if [ -n "$CROSS" ]; then
    STRIP=$(sed -n -E "s/strip\s*=\s*\[?'(.*)'\]?/\1/p" "$CROSS_FILE")
    if [ -z "$STRIP" ]; then
        echo "Failed to find strip command in cross file"
        exit 1
    fi
else
    STRIP="strip"
fi
if [ -z "$ARTIFACTS_DEBUG_SYMBOLS" ]; then
    find /install -name \*.so -exec $STRIP --strip-debug {} \;
fi

# Test runs don't pull down the git tree, so put the dEQP helper
# script and associated bits there.
mkdir /mesa
git_sha=$(git rev-parse --short=10 HEAD)
echo "$(cat VERSION) (git-$git_sha)" > /mesa/VERSION
shopt -s globstar
for f in \
  .gitlab-ci/bare-metal \
  .gitlab-ci/common \
  .gitlab-ci/piglit \
  .gitlab-ci/fossils.yml \
  .gitlab-ci/fossils \
  .gitlab-ci/crosvm-init.sh \
  .gitlab-ci/*.txt \
  .gitlab-ci/report-flakes.py \
  .gitlab-ci/setup-test-env.sh \
  .gitlab-ci/*-runner.sh \
  .gitlab-ci/bin/structured_logger.py \
  .gitlab-ci/bin/custom_logger.py \
  src/**/ci/*.toml \
  src/**/ci/*.txt \
  src/**/ci/*traces*.yml \
; do
  mkdir -p "$(dirname /mesa/"$f")"
  cp -Rp "$f" /mesa/"$f"
done

if [ -n "$S3_ARTIFACT_NAME" ]; then
    # Pass needed files to the test stage
    S3_ARTIFACT_TAR="$S3_ARTIFACT_NAME.tar.zst"
    tar -c /install /mesa | zstd --quiet --threads ${FDO_CI_CONCURRENT:-0} -o ${S3_ARTIFACT_TAR}
    ci-fairy s3cp --token-file "${S3_JWT_FILE}" ${S3_ARTIFACT_TAR} https://${PIPELINE_ARTIFACTS_BASE}/${S3_ARTIFACT_TAR}
fi

section_end prepare-artifacts
