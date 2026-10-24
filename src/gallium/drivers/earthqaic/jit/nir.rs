/*
 * Copyright (c) Qualcomm Technologies, Inc. and/or its subsidiaries.
 * SPDX-License-Identifier: MIT
 */

use std::collections::HashMap;
use std::ffi::{CStr, CString};

use earthqaic_rs_bindings::*;

use crate::jit::llvm::{LlvmBuilder, LlvmContext};
use llvm_sys::core::*;
use llvm_sys::prelude::*;
use llvm_sys::LLVMIntPredicate;

struct BuildContext {
    context: LLVMContextRef,
    module: LLVMModuleRef,
    builder: LLVMBuilderRef,
    kernel: LLVMValueRef,
    kernel_params: Vec<KernelParamDesc>,
    llvm_var_map: HashMap<u32, LLVMValueRef>,
    llvm_block_map: HashMap<u32, LLVMBasicBlockRef>,
}

#[derive(Clone, Copy)]
struct KernelParamDesc {
    ssa_index: u32,
    llvm_ty: LLVMTypeRef,
    input_offset: u64,
}

// LLVM's C API requires a non-null, nul-terminated name for most builder
// calls, even when the name is purely diagnostic (dumps/-print-after-all).
// This wraps the CString::new(...).unwrap().as_ptr() dance used at nearly
// every call site.
fn cstr(name: &str) -> CString {
    CString::new(name).unwrap()
}

unsafe fn llvm_int_type(context: LLVMContextRef, bit_size: u8) -> Option<LLVMTypeRef> {
    match bit_size {
        1 => Some(LLVMInt1TypeInContext(context)),
        8 => Some(LLVMInt8TypeInContext(context)),
        16 => Some(LLVMInt16TypeInContext(context)),
        32 => Some(LLVMInt32TypeInContext(context)),
        64 => Some(LLVMInt64TypeInContext(context)),
        _ => None,
    }
}

unsafe fn llvm_float_type(context: LLVMContextRef, bit_size: u8) -> Option<LLVMTypeRef> {
    match bit_size {
        16 => Some(LLVMHalfTypeInContext(context)),
        32 => Some(LLVMFloatTypeInContext(context)),
        64 => Some(LLVMDoubleTypeInContext(context)),
        _ => None,
    }
}

unsafe fn add_constant_load(inst: *mut nir_load_const_instr, build_context: &mut BuildContext) {
    let context = build_context.context;
    let llvm_var_map = &mut build_context.llvm_var_map;

    let dest = (*inst).def;
    let value_ptr = (*inst).value.as_ptr() as *const nir_const_value;

    let num_components = (*inst).def.num_components;
    let bit_size = (*inst).def.bit_size;

    if num_components != 1 {
        eqaic_eprintln!(
            "Vector constants with {} components are not supported",
            num_components
        );
        let poison = LLVMGetPoison(LLVMInt32TypeInContext(context));
        llvm_var_map.insert(dest.index, poison);
        return;
    }

    let Some(llvm_ty) = llvm_int_type(context, bit_size) else {
        eqaic_eprintln!(
            "Integer constants with bit size {} are not supported",
            bit_size
        );
        let poison = LLVMGetPoison(LLVMInt32TypeInContext(context));
        llvm_var_map.insert(dest.index, poison);
        return;
    };
    // bit_size was validated by llvm_int_type above.
    let value = nir_const_value_as_uint(*value_ptr, bit_size.into());

    // LLVMConstInt consumes an unsigned bit pattern. Signedness is supplied by
    // the operation using the constant, not by the constant itself.
    let var = LLVMConstInt(llvm_ty, value, 0);
    llvm_var_map.insert(dest.index, var);
}

unsafe fn print_intrinsic_instr(inst: *mut nir_intrinsic_instr) {
    let dest = (*inst).def;
    let src_ptr = (*inst).src.as_ptr() as *const nir_src;

    // Like ALU instructions, intrinsics can be used to index nir_intrinsics_infos array
    let op_info = nir_intrinsic_infos[(*inst).intrinsic as usize];
    let op_name = std::ffi::CStr::from_ptr(op_info.name).to_str().unwrap();
    let src_count = op_info.num_srcs;

    // Maybe impl display for nir_alu_instr?
    let mut inst_str: String = format!("INTRINSIC {} = {:?}(", dest.index, op_name);
    for i in 0..src_count {
        inst_str += {
            let ssa = (*(src_ptr.wrapping_add(i as usize))).ssa;
            let src = (*ssa).index;
            &src.to_string()
        };
        if i < src_count - 1 {
            inst_str += ", ";
        }
    }
    inst_str += ")";
    eqaic_debugln!("{}", inst_str);
}

