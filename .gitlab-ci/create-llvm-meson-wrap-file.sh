#!/usr/bin/env bash

set -exu

# Early check for required env variables, relies on `set -u`
: "$ANDROID_LLVM_ARTIFACT_NAME"

# if DEST_DIR is not set, assing an empty value, this prevents -u to fail
: "${DEST_DIR:=}"

# TODO, check if meson can do the download and wrap file generation for us.

LLVM_INSTALL_PREFIX="${DEST_DIR}/${ANDROID_LLVM_ARTIFACT_NAME}"

if [ ! -d "$LLVM_INSTALL_PREFIX" ]; then
  echo "Cannot find an LLVM build in $LLVM_INSTALL_PREFIX" 1>&2
  exit 1
fi

mkdir -p subprojects/llvm

cat << EOF > subprojects/llvm/meson.build
project('llvm', ['cpp'])

cpp = meson.get_compiler('cpp')

_deps = []
_search = join_paths('$LLVM_INSTALL_PREFIX', 'lib')

foreach d: [
  'LLVMAggressiveInstCombine',
  'LLVMAMDGPUAsmParser',
  'LLVMAMDGPUCodeGen',
  'LLVMAMDGPUDesc',
  'LLVMAMDGPUDisassembler',
  'LLVMAMDGPUInfo',
  'LLVMAMDGPUTargetMCA',
  'LLVMAMDGPUUtils',
  'LLVMAnalysis',
  'LLVMAsmParser',
  'LLVMAsmPrinter',
  'LLVMBinaryFormat',
  'LLVMBitReader',
  'LLVMBitstreamReader',
  'LLVMBitWriter',
  'LLVMCFGuard',
  'LLVMCFIVerify',
  'LLVMCodeGen',
  'LLVMCodeGenTypes',
  'LLVMCore',
  'LLVMCoroutines',
  'LLVMCoverage',
  'LLVMDebugInfoBTF',
  'LLVMDebugInfoCodeView',
  'LLVMDebuginfod',
  'LLVMDebugInfoDWARF',
  'LLVMDebugInfoGSYM',
  'LLVMDebugInfoLogicalView',
  'LLVMDebugInfoMSF',
  'LLVMDebugInfoPDB',
  'LLVMDemangle',
  'LLVMDiff',
  'LLVMDlltoolDriver',
  'LLVMDWARFLinker',
  'LLVMDWARFLinkerClassic',
  'LLVMDWARFLinkerParallel',
  'LLVMDWP',
  'LLVMExecutionEngine',
  'LLVMExegesis',
  'LLVMExegesisX86',
  'LLVMExtensions',
  'LLVMFileCheck',
  'LLVMFrontendDriver',
  'LLVMFrontendHLSL',
  'LLVMFrontendOffloading',
  'LLVMFrontendOpenACC',
  'LLVMFrontendOpenMP',
  'LLVMFuzzerCLI',
  'LLVMFuzzMutate',
  'LLVMGlobalISel',
  'LLVMHipStdPar',
  'LLVMInstCombine',
  'LLVMInstrumentation',
  'LLVMInterfaceStub',
  'LLVMInterpreter',
  'LLVMipo',
  'LLVMIRPrinter',
  'LLVMIRReader',
  'LLVMJITLink',
  'LLVMLibDriver',
  'LLVMLineEditor',
  'LLVMLinker',
  'LLVMLTO',
  'LLVMMC',
  'LLVMMCA',
  'LLVMMCDisassembler',
  'LLVMMCJIT',
  'LLVMMCParser',
  'LLVMMIRParser',
  'LLVMObjCARCOpts',
  'LLVMObjCopy',
  'LLVMObject',
  'LLVMObjectYAML',
  'LLVMOption',
  'LLVMOrcDebugging',
  'LLVMOrcJIT',
  'LLVMOrcShared',
  'LLVMOrcTargetProcess',
  'LLVMPasses',
  'LLVMProfileData',
  'LLVMRemarks',
  'LLVMRuntimeDyld',
  'LLVMScalarOpts',
  'LLVMSelectionDAG',
  'LLVMSupport',
  'LLVMSymbolize',
  'LLVMTableGen',
  'LLVMTableGenCommon',
  'LLVMTarget',
  'LLVMTargetParser',
  'LLVMTextAPI',
  'LLVMTextAPIBinaryReader',
  'LLVMTransformUtils',
  'LLVMVectorize',
  'LLVMWindowsDriver',
  'LLVMWindowsManifest',
  'LLVMX86AsmParser',
  'LLVMX86CodeGen',
  'LLVMX86Desc',
  'LLVMX86Disassembler',
  'LLVMX86Info',
  'LLVMX86TargetMCA',
  'LLVMXRay']
  _deps += cpp.find_library(d, dirs : _search)
endforeach

dep_llvm = declare_dependency(
  include_directories : include_directories('$LLVM_INSTALL_PREFIX/include'),
  dependencies : _deps,
  version : '$(sed -n -e 's/^#define LLVM_VERSION_STRING "\([^"]*\)".*/\1/p' "${LLVM_INSTALL_PREFIX}/include/llvm/Config/llvm-config.h" )',
)

has_rtti = false
irbuilder_h = files('$LLVM_INSTALL_PREFIX/include/llvm/IR/IRBuilder.h')
EOF
