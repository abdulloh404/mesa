# Copyright 2026 Advanced Micro Devices, Inc.
# SPDX-License-Identifier: MIT

# NVE Component Build

nve_files = files(
  # NVE core
  'src/nve.cpp',
  'src/nve_enc.cpp',

  'src/nve_dec.cpp',
  'src/nve_jpeg.cpp',
  'src/mmlib_nve_dec.cpp',
  'src/mmlib_nve_jpeg.cpp',

  # NVE encoder infrastructure
  'enc/enccommandbuilder.cpp',
  'enc/enccommandbuilder.h',
  'enc/enccommandpacker.cpp',
  'enc/enccommandpacker.h',
  'enc/enccommondefines.h',
  'enc/encconfig.cpp',
  'enc/encconfig.h',
  'enc/encentropyencoder.cpp',
  'enc/encentropyencoder.h',
  'enc/encutility.cpp',
  'enc/encutility.h',

  # AV1 encoder
  'enc/encav1cdfdefaulttables.h',
  'enc/encav1config.cpp',
  'enc/encav1config.h',
  'enc/encav1encoder.cpp',
  'enc/encav1encoder.h',
  'enc/encav1headerencoder.cpp',
  'enc/encav1headerencoder.h',
  'enc/encav1tileconfig.cpp',
  'enc/encav1tileconfig.h',

  # AVC encoder
  'enc/encavcconfig.cpp',
  'enc/encavcconfig.h',
  'enc/encavcencoder.cpp',
  'enc/encavcencoder.h',
  'enc/encavcheaderencoder.cpp',
  'enc/encavcheaderencoder.h',

  # HEVC encoder
  'enc/enchevcconfig.cpp',
  'enc/enchevcconfig.h',
  'enc/enchevcencoder.cpp',
  'enc/enchevcencoder.h',
  'enc/enchevcheaderencoder.cpp',
  'enc/enchevcheaderencoder.h',

  # NVE command packers
  'enc/encnvecommandpacker.cpp',
  'enc/encnvecommandpacker.h',
)

nve_inc = include_directories(
  'inc',
  'inc/fw',
)

# nve component defines
nve_defines = [
  '-DMMLIB_BUILD_NVE=1',
]