unsafe fn add_intrinsic_instr(inst: *mut nir_intrinsic_instr, build_context: &mut BuildContext) {
    let module = build_context.module;
    let context = build_context.context;
    let builder = build_context.builder;
    let llvm_var_map = &mut build_context.llvm_var_map;
    let kernel = build_context.kernel;

    let i32_ty = LLVMInt32TypeInContext(context);

    let dest = (*inst).def;
    let src_ptr = (*inst).src.as_ptr() as *const nir_src;

    // Since we are passing get_global_id as the first kernel parameter:
    //
    // load_workgroup_size is going to load const 0 into dest
    // load_workgroup_id is going to load const 0 into dest
    // load_local_invocation_id is going to load the first kernel parameter into dest
    //
    // i = get_global_id(0) expands to:
    //   1 = load_workgroup_size()
    //   2 = load_workgroup_id()
    //   3 = load_local_invocation_id()
    //   4 = imul(2, 1)
    //   5 = add(3, 4) <-- 5 represents i
    //
    // Thus, the value of 3 must come from the first kernel parameter, implying 4 must be 0.
    match (*inst).intrinsic {
        nir_intrinsic_op_nir_intrinsic_load_kernel_input => {
            let _ = llvm_var_map.get(&dest.index).unwrap();
        }
        nir_intrinsic_op_nir_intrinsic_load_workgroup_size => {
            let var = LLVMConstInt(i32_ty, 0, 0);
            llvm_var_map.insert(dest.index, var);
        }
        nir_intrinsic_op_nir_intrinsic_load_workgroup_id => {
            let var = LLVMConstInt(i32_ty, 0, 0);
            llvm_var_map.insert(dest.index, var);
        }
        nir_intrinsic_op_nir_intrinsic_load_base_workgroup_id => {
            let var = LLVMConstInt(i32_ty, 0, 0);
            llvm_var_map.insert(dest.index, var);
        }
        nir_intrinsic_op_nir_intrinsic_load_local_invocation_id => {
            let input_param = LLVMGetParam(kernel, 0);
            llvm_var_map.insert(dest.index, input_param);
        }
        nir_intrinsic_op_nir_intrinsic_load_global_invocation_index => {
            let input_param = LLVMGetParam(kernel, 0);
            llvm_var_map.insert(dest.index, input_param);
        }
        nir_intrinsic_op_nir_intrinsic_load_global
        | nir_intrinsic_op_nir_intrinsic_load_global_constant => {
            let src_ssa_index = (*(*src_ptr).ssa).index;
            let src_ref = llvm_var_map.get(&src_ssa_index).unwrap();
            let Some(value_ty) = llvm_int_type(context, dest.bit_size) else {
                eqaic_eprintln!(
                    "Global loads with bit size {} are not supported",
                    dest.bit_size
                );
                let poison = LLVMGetPoison(i32_ty);
                llvm_var_map.insert(dest.index, poison);
                return;
            };
            let ptr_name = cstr("global_ptr");
            let value_ptr_ty = LLVMPointerType(value_ty, 0);
            let ptr = LLVMBuildIntToPtr(builder, *src_ref, value_ptr_ty, ptr_name.as_ptr());
            let val_name = cstr("global_value");
            let val = LLVMBuildLoad2(builder, value_ty, ptr, val_name.as_ptr());
            LLVMSetAlignment(val, nir_intrinsic_align(inst));
            llvm_var_map.insert(dest.index, val);
        }
        nir_intrinsic_op_nir_intrinsic_store_global => {
            // Value to store
            let src1_ssa_index = (*(*src_ptr.wrapping_add(0)).ssa).index;
            let src1_ref = llvm_var_map.get(&src1_ssa_index).unwrap();
            // Location to store value
            let src2_ssa_index = (*(*src_ptr.wrapping_add(1)).ssa).index;
            let src2_ref = llvm_var_map.get(&src2_ssa_index).unwrap();

            let value_ty = LLVMTypeOf(*src1_ref);
            let ptr_name = cstr("global_ptr");
            let value_ptr_ty = LLVMPointerType(value_ty, 0);
            let ptr = LLVMBuildIntToPtr(builder, *src2_ref, value_ptr_ty, ptr_name.as_ptr());
            let store = LLVMBuildStore(builder, *src1_ref, ptr);
            LLVMSetAlignment(store, nir_intrinsic_align(inst));
        }
        _ => {
            eqaic_eprintln!("NIR intrinsic {} not supported", (*inst).intrinsic);
            print_intrinsic_instr(inst);

            // Store the destination as a poisoned value in the mapping
            // This ensures that looking up the destination in subsequent
            // instructions doesnt fault.
            let poison = LLVMGetPoison(i32_ty);
            llvm_var_map.insert(dest.index, poison);

            // Purposely create an invalid instruction to force the verifier
            // to fail.
            let fty = LLVMFunctionType(
                llvm_sys::core::LLVMVoidTypeInContext(context),
                std::ptr::null_mut(),
                0,
                0,
            );
            let f = LLVMAddFunction(module, b"always_bad\0".as_ptr() as *const i8, fty);
            LLVMAppendBasicBlockInContext(context, f, b"broken\0".as_ptr() as *const i8);
        }
    }
}

unsafe fn get_alu_src_ssa_index(src_ptr: *const nir_alu_src, idx: usize) -> u32 {
    let nir_src = (*(src_ptr.wrapping_add(idx))).src;
    let ssa = nir_src.ssa;
    (*ssa).index
}

unsafe fn build_int_cast(
    builder: LLVMBuilderRef,
    context: LLVMContextRef,
    value: LLVMValueRef,
    dest_width: u8,
    signed: bool,
    name: &str,
) -> LLVMValueRef {
    let dest_ty = llvm_int_type(context, dest_width).unwrap();
    let name = cstr(name);

    // Truncates, sign/zero-extends, or returns value unchanged if the widths match.
    LLVMBuildIntCast2(builder, value, dest_ty, signed as LLVMBool, name.as_ptr())
}

unsafe fn as_float_value(
    builder: LLVMBuilderRef,
    context: LLVMContextRef,
    value: LLVMValueRef,
    bit_size: u8,
) -> LLVMValueRef {
    let float_ty = llvm_float_type(context, bit_size).unwrap();
    if LLVMTypeOf(value) == float_ty {
        value
    } else {
        LLVMBuildBitCast(builder, value, float_ty, cstr("as_float").as_ptr())
    }
}

