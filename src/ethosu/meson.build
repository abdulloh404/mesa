# Copyright © 2018 Rob Clark
# Copyright © 2019 Collabora
# SPDX-License-Identifier: MIT

inc_ethosu = include_directories([
   '.',
])

#compile_args_panfrost = [
#  '-Wno-pointer-arith'
#]

subdir('perfcntrs')

if with_perfetto and (with_datasources.contains('ethosu') or with_datasources.contains('auto'))
  subdir('ds')
endif
