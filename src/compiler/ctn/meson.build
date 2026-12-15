# Copyright © 2026 Valve Corporation
# SPDX-License-Identifier: MIT

bison_command = []
if yacc_is_bison
  bison_command = [
    prog_bison, '-o', '@OUTPUT0@', '-p', '_ctn_', '--defines=@OUTPUT1@',
    '@INPUT@',
  ]
else
  bison_command = [
    prog_bison, '-o', '@OUTPUT0@', '-p', '_ctn_', '-H', '@OUTPUT1@',
    '@INPUT@',
  ]
endif

ctn_parser = custom_target(
  'ctn_parser',
  input : 'ctn_parse.yy',
  output : ['ctn_parse.cpp', 'ctn_parse.h'],
  command : [bison_command]
)

ctn_lexer_cpp = custom_target(
  'ctn_lex_cpp',
  input : 'ctn_lex.ll',
  output : 'ctn_lex.cpp',
  command : [prog_flex_cpp, '-o', '@OUTPUT@', '@INPUT@'],
)

libctn_compiler_files = files(
  'ctn_ast_print.cpp',
  'ctn_declarations.cpp',
  'ctn_emit_nir.cpp',
  'ctn_expressions.cpp',
  'ctn_nir_passes.c',
  'ctn_parser_util.cpp',
  'ctn_types.cpp',
)

subdir('ctn_stdlib')

libctn_compiler = static_library('ctn_compiler',
  [libctn_compiler_files, ctn_parser, ctn_lexer_cpp, ctn_intrin_helpers_h],
  dependencies: [idep_nir, idep_mesautil],
  include_directories: [inc_mesa],
)

prog_ctn = executable(
  'ctn',
  'ctn_standalone.cpp',
  link_with: libctn_compiler,
  dependencies: [idep_nir, idep_mesautil],
)

libctn = static_library('ctn',
  [
    'ctn_read_binary.c',
    'ctn.h'
  ],
  dependencies: [idep_nir, idep_mesautil],
)

idep_ctn = declare_dependency(
  link_with: [libctn],
  include_directories: ['.']
)