// NIR defines integer division and remainder by zero as zero.  LLVM integer
// div/rem instructions do not have that behavior, so replace invalid divisors
// before emitting them and retain a predicate to select the NIR result later.
unsafe fn build_safe_divisor(
    builder: LLVMBuilderRef,
    lhs: LLVMValueRef,
    rhs: LLVMValueRef,
    signed: bool,
) -> (LLVMValueRef, LLVMValueRef) {
    let ty = LLVMTypeOf(lhs);
    let zero = LLVMConstNull(ty);
    let one = LLVMConstInt(ty, 1, 0);
    let rhs_is_zero = LLVMBuildICmp(
        builder,
        LLVMIntPredicate::LLVMIntEQ,
        rhs,
        zero,
        cstr("div_by_zero").as_ptr(),
    );
    let invalid = if signed {
        let width = LLVMGetIntTypeWidth(ty);
        let signed_min = LLVMConstInt(ty, 1u64 << (width - 1), 0);
        let minus_one = LLVMConstAllOnes(ty);
        let lhs_is_min = LLVMBuildICmp(
            builder,
            LLVMIntPredicate::LLVMIntEQ,
            lhs,
            signed_min,
            cstr("").as_ptr(),
        );
        let rhs_is_minus_one = LLVMBuildICmp(
            builder,
            LLVMIntPredicate::LLVMIntEQ,
            rhs,
            minus_one,
            cstr("").as_ptr(),
        );
        let overflow = LLVMBuildAnd(
            builder,
            lhs_is_min,
            rhs_is_minus_one,
            cstr("div_overflow").as_ptr(),
        );
        LLVMBuildOr(
            builder,
            rhs_is_zero,
            overflow,
            cstr("invalid_divrem").as_ptr(),
        )
    } else {
        rhs_is_zero
    };

    let safe_rhs = LLVMBuildSelect(builder, invalid, one, rhs, cstr("safe_divisor").as_ptr());
    (invalid, safe_rhs)
}

// NIR imod has the sign of its divisor, unlike LLVM's signed remainder.
unsafe fn build_imod(
    builder: LLVMBuilderRef,
    lhs: LLVMValueRef,
    safe_rhs: LLVMValueRef,
    raw_remainder: LLVMValueRef,
) -> LLVMValueRef {
    let zero = LLVMConstNull(LLVMTypeOf(lhs));
    let rem_is_zero = LLVMBuildICmp(
        builder,
        LLVMIntPredicate::LLVMIntEQ,
        raw_remainder,
        zero,
        cstr("").as_ptr(),
    );
    let lhs_nonnegative = LLVMBuildICmp(
        builder,
        LLVMIntPredicate::LLVMIntSGE,
        lhs,
        zero,
        cstr("").as_ptr(),
    );
    let rhs_nonnegative = LLVMBuildICmp(
        builder,
        LLVMIntPredicate::LLVMIntSGE,
        safe_rhs,
        zero,
        cstr("").as_ptr(),
    );
    let same_sign = LLVMBuildICmp(
        builder,
        LLVMIntPredicate::LLVMIntEQ,
        lhs_nonnegative,
        rhs_nonnegative,
        cstr("").as_ptr(),
    );
    let keep_remainder = LLVMBuildOr(builder, rem_is_zero, same_sign, cstr("").as_ptr());
    let adjusted = LLVMBuildAdd(builder, raw_remainder, safe_rhs, cstr("").as_ptr());
    LLVMBuildSelect(
        builder,
        keep_remainder,
        raw_remainder,
        adjusted,
        cstr("imod").as_ptr(),
    )
}

unsafe fn build_divrem(
    builder: LLVMBuilderRef,
    lhs: LLVMValueRef,
    rhs: LLVMValueRef,
    op: nir_op,
) -> LLVMValueRef {
    let ty = LLVMTypeOf(lhs);
    let zero = LLVMConstNull(ty);
    let signed = op == nir_op_nir_op_idiv || op == nir_op_nir_op_irem || op == nir_op_nir_op_imod;
    let (invalid, safe_rhs) = build_safe_divisor(builder, lhs, rhs, signed);
    let raw = match op {
        nir_op_nir_op_idiv => LLVMBuildSDiv(builder, lhs, safe_rhs, cstr("idiv").as_ptr()),
        nir_op_nir_op_udiv => LLVMBuildUDiv(builder, lhs, safe_rhs, cstr("udiv").as_ptr()),
        nir_op_nir_op_irem | nir_op_nir_op_imod => {
            LLVMBuildSRem(builder, lhs, safe_rhs, cstr("irem").as_ptr())
        }
        nir_op_nir_op_umod => LLVMBuildURem(builder, lhs, safe_rhs, cstr("umod").as_ptr()),
        _ => unreachable!(),
    };

    let value = if op == nir_op_nir_op_imod {
        build_imod(builder, lhs, safe_rhs, raw)
    } else {
        raw
    };

    LLVMBuildSelect(builder, invalid, zero, value, cstr("divrem").as_ptr())
}

unsafe fn print_alu_instr(inst: *mut nir_alu_instr) {
    let dest = (*inst).def;
    let src_ptr = (*inst).src.as_ptr() as *const nir_alu_src;

    // ALU instruction opcodes can be used to index nir_op_infos array
    let op_info = nir_op_infos[(*inst).op as usize];
    let op_name = std::ffi::CStr::from_ptr(op_info.name).to_str().unwrap();
    let src_count = op_info.num_inputs;

    // Maybe impl display for nir_alu_instr?
    let mut inst_str: String = format!("ALU {} = {:?}(", dest.index, op_name);
    for i in 0..src_count {
        inst_str += &get_alu_src_ssa_index(src_ptr, i as usize).to_string();
        if i < src_count - 1 {
            inst_str += ", ";
        }
    }
    inst_str += ")";
    eqaic_debugln!("{}", inst_str);
}

