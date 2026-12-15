# Copyright © 2022 Konstantin Seurer

# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:

# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.

# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
# SOFTWARE.

# source file, output name, defines
bvh_shaders = [
  [
    'encode.c',
    'encode',
    [],
  ],
  [
    'header.c',
    'header',
    [],
  ],
  [
    'copy.c',
    'copy',
    []
  ],
]

tu_bvh_includes = files(
  'tu_bvh_defines.h',
)

bvh_bins = []
foreach s : bvh_shaders
  _src_name = s[0]
  _preproc_name = '@0@_preproc.c'.format(s[1])
  _binary_name = '@0@_nir.bin'.format(s[1])

  shader_preproc = meson.get_compiler('c').preprocess(
    _src_name,
    include_directories: [ ctn_includes, vk_bvh_include_dirs ],
    compile_args: ctn_preprocess_flags,
    output: _preproc_name,
    depends: prog_ctn
  )

  foreach define : s[2]
    command += '-D' + define
  endforeach

  bvh_bins += custom_target(
    _binary_name,
    input : shader_preproc,
    output : _binary_name,
    command : [prog_ctn, '-h', '@INPUT@', '-o', '@OUTPUT@'],
  )
endforeach
