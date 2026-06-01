#!/usr/bin/env bash

set -euo pipefail

ret=0

while IFS= read -r file; do
    if grep -q '^source_url = https://crates\.io/api/v[0-9][0-9]*/crates/' "$file"; then
        echo "Non-CDN crates.io URL found in $file. Please use https://static.crates.io/crates/{name}/{name}-{version}.crate instead."
        ret=1
    fi
done < <(find . -type f -name '*.wrap')

exit "$ret"