unsafe fn add_alu_instr(inst: *mut nir_alu_instr, build_context: &mut BuildContext) {
    let module = build_context.module;
    let context = build_context.context;
    let builder = build_context.builder;
    let llvm_var_map = &mut build_context.llvm_var_map;

    let dest = (*inst).def;
    let src_ptr = (*inst).src.as_ptr() as *const nir_alu_src;

    let i32_ty = LLVMInt32TypeInContext(context);

    // TODO: check src_count?
    match (*inst).op {
        nir_op_nir_op_imul => {
            let src1_ref = llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();

            let name = cstr("imul");
            let product = LLVMBuildMul(builder, *src1_ref, *src2_ref, name.as_ptr());

            llvm_var_map.insert(dest.index, product);
        }
        nir_op_nir_op_iadd => {
            let src1_ref = llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();

            let name = cstr("iadd");
            let sum = LLVMBuildAdd(builder, *src1_ref, *src2_ref, name.as_ptr());

            llvm_var_map.insert(dest.index, sum);
        }
        nir_op_nir_op_isub => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let result = LLVMBuildSub(builder, src1_ref, src2_ref, cstr("isub").as_ptr());
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_ineg => {
            let src_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let result = LLVMBuildNeg(builder, src_ref, cstr("ineg").as_ptr());
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_idiv | nir_op_nir_op_udiv | nir_op_nir_op_irem | nir_op_nir_op_imod
        | nir_op_nir_op_umod => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let result = build_divrem(builder, src1_ref, src2_ref, (*inst).op);
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_iand | nir_op_nir_op_ior | nir_op_nir_op_ixor => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let name = cstr("bitwise");
            let result = match (*inst).op {
                nir_op_nir_op_iand => LLVMBuildAnd(builder, src1_ref, src2_ref, name.as_ptr()),
                nir_op_nir_op_ior => LLVMBuildOr(builder, src1_ref, src2_ref, name.as_ptr()),
                nir_op_nir_op_ixor => LLVMBuildXor(builder, src1_ref, src2_ref, name.as_ptr()),
                _ => unreachable!(),
            };
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_inot => {
            let src_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let result = LLVMBuildNot(builder, src_ref, cstr("inot").as_ptr());
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_ieq | nir_op_nir_op_ine | nir_op_nir_op_ilt | nir_op_nir_op_ige
        | nir_op_nir_op_ult | nir_op_nir_op_uge => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let predicate = match (*inst).op {
                nir_op_nir_op_ieq => LLVMIntPredicate::LLVMIntEQ,
                nir_op_nir_op_ine => LLVMIntPredicate::LLVMIntNE,
                nir_op_nir_op_ilt => LLVMIntPredicate::LLVMIntSLT,
                nir_op_nir_op_ige => LLVMIntPredicate::LLVMIntSGE,
                nir_op_nir_op_ult => LLVMIntPredicate::LLVMIntULT,
                nir_op_nir_op_uge => LLVMIntPredicate::LLVMIntUGE,
                _ => unreachable!(),
            };
            let cmp = LLVMBuildICmp(
                builder,
                predicate,
                src1_ref,
                src2_ref,
                cstr("icmp").as_ptr(),
            );

            llvm_var_map.insert(dest.index, cmp);
        }
        nir_op_nir_op_bcsel | nir_op_nir_op_b32csel => {
            let cond_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let true_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let false_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 2))
                .unwrap();
            let condition = if LLVMGetIntTypeWidth(LLVMTypeOf(cond_ref)) == 1 {
                cond_ref
            } else {
                LLVMBuildICmp(
                    builder,
                    LLVMIntPredicate::LLVMIntNE,
                    cond_ref,
                    LLVMConstNull(LLVMTypeOf(cond_ref)),
                    cstr("select_condition").as_ptr(),
                )
            };
            let result = LLVMBuildSelect(
                builder,
                condition,
                true_ref,
                false_ref,
                cstr("bcsel").as_ptr(),
            );
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_i2i8 | nir_op_nir_op_i2i16 | nir_op_nir_op_i2i32 | nir_op_nir_op_i2i64 => {
            let src_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let result = build_int_cast(
                builder,
                context,
                src_ref,
                dest.bit_size,
                true,
                "signed_cast",
            );
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_ishl | nir_op_nir_op_ishr | nir_op_nir_op_ushr => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let shift_mask = LLVMConstInt(
                LLVMTypeOf(src2_ref),
                dest.bit_size.saturating_sub(1) as u64,
                0,
            );
            let masked_shift =
                LLVMBuildAnd(builder, src2_ref, shift_mask, cstr("shift_mask").as_ptr());
            let shift = build_int_cast(
                builder,
                context,
                masked_shift,
                dest.bit_size,
                false,
                "shift_width",
            );
            let result = match (*inst).op {
                nir_op_nir_op_ishl => LLVMBuildShl(builder, src1_ref, shift, cstr("ishl").as_ptr()),
                nir_op_nir_op_ishr => {
                    LLVMBuildAShr(builder, src1_ref, shift, cstr("ishr").as_ptr())
                }
                nir_op_nir_op_ushr => {
                    LLVMBuildLShr(builder, src1_ref, shift, cstr("ushr").as_ptr())
                }
                _ => unreachable!(),
            };

            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_fmul => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let src1_ref = as_float_value(builder, context, src1_ref, dest.bit_size);
            let src2_ref = as_float_value(builder, context, src2_ref, dest.bit_size);

            let name = cstr("fmul");
            let product = LLVMBuildFMul(builder, src1_ref, src2_ref, name.as_ptr());

            llvm_var_map.insert(dest.index, product);
        }
        nir_op_nir_op_fadd => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let src1_ref = as_float_value(builder, context, src1_ref, dest.bit_size);
            let src2_ref = as_float_value(builder, context, src2_ref, dest.bit_size);
            let name = cstr("fadd");
            let sum = LLVMBuildFAdd(builder, src1_ref, src2_ref, name.as_ptr());
            llvm_var_map.insert(dest.index, sum);
        }
        nir_op_nir_op_fsub => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let src1_ref = as_float_value(builder, context, src1_ref, dest.bit_size);
            let src2_ref = as_float_value(builder, context, src2_ref, dest.bit_size);
            let name = cstr("fsub");
            let diff = LLVMBuildFSub(builder, src1_ref, src2_ref, name.as_ptr());
            llvm_var_map.insert(dest.index, diff);
        }
        nir_op_nir_op_fdiv => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src2_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 1))
                .unwrap();
            let src1_ref = as_float_value(builder, context, src1_ref, dest.bit_size);
            let src2_ref = as_float_value(builder, context, src2_ref, dest.bit_size);
            let name = cstr("fdiv");
            let quot = LLVMBuildFDiv(builder, src1_ref, src2_ref, name.as_ptr());
            llvm_var_map.insert(dest.index, quot);
        }
        nir_op_nir_op_fneg => {
            let src1_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let src1_ref = as_float_value(builder, context, src1_ref, dest.bit_size);
            let name = cstr("fneg");
            let neg = LLVMBuildFNeg(builder, src1_ref, name.as_ptr());
            llvm_var_map.insert(dest.index, neg);
        }
        nir_op_nir_op_u2u8 | nir_op_nir_op_u2u16 | nir_op_nir_op_u2u32 | nir_op_nir_op_u2u64 => {
            let src_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let result = build_int_cast(
                builder,
                context,
                src_ref,
                dest.bit_size,
                false,
                "unsigned_cast",
            );
            llvm_var_map.insert(dest.index, result);
        }
        nir_op_nir_op_b2i8 | nir_op_nir_op_b2i16 | nir_op_nir_op_b2i32 | nir_op_nir_op_b2i64 => {
            let src_ref = *llvm_var_map
                .get(&get_alu_src_ssa_index(src_ptr, 0))
                .unwrap();
            let result = build_int_cast(
                builder,
                context,
                src_ref,
                dest.bit_size,
                false,
                "bool_to_int",
            );
            llvm_var_map.insert(dest.index, result);
        }
        _ => {
            eqaic_eprintln!("NIR op {} not supported.", (*inst).op);
            print_alu_instr(inst);

            // Store the destination as a poisoned value in the mapping
            // This ensures that looking up the destination in subsequent
            // instructions doesnt fault.
            let poison = LLVMGetPoison(i32_ty);
            llvm_var_map.insert(dest.index, poison);

            // Purposely create an invalid instruction to force the verifier
            // to fail.
            let fty = LLVMFunctionType(
                llvm_sys::core::LLVMVoidTypeInContext(context),
                std::ptr::null_mut(),
                0,
                0,
            );
            let f = LLVMAddFunction(module, b"always_bad\0".as_ptr() as *const i8, fty);
            LLVMAppendBasicBlockInContext(context, f, b"broken\0".as_ptr() as *const i8);
        }
    }
}

