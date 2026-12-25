#!/bin/zsh
#
# Copyright 2026 Sercan Firat, Nivogli
# SPDX-License-Identifier: MIT
#
# GLSL -> SPIR-V for every glsl/*.comp (needs glslangValidator and SPIRV-Tools).
# The *_safe ones get the SignedZeroInfNanPreserve float-controls mode added, since
# GLSL has no syntax for it.
cd ${0:A:h}/glsl || exit 1
for f in *.comp; do
	glslangValidator -V --target-env vulkan1.2 -o ${f:r}.spv $f > /dev/null || { echo "FAIL $f"; exit 1; }
done
for f in *_safe.comp; do
f=${f:r}
spirv-dis --raw-id $f.spv -o $f.spvasm || exit 1
python3 -I - $f.spvasm <<'PY' || exit 1
import re, sys
p = sys.argv[1]; s = open(p).read()
s = s.replace('OpCapability Shader\n', 'OpCapability Shader\nOpCapability SignedZeroInfNanPreserve\nOpExtension "SPV_KHR_float_controls"\n', 1)
m = re.search(r'OpEntryPoint GLCompute (%\d+) "main"[^\n]*\n', s)
s = s[:m.end()] + f'OpExecutionMode {m.group(1)} SignedZeroInfNanPreserve 32\n' + s[m.end():]
open(p, 'w').write(s)
PY
spirv-as --target-env vulkan1.2 $f.spvasm -o $f.spv && spirv-val --target-env vulkan1.2 $f.spv && rm $f.spvasm || exit 1
done
echo "spv ok"
