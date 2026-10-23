/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

use std::ffi::{c_char, CStr};
use std::ptr;
use std::sync::Once;

use llvm_sys::core::{
    LLVMContextCreate, LLVMContextDispose, LLVMCreateBuilderInContext, LLVMDisposeBuilder,
    LLVMDisposeMessage, LLVMDisposeModule, LLVMModuleCreateWithNameInContext, LLVMSetTarget,
};
use llvm_sys::prelude::{LLVMBuilderRef, LLVMContextRef, LLVMModuleRef};
use llvm_sys::target::{
    LLVMDisposeTargetData, LLVMInitializeHexagonAsmPrinter, LLVMInitializeHexagonTarget,
    LLVMInitializeHexagonTargetInfo, LLVMInitializeHexagonTargetMC, LLVMSetModuleDataLayout,
    LLVMTargetDataRef,
};
use llvm_sys::target_machine::{
    LLVMCodeGenOptLevel, LLVMCodeModel, LLVMCreateTargetDataLayout, LLVMCreateTargetMachine,
    LLVMDisposeTargetMachine, LLVMGetTargetFromTriple, LLVMRelocMode, LLVMTargetMachineRef,
};

use crate::earthqaic_compute::EarthqaicComputeShader;
use crate::earthqaic_ml::EarthqaicMLSubgraph;
use crate::jit::error::JitError;
use crate::jit::nir::lower_nir;
use crate::jit::subgraph_llvm::lower_subgraph;

const HEXAGON_TRIPLE: &[u8] = b"hexagon\0";
const HEXAGON_ISA: &[u8] = b"hexagonv68\0";
const HEXAGON_FEATURES: &[u8] = b"+hvxv68,+hvx-ieee-fp\0";

pub(super) unsafe fn llvm_error_message(error: *mut c_char, fallback: &str) -> String {
    if error.is_null() {
        return fallback.to_string();
    }

    let message = unsafe { CStr::from_ptr(error) }
        .to_string_lossy()
        .into_owned();
    unsafe { LLVMDisposeMessage(error) };
    message
}

pub(super) struct LlvmTargetMachine(LLVMTargetMachineRef);

impl LlvmTargetMachine {
    pub(super) fn new() -> Result<Self, JitError> {
        static INITIALIZE_HEXAGON: Once = Once::new();
        INITIALIZE_HEXAGON.call_once(|| unsafe {
            LLVMInitializeHexagonTargetInfo();
            LLVMInitializeHexagonTarget();
            LLVMInitializeHexagonTargetMC();
            LLVMInitializeHexagonAsmPrinter();
        });

        let mut target = ptr::null_mut();
        let mut error = ptr::null_mut();
        let get_target = unsafe {
            LLVMGetTargetFromTriple(
                HEXAGON_TRIPLE.as_ptr() as *const c_char,
                &mut target,
                &mut error,
            )
        };
        if get_target != 0 {
            return Err(JitError::CompileError(unsafe {
                llvm_error_message(error, "Failed to get Hexagon LLVM target")
            }));
        }

        let target_machine = unsafe {
            LLVMCreateTargetMachine(
                target,
                HEXAGON_TRIPLE.as_ptr() as *const c_char,
                HEXAGON_ISA.as_ptr() as *const c_char,
                HEXAGON_FEATURES.as_ptr() as *const c_char,
                LLVMCodeGenOptLevel::LLVMCodeGenLevelDefault,
                LLVMRelocMode::LLVMRelocPIC,
                LLVMCodeModel::LLVMCodeModelDefault,
            )
        };
        if target_machine.is_null() {
            return Err(JitError::CompileError(
                "Failed to create Hexagon LLVM target machine".to_string(),
            ));
        }

        Ok(Self(target_machine))
    }

    pub(super) fn raw(&self) -> LLVMTargetMachineRef {
        self.0
    }

    pub(super) unsafe fn set_module_target(&self, module: LLVMModuleRef) {
        LLVMSetTarget(module, HEXAGON_TRIPLE.as_ptr() as *const c_char);
    }
}