unsafe fn add_block(block: *mut nir_block, build_context: &mut BuildContext) {
    let builder = build_context.builder;

    let llvm_block = {
        let llvm_block_map = &mut build_context.llvm_block_map;
        llvm_block_map.get(&(*block).index).unwrap().clone()
    };
    LLVMPositionBuilderAtEnd(builder, llvm_block);

    let mut inst_node = (*block).instr_list.head_sentinel.next;
    while !(*inst_node).next.is_null() {
        let inst = inst_node as *mut nir_instr;

        match (*(inst as *mut nir_instr)).type_ {
            nir_instr_type_nir_instr_type_alu => {
                let typed_instr = inst as *mut nir_instr as *mut nir_alu_instr;
                add_alu_instr(typed_instr, build_context);
            }
            nir_instr_type_nir_instr_type_deref => {
                let typed_instr = inst as *mut nir_instr as *mut nir_deref_instr;
                eqaic_debugln!("DEREF: {:?}", *typed_instr);
            }
            nir_instr_type_nir_instr_type_call => {
                let typed_instr = inst as *mut nir_instr as *mut nir_call_instr;
                eqaic_debugln!("CALL: {:?}", *typed_instr);
            }
            nir_instr_type_nir_instr_type_tex => {
                let typed_instr = inst as *mut nir_instr as *mut nir_tex_instr;
                eqaic_debugln!("TEX: {:?}", *typed_instr);
            }
            nir_instr_type_nir_instr_type_intrinsic => {
                let typed_instr = inst as *mut nir_instr as *mut nir_intrinsic_instr;
                add_intrinsic_instr(typed_instr, build_context);
            }
            nir_instr_type_nir_instr_type_load_const => {
                let typed_instr = inst as *mut nir_instr as *mut nir_load_const_instr;
                add_constant_load(typed_instr, build_context);
            }
            nir_instr_type_nir_instr_type_jump => {
                let typed_instr = inst as *mut nir_instr as *mut nir_jump_instr;
                eqaic_debugln!("JUMP: {:?}", *typed_instr);
            }
            nir_instr_type_nir_instr_type_undef => {
                let typed_instr = inst as *mut nir_instr as *mut nir_undef_instr;
                eqaic_debugln!("UNDEF: {:?}", *typed_instr);
            }
            nir_instr_type_nir_instr_type_phi => {
                let typed_instr = inst as *mut nir_instr as *mut nir_phi_instr;
                eqaic_debugln!("PHI: {:?}", *typed_instr);
            }
            _ => eqaic_eprintln!(
                "Unsupported nir_instr type: {}",
                (*(inst as *mut nir_instr)).type_
            ),
        }
        inst_node = (*inst_node).next;
    }
}

