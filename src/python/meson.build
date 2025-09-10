# SPDX-License-Identifier: MIT
# Copyright © 2025 Intel Corporation

# For the rare case where the script itself is generating a depfile
python_runner_no_dep = [
  find_program('runner.py'),
  '--source-root', '@SOURCE_ROOT@',
  '--main-output', '@OUTPUT0@',
]

python_runner = [
  python_runner_no_dep,
  '--depfile', '@DEPFILE@',
]
