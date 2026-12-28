# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT

encoding_tests_c = custom_target(
  'thames_encoding_tests.c',
  input : ['encodings_to_c.py', 'encodings.txt', 'xfails.txt'],
  output : 'thames_encoding_tests.c',
  command : [prog_python, '@INPUT0@', '@INPUT1@', '@INPUT2@', '@OUTPUT@'],
)

test(
  'thames_asm',
  executable(
    'thames_encoding_test',
    [encoding_tests_c, c7x_encoder[1]],
    include_directories : [inc_thames, inc_thames_asm],
    link_with : libthames_asm,
  ),
  suite : ['thames'],
)

# The refused forms: a program that checks the assembler aborts on each one.
refusal_tests_c = custom_target(
  'thames_refusal_tests.c',
  input : ['encodings_to_c.py', 'refusals.txt'],
  output : 'thames_refusal_tests.c',
  command : [prog_python, '@INPUT0@', '--refusals', '@INPUT1@', '@OUTPUT@'],
)

test(
  'thames_asm_refusals',
  executable(
    'thames_refusal_test',
    [refusal_tests_c, c7x_encoder[1]],
    include_directories : [inc_thames, inc_thames_asm],
    link_with : libthames_asm,
  ),
  suite : ['thames'],
)