impl BuildContext {
    unsafe fn collect_kernel_params(
        &mut self,
        func_impl: *mut nir_function_impl,
    ) -> Result<(), JitError> {
        let context = self.context;
        let mut block = (*func_impl).body.head_sentinel.next as *mut nir_block;

        while !block.is_null() {
            let mut inst_node = (*block).instr_list.head_sentinel.next;
            while !(*inst_node).next.is_null() {
                let inst = inst_node as *mut nir_instr;
                inst_node = (*inst_node).next;

                if (*inst).type_ != nir_instr_type_nir_instr_type_intrinsic {
                    continue;
                }
                let intrinsic = inst as *mut nir_intrinsic_instr;
                if (*intrinsic).intrinsic != nir_intrinsic_op_nir_intrinsic_load_kernel_input {
                    continue;
                }

                let dest = (*intrinsic).def;
                if dest.num_components != 1 {
                    return Err(JitError::CompileError(format!(
                        "Kernel inputs with {} components are not supported",
                        dest.num_components
                    )));
                }

                let Some(llvm_ty) = llvm_int_type(context, dest.bit_size) else {
                    return Err(JitError::CompileError(format!(
                        "Kernel inputs with bit size {} are not supported",
                        dest.bit_size
                    )));
                };

                let offset_src = *(*intrinsic).src.as_ptr();
                if !nir_src_is_const(offset_src) {
                    return Err(JitError::CompileError(
                        "Dynamically indexed kernel inputs are not supported".to_string(),
                    ));
                }

                let input_offset =
                    nir_intrinsic_base(intrinsic) as u64 + nir_src_as_uint(offset_src);
                self.kernel_params.push(KernelParamDesc {
                    ssa_index: dest.index,
                    llvm_ty,
                    input_offset,
                });
            }
            block = nir_block_cf_tree_next(block);
        }

        Ok(())
    }
}

unsafe fn add_if(if_node: *mut nir_if, build_context: &mut BuildContext) {
    // Find condition
    let src: nir_src = (*if_node).condition;
    let src_ssa_index = (*src.ssa).index;
    let src_ref = {
        let llvm_var_map = &mut build_context.llvm_var_map;
        llvm_var_map.get(&src_ssa_index).unwrap().clone()
    };

    // Currently assuming the immediate then/else nodes are nir_blocks,
    // but what if they are other if/loop nodes?
    let mut then_node = (*if_node).then_list.head_sentinel.next;
    let then_cf_node = then_node as *mut nir_cf_node;
    assert!((*then_cf_node).type_ == nir_cf_node_type_nir_cf_node_block);
    let then_bb = {
        let block_id = (*(then_cf_node as *mut nir_block)).index;
        let llvm_block_map = &mut build_context.llvm_block_map;
        llvm_block_map.get(&block_id).unwrap().clone()
    };

    let mut else_node = (*if_node).else_list.head_sentinel.next;
    let else_cf_node = else_node as *mut nir_cf_node;
    assert!((*else_cf_node).type_ == nir_cf_node_type_nir_cf_node_block);
    let else_bb = {
        let block_id = (*(else_cf_node as *mut nir_block)).index;
        let llvm_block_map = &mut build_context.llvm_block_map;
        llvm_block_map.get(&block_id).unwrap().clone()
    };

    LLVMBuildCondBr(build_context.builder, src_ref, then_bb, else_bb);

    while !(*then_node).next.is_null() {
        add_cf_node_to_module(then_node as *mut nir_cf_node, build_context);
        then_node = (*then_node).next;
    }
    while !(*else_node).next.is_null() {
        add_cf_node_to_module(else_node as *mut nir_cf_node, build_context);
        else_node = (*else_node).next;
    }
}

unsafe fn add_cf_node_to_module(node: *mut nir_cf_node, build_context: &mut BuildContext) {
    match (*node).type_ {
        nir_cf_node_type_nir_cf_node_block => {
            add_block(node as *mut nir_block, build_context);
        }
        nir_cf_node_type_nir_cf_node_if => {
            add_if(node as *mut nir_if, build_context);
        }
        nir_cf_node_type_nir_cf_node_loop => {}
        nir_cf_node_type_nir_cf_node_function => {}
        _ => {
            eqaic_eprintln!("Unrecognized nir cf node type.");
        }
    }
}

unsafe fn build_kernel(nir: *mut nir_shader, build_context: &mut BuildContext) {
    let context = build_context.context;
    let module = build_context.module;
    let builder = build_context.builder;

    let void_ty = LLVMVoidTypeInContext(context);
    let i32_ty = LLVMInt32TypeInContext(context);

    // Bagin parsing compute kernel
    let func_impl = nir_shader_get_entrypoint(nir);

    // Blocks must be indexed before traversing the CFG
    nir_index_ssa_defs(func_impl);
    nir_index_blocks(func_impl);

    build_context.collect_kernel_params(func_impl)?;
    // The generated kernel receives the invocation ID before its user inputs.
    let mut kernel_param_tys = Vec::with_capacity(build_context.kernel_params.len() + 1);
    kernel_param_tys.push(i32_ty);
    kernel_param_tys.extend(
        build_context
            .kernel_params
            .iter()
            .map(|param| param.llvm_ty),
    );
    // TODO: currently assume kernel output is void (for now)
    let kernel_fn_ty = LLVMFunctionType(
        void_ty,
        kernel_param_tys.as_mut_ptr(),
        kernel_param_tys.len() as u32,
        0,
    );
    let kernel_name = cstr("kernel");
    let kernel = LLVMAddFunction(module, kernel_name.as_ptr(), kernel_fn_ty);
    build_context.kernel = kernel;
    for (param_idx, param) in build_context.kernel_params.iter().enumerate() {
        let input_param = LLVMGetParam(kernel, param_idx as u32 + 1);
        build_context
            .llvm_var_map
            .insert(param.ssa_index, input_param);
    }
    let mut block = (*func_impl).body.head_sentinel.next as *mut nir_block;
    while !block.is_null() {
        let block_id = (*block).index;
        let block_name = cstr(&format!("bb.{}", block_id));
        let llvm_block = LLVMAppendBasicBlockInContext(context, kernel, block_name.as_ptr());
        build_context.llvm_block_map.insert(block_id, llvm_block);
        block = nir_block_cf_tree_next(block);
    }

    // Based off of nir_foreach_block macro
    let mut block_cf = (*func_impl).body.head_sentinel.next;
    while !(*block_cf).next.is_null() {
        let cf_node = block_cf as *mut nir_cf_node;
        add_cf_node_to_module(cf_node, build_context);
        block_cf = (*block_cf).next;
    }

    let mut block = (*func_impl).body.head_sentinel.next as *mut nir_block;
    while !block.is_null() {
        let llvm_block = build_context
            .llvm_block_map
            .get(&(*block).index)
            .unwrap()
            .clone();
        let terminator = LLVMGetBasicBlockTerminator(llvm_block);
        // Block is not properly terminated, so add it
        if terminator.is_null() {
            let successor1: *mut nir_block = (*block).successors[0];
            let successor2: *mut nir_block = (*block).successors[1];
            // Final block, add return
            if successor1.is_null() && successor2.is_null() {
                LLVMPositionBuilderAtEnd(builder, llvm_block);
                LLVMBuildRetVoid(builder);
            }
            // Block has successor, go to it immediately
            else if successor2.is_null() {
                let successor1_id = (*successor1).index;
                // For some reason, there is an inaccessible BB at the end of the CFG
                // If there is one successor with no entry in the index, we can assume
                // we are currently at the final block.
                // Otherwise, if the index entry exists, add it as expected.
                if let Some(successor_bb) = build_context.llvm_block_map.get(&successor1_id) {
                    LLVMPositionBuilderAtEnd(builder, llvm_block);
                    LLVMBuildBr(builder, successor_bb.clone());
                } else {
                    LLVMPositionBuilderAtEnd(builder, llvm_block);
                    LLVMBuildRetVoid(builder);
                }
            }
            // Block has successors, but a terminator was not properly inserted
            else {
                eqaic_eprintln!("Unreachable!");
            }
        }
        block = nir_block_cf_tree_next(block);
    }
}

