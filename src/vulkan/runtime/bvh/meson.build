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

bvh_shaders = [
  [
    'hploc_internal.c',
    'hploc_internal',
  ],
  [
    'id_prefix_sum.c',
    'id_prefix_sum',
  ],
  [
    'lbvh_generate_ir.c',
    'lbvh_generate_ir',
  ],
  [
    'lbvh_main.c',
    'lbvh_main',
  ],
  [
    'leaf.c',
    'leaf',
  ],
  [
    'morton_sort.c',
    'morton_sort_32',
    [ 'MORTON_SORT_WORKGROUP_SIZE=512',
      'MORTON_SORT_KVS_PER_THREAD=2',
     ]
  ],
  [
    'morton_sort.c',
    'morton_sort_64',
    [ 'MORTON_SORT_WORKGROUP_SIZE=512',
      'MORTON_SORT_KVS_PER_THREAD=2',
      'MORTON_SORT_KEY64=1' ]
  ],
  [
    'pair_triangles.c',
    'pair_triangles',
  ],
  [
    'ploc_internal.c',
    'ploc_internal',
  ],
]

vk_bvh_include_dirs = include_directories('.')

bvh_bins = []
foreach s : bvh_shaders
  _src_name = s[0]
  _preproc_name = '@0@_preproc.c'.format(s[0])
  _binary_name = '@0@_nir.bin'.format(s[1])

  extra_flags = []
  if s.length() > 2
    foreach def : s[2]
      extra_flags += [ '-D' + def ]
    endforeach
  endif

  shader_preproc = meson.get_compiler('c').preprocess(
    _src_name,
    include_directories: [ ctn_includes ],
    compile_args: ctn_preprocess_flags + extra_flags,
    output: _preproc_name,
    depends: prog_ctn
  )

  bvh_bins += custom_target(
    _binary_name,
    input : shader_preproc,
    output : _binary_name,
    command : [prog_ctn, '-h', '@INPUT@', '-o', '@OUTPUT@'],
  )
endforeach
