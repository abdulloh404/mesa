#!/bin/zsh
#
# Copyright 2026 Sercan Firat, Nivogli
# SPDX-License-Identifier: MIT
#
# Compiles MSL probe kernels to LLVM text the way gen_air_decls.py expects:
# Apple's Metal front end at -O0 with the math flags KosmicKrisp passes at run
# time, then sroa so the declares are what a real compile would reference.
#
# Usage: mkll.sh <out_dir> <probe.metal ...>   -> <out_dir>/<probe>.ll
set -u
O=${1:?out_dir}; shift
mkdir -p $O
F=(-mmacosx-version-min=26.0 -std=metal4.0 -fmetal-math-mode=fast -fmetal-math-fp32-functions=fast -O0 -Xclang -disable-O0-optnone)
rc=0
for src in "$@"; do
	b=${src:t:r}
	if xcrun metal $F -S -emit-llvm $src -o $O/$b.0.ll && xcrun air-opt -S -passes=sroa $O/$b.0.ll -o $O/$b.ll; then
		echo "$b ok"
	else
		echo "$b FAIL"; rc=1
	fi
	rm -f $O/$b.0.ll
done
exit $rc