// Generate the harness function
// The JIT interface expects its entry point to have the following type:
//      (AicJitEntryPointConfig *, AicJitPointerArray *) -> uint32_t
unsafe fn build_harness(build_context: &mut BuildContext) {
    let context = build_context.context;
    let module = build_context.module;
    let builder = build_context.builder;
    let kernel = build_context.kernel;

    let i8_ty = LLVMInt8TypeInContext(context);
    let i16_ty = LLVMInt16TypeInContext(context);
    let i32_ty = LLVMInt32TypeInContext(context);
    let ptr_ty = LLVMPointerType(i8_ty, 0);
    let u64_ty = LLVMInt64TypeInContext(context);

    // struct AicJitPointerArray { i32, [0 x ptr] }
    let arr0_ty = LLVMArrayType2(ptr_ty, 0);

    let struct_name = cstr("struct.AicJitPointerArray");
    let struct_ty = LLVMStructCreateNamed(context, struct_name.as_ptr());

    let mut struct_fields = [i32_ty, arr0_ty];
    LLVMStructSetBody(struct_ty, struct_fields.as_mut_ptr(), 2, 0);

    let entry_cfg_name = cstr("struct.AicJitEntryPointConfig");
    let entry_cfg_ty = LLVMStructCreateNamed(context, entry_cfg_name.as_ptr());
    let mut entry_cfg_fields = [i32_ty, i32_ty, i32_ty, i32_ty, i32_ty, i32_ty];
    LLVMStructSetBody(
        entry_cfg_ty,
        entry_cfg_fields.as_mut_ptr(),
        entry_cfg_fields.len() as u32,
        0,
    );

    let mut harness_param_tys = [ptr_ty, ptr_ty];
    let harness_fn_ty = LLVMFunctionType(i32_ty, harness_param_tys.as_mut_ptr(), 2, 0);

    let harness_name = cstr("harness");
    let harness = LLVMAddFunction(module, harness_name.as_ptr(), harness_fn_ty);

    // Harness only needs one basic block to interpret pointers and call the kernel.
    let h_entry = LLVMAppendBasicBlockInContext(context, harness, cstr("entry").as_ptr());

    LLVMPositionBuilderAtEnd(builder, h_entry);

    let entry_cfg = LLVMGetParam(harness, 0);
    let ptr_array = LLVMGetParam(harness, 1);

    let ptr_array_addr = LLVMBuildAlloca(builder, ptr_ty, cstr("pointerArray.addr").as_ptr());

    LLVMBuildStore(builder, ptr_array, ptr_array_addr);

    let zero = LLVMConstInt(i32_ty, 0, 0);
    let get_ptr = |idx: LLVMValueRef| -> LLVMValueRef {
        let base = LLVMBuildLoad2(builder, ptr_ty, ptr_array_addr, cstr("").as_ptr());

        let gep1 = LLVMBuildInBoundsGEP2(
            builder,
            struct_ty,
            base,
            [zero, LLVMConstInt(i32_ty, 1, 0)].as_ptr() as *mut _,
            2,
            cstr("").as_ptr(),
        );

        let gep2 = LLVMBuildInBoundsGEP2(
            builder,
            arr0_ty,
            gep1,
            [zero, idx].as_ptr() as *mut _,
            2,
            cstr("").as_ptr(),
        );

        LLVMBuildLoad2(builder, ptr_ty, gep2, cstr("").as_ptr())
    };

    let get_entry_cfg_field = |idx: u64, name: &str| -> LLVMValueRef {
        let gep = LLVMBuildInBoundsGEP2(
            builder,
            entry_cfg_ty,
            entry_cfg,
            [zero, LLVMConstInt(i32_ty, idx, 0)].as_ptr() as *mut _,
            2,
            cstr("").as_ptr(),
        );
        LLVMBuildLoad2(builder, i32_ty, gep, cstr(name).as_ptr())
    };

    let num_global_buffers = build_context
        .kernel_params
        .iter()
        .filter(|param| param.llvm_ty == u64_ty)
        .count();

    let constant_buffer_count = if num_global_buffers != 0 {
        Some(get_entry_cfg_field(5, "constant_buffer_count"))
    } else {
        None
    };

    let cb_ptr = if build_context
        .kernel_params
        .iter()
        .any(|param| param.llvm_ty != u64_ty)
    {
        Some(get_ptr(zero))
    } else {
        None
    };

    let mut call_args = Vec::new();

    // Theoretically, all kernel parameter values should be passed in the constant
    // buffer, including pointers to global buffers. However, since the JitDevice
    // retains physical address handles for memory objects that are remapped by the
    // qshim at runtime, pointer values in the constant buffer point to (invalid)
    // physical addresses.
    //
    // Instead, we must iterate past pointer values store in the constant buffer.
    // To do so, we assume that any u64 kernel parameter type is a pointer to global
    // memory.
    //
    let mut data_ptr_idx = 0;

    for param in &build_context.kernel_params {
        let param_type = param.llvm_ty;
        // Assuming u64 types are pointers.
        // Since pointers cannot be stored properly in the constant buffer,
        // we must take the address of the JIT pointer, i.e.,
        //      &(pointerArray->pointers[param_idx];
        // without dereferencing.
        //
        // TODO: if it becomes possible to insert VAs into the constant buffer
        // during set_global_bindings, this logic can be dropped, and u64 values
        // can be handled normally by indexing straight into the constant buffer
        // like the other types beflow. This is definitely the proper method!!
        if param_type == u64_ty {
            let ptr_index = LLVMBuildAdd(
                builder,
                constant_buffer_count.unwrap(),
                LLVMConstInt(i32_ty, data_ptr_idx, 0),
                cstr("").as_ptr(),
            );
            let data_ptr = get_ptr(ptr_index);
            let val = LLVMBuildPtrToInt(builder, data_ptr, u64_ty, cstr("").as_ptr());
            call_args.push(val);
            data_ptr_idx += 1;
        }
        // Non pointer type, must retrieve value from the constant buffer.
        // The constant buffer offset is treated as a byte array and indexed with
        // a byte offset. Therefore, we must first perform a GEP to get an i8 pointer,
        // then cast this pointer to a pointer of the desired type before we can
        // finally dereference and load the value
        else if param_type == i32_ty || param_type == i8_ty || param_type == i16_ty {
            let cb_gep = LLVMBuildInBoundsGEP2(
                builder,
                i8_ty,
                cb_ptr.unwrap(),
                [LLVMConstInt(i32_ty, param.input_offset, 0)].as_ptr() as *mut _,
                1,
                cstr("").as_ptr(),
            );
            let ptr_cast_type = LLVMPointerType(param_type, 0);
            let casted_ptr = LLVMBuildBitCast(builder, cb_gep, ptr_cast_type, cstr("").as_ptr());
            let val = LLVMBuildLoad2(builder, param_type, casted_ptr, cstr("").as_ptr());
            call_args.push(val);
        }
        // TODO: handle other types
        else {
            eqaic_eprintln!("Unsupported kernel parameter!");
        }
    }

    let core_id = get_entry_cfg_field(0, "core_id");
    let num_cores = get_entry_cfg_field(1, "num_cores");
    let thread_id = get_entry_cfg_field(2, "thread_id");
    let threads_per_nsp = get_entry_cfg_field(3, "threads_per_nsp");
    let wg_id = get_entry_cfg_field(4, "workgroup_id");

    // TODO: Explore if there is a better way to get all these in single batch..

    // we should be able to get the global id:
    // global_id = wg_id * total_per_dispatch + thread_offset
    // where thread_offset = core_id * threads_per_nsp + thread_id
    // where total_per_dispatch = num_cores * threads_per_nsp

    // total_per_dispatch = num_cores * threads_per_nsp
    let total_per_dispatch = LLVMBuildMul(
        builder,
        num_cores,
        threads_per_nsp,
        cstr("total_per_dispatch").as_ptr(),
    );

    // wg_base = wg_id * total_per_dispatch
    let wg_base = LLVMBuildMul(builder, wg_id, total_per_dispatch, cstr("wg_base").as_ptr());

    // nsp_offset = core_id * threads_per_nsp
    let nsp_offset = LLVMBuildMul(builder, core_id, threads_per_nsp, cstr("nsp_off").as_ptr());

    // thread_offset = core_id * threads_per_nsp + thread_id
    // thread_offset = nsp_offset + thread_id
    let thread_offset = LLVMBuildAdd(builder, nsp_offset, thread_id, cstr("thread_off").as_ptr());

    // global_id = wg_id * total_per_dispatch + thread_offset
    // global_id = wg_base + thread_offset
    let global_id = LLVMBuildAdd(builder, wg_base, thread_offset, cstr("global_id").as_ptr());

    // The invocation ID is the first generated-kernel argument.
    call_args.insert(0, global_id);
    assert_eq!(call_args.len(), build_context.kernel_params.len() + 1);

    let kernel_fn_ty = LLVMGlobalGetValueType(kernel);
    LLVMBuildCall2(
        builder,
        kernel_fn_ty,
        kernel,
        call_args.as_ptr() as *mut _,
        call_args.len() as u32,
        cstr("").as_ptr(),
    );

    LLVMBuildRet(builder, LLVMConstInt(i32_ty, 0, 0));
}

pub unsafe fn lower_nir(context: &LlvmContext, nir: *mut nir_shader) -> LLVMModuleRef {
    // nir_print_shader_stdout(nir);

    let entry_name_ptr = (*(*nir_shader_get_entrypoint(nir)).function).name;
    let module_name = if entry_name_ptr.is_null() {
        cstr("opencl_kernel")
    } else {
        CString::new(CStr::from_ptr(entry_name_ptr).to_bytes()).unwrap()
    };
    let context_ref = context.raw();
    let module = context.create_module(&module_name);
    let llvm_builder = LlvmBuilder::new(context);
    let builder = llvm_builder.raw();
    let mut build_context = BuildContext {
        module: module,
        context: context_ref,
        builder: builder,
        kernel: std::ptr::null_mut(),
        kernel_params: Vec::new(),
        llvm_var_map: HashMap::new(),
        llvm_block_map: HashMap::new(),
    };

    build_kernel(nir, &mut build_context);
    build_harness(&mut build_context);
    return module;
}