impl Drop for LlvmTargetMachine {
    fn drop(&mut self) {
        unsafe { LLVMDisposeTargetMachine(self.0) };
    }
}

pub(super) struct LlvmTargetData(LLVMTargetDataRef);

impl LlvmTargetData {
    pub(super) fn new(target_machine: &LlvmTargetMachine) -> Result<Self, JitError> {
        let target_data = unsafe { LLVMCreateTargetDataLayout(target_machine.raw()) };
        if target_data.is_null() {
            return Err(JitError::CompileError(
                "Failed to create Hexagon LLVM target data".to_string(),
            ));
        }

        Ok(Self(target_data))
    }

    pub(super) unsafe fn set_module_layout(&self, module: LLVMModuleRef) {
        unsafe { LLVMSetModuleDataLayout(module, self.0) };
    }
}

impl Drop for LlvmTargetData {
    fn drop(&mut self) {
        unsafe { LLVMDisposeTargetData(self.0) };
    }
}

pub(super) struct LlvmContext {
    raw: LLVMContextRef,
    target_data: LlvmTargetData,
    target_machine: LlvmTargetMachine,
}

impl LlvmContext {
    pub(super) fn new() -> Result<Self, JitError> {
        let target_machine = LlvmTargetMachine::new()?;
        let target_data = LlvmTargetData::new(&target_machine)?;
        let raw = unsafe { LLVMContextCreate() };
        if raw.is_null() {
            return Err(JitError::CompileError(
                "Failed to create LLVM context".to_string(),
            ));
        }

        Ok(Self {
            raw,
            target_data,
            target_machine,
        })
    }

    pub(super) fn raw(&self) -> LLVMContextRef {
        self.raw
    }

    pub(super) fn target_machine(&self) -> &LlvmTargetMachine {
        &self.target_machine
    }

    pub(super) fn create_module(&self, name: &CStr) -> LLVMModuleRef {
        let module = unsafe { LLVMModuleCreateWithNameInContext(name.as_ptr(), self.raw) };
        unsafe { self.target_machine.set_module_target(module) };
        unsafe { self.target_data.set_module_layout(module) };
        module
    }

    pub(super) fn create_subgraph_module(&self, subgraph: &EarthqaicMLSubgraph) -> LlvmModule<'_> {
        unsafe { LlvmModule::new(self, lower_subgraph(self, subgraph)) }
    }

    pub(super) fn create_nir_module(&self, shader: &EarthqaicComputeShader) -> LlvmModule<'_> {
        unsafe {
            let nir = (*shader).base.ir.nir;
            LlvmModule::new(self, lower_nir(self, nir))
        }
    }
}

impl Drop for LlvmContext {
    fn drop(&mut self) {
        unsafe { LLVMContextDispose(self.raw) };
    }
}

pub(super) struct LlvmBuilder<'context> {
    raw: LLVMBuilderRef,
    _context: &'context LlvmContext,
}

impl<'context> LlvmBuilder<'context> {
    pub(super) fn new(context: &'context LlvmContext) -> Self {
        Self {
            raw: unsafe { LLVMCreateBuilderInContext(context.raw()) },
            _context: context,
        }
    }

    pub(super) fn raw(&self) -> LLVMBuilderRef {
        self.raw
    }
}

impl<'context> Drop for LlvmBuilder<'context> {
    fn drop(&mut self) {
        unsafe { LLVMDisposeBuilder(self.raw) };
    }
}

pub(super) struct LlvmModule<'context> {
    raw: LLVMModuleRef,
    _context: &'context LlvmContext,
}

impl<'context> LlvmModule<'context> {
    pub(super) unsafe fn new(context: &'context LlvmContext, raw: LLVMModuleRef) -> Self {
        Self {
            raw,
            _context: context,
        }
    }

    pub(super) fn raw(&self) -> LLVMModuleRef {
        self.raw
    }

    pub(super) fn target_machine(&self) -> &LlvmTargetMachine {
        self._context.target_machine()
    }
}

impl<'context> Drop for LlvmModule<'context> {
    fn drop(&mut self) {
        unsafe { LLVMDisposeModule(self.raw) };
    }
}
