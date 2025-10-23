// Copyright © 2025 Karol Herbst
// SPDX-License-Identifier: MIT

#![allow(non_upper_case_globals)]

use std::{cmp, collections::HashMap, ffi::CStr, str::Utf8Error};

use compiler::{bindings::*, nir::AsDef};

#[repr(C)]
pub struct NirToPtxOptions {
    pub target_ptx: u16,
    pub target_sm: u16,
}

#[repr(C)]
pub struct NirToPtxOutput {
    pub ptx: *mut u8,
    pub ptx_len: usize,
    pub ptx_capacity: usize,
}

struct Reg {
    index: u32,
    bit_size: u8,
}

impl Reg {
    fn src_string(&self) -> String {
        def_string_raw_prefixed(self.index, 1, 0, "")
    }
}

struct NirToPtxState<'n> {
    nir: &'n nir_shader,
    options: NirToPtxOptions,
    vars: Vec<String>,
    block: Vec<String>,
    lines: Vec<String>,
    regs: HashMap<u32, Reg>,
}

fn opcode(alu: &nir_alu_instr) -> Option<(&'static str, &'static str)> {
    let alu_op = alu.op;
    let def_bit_size = alu.def.bit_size;
    let src_bit_size = alu.get_src(0).bit_size();

    // Not all ops support predicates, so let's be specific about it here.
    Some(if src_bit_size == 1 {
        match alu_op {
            nir_op_iand => ("and", "pred"),
            nir_op_ine => ("xor", "pred"),
            nir_op_inot => ("not", "pred"),
            nir_op_ior => ("or", "pred"),
            nir_op_ixor => ("xor", "pred"),
            _ => return None,
        }
    } else if def_bit_size == 1 {
        match alu_op {
            nir_op_feq => ("setp.eq", "f"),
            nir_op_fequ => ("setp.equ", "f"),
            nir_op_fisfinite => ("testp.finite", "f"),
            nir_op_fneo => ("setp.ne", "f"),
            nir_op_fneu => ("setp.neu", "f"),
            nir_op_fge => ("setp.ge", "f"),
            nir_op_fgeu => ("setp.geu", "f"),
            nir_op_flt => ("setp.lt", "f"),
            nir_op_fltu => ("setp.ltu", "f"),
            nir_op_ieq => ("setp.eq", "b"),
            nir_op_ine => ("setp.ne", "b"),
            nir_op_ige => ("setp.ge", "s"),
            nir_op_ilt => ("setp.lt", "s"),
            nir_op_uge => ("setp.ge", "u"),
            nir_op_ult => ("setp.lt", "u"),
            _ => return None,
        }
    } else {
        match alu_op {
            nir_op_bit_count => ("popc", "b"),
            nir_op_bitfield_reverse => ("brev", "b"),
            nir_op_f2f16 => ("cvt.rn", "f16.f"),
            nir_op_f2f16_rtz => ("cvt.rz", "f16.f"),
            nir_op_f2f32 => ("cvt", "f32.f"),
            nir_op_fabs => ("abs", "f"),
            // .rn prevents contraction
            nir_op_fadd => ("add.rn", "f"),
            nir_op_fdiv => ("div.approx", "f"),
            nir_op_ffma => ("fma.rn", "f"),
            nir_op_fmax => ("max", "f"),
            nir_op_fmin => ("min", "f"),
            // .rn prevents contraction
            nir_op_fmul => ("mul.rn", "f"),
            nir_op_fneg => ("neg", "f"),
            nir_op_frcp => ("rcp.approx", "f"),
            nir_op_frsq => ("rsqrt.approx", "f"),
            nir_op_fsqrt => ("sqrt.approx", "f"),
            nir_op_fsub => ("sub", "f"),
            nir_op_i2i8 => ("cvt", "s8.s"),
            nir_op_i2i16 => ("cvt", "s16.s"),
            nir_op_i2i32 => ("cvt", "s32.s"),
            nir_op_i2i64 => ("cvt", "s64.s"),
            nir_op_iabs => ("abs", "s"),
            nir_op_iadd => ("add", "s"),
            nir_op_iadd_sat => ("add.sat", "s"),
            nir_op_iand => ("and", "b"),
            nir_op_ibitfield_extract => ("bfe", "s"),
            nir_op_idiv => ("div", "s"),
            nir_op_ieq => ("set.eq", "b"),
            nir_op_imad => ("mad.lo", "s"),
            nir_op_imax => ("max", "s"),
            nir_op_imin => ("min", "s"),
            nir_op_imul => ("mul.lo", "s"),
            nir_op_imul24 => ("mul24.lo", "s"),
            nir_op_imul_high => ("mul.hi", "s"),
            nir_op_ineg => ("neg", "s"),
            nir_op_inot => ("not", "b"),
            nir_op_ior => ("or", "b"),
            nir_op_irem => ("rem", "s"),
            nir_op_ishl => ("shl", "b"),
            nir_op_ishr => ("shr", "s"),
            nir_op_isub => ("sub", "s"),
            nir_op_isub_sat => ("sub.sat", "s"),
            nir_op_ixor => ("xor", "b"),
            nir_op_sdot_4x8_iadd => ("dp4a.s32", "s"),
            nir_op_sudot_4x8_iadd => ("dp4a.s32", "u"),
            nir_op_u2u8 => ("cvt", "u8.u"),
            nir_op_u2u16 => ("cvt", "u16.u"),
            nir_op_u2u32 => ("cvt", "u32.u"),
            nir_op_u2u64 => ("cvt", "u64.u"),
            nir_op_ubitfield_extract => ("bfe", "u"),
            nir_op_udiv => ("div", "u"),
            nir_op_udot_4x8_uadd => ("dp4a", "u32.u"),
            nir_op_ufind_msb => ("bfind", "u"),
            nir_op_umad24 => ("mad24.lo", "u"),
            nir_op_umax => ("max", "u"),
            nir_op_umin => ("min", "u"),
            nir_op_umod => ("rem", "u"),
            nir_op_umul24 => ("mul24.lo", "u"),
            nir_op_umul_2x32_64 => ("mul.wide", "u"),
            nir_op_umul_high => ("mul.hi", "u"),
            nir_op_ushr => ("shr", "u"),
            _ => return None,
        }
    })
}

fn bit_size_string(bit_size: u8) -> &'static str {
    match bit_size {
        1 => "",
        8 => "8",
        16 => "16",
        32 => "32",
        64 => "64",
        _ => unreachable!("unsupported bit_size"),
    }
}

fn def_string(def: &nir_def, comp: u8) -> String {
    def_string_prefixed(def, comp, "")
}

fn def_string_raw_prefixed(index: u32, num_components: u8, comp: u8, prefix: &str) -> String {
    let swizzle = swizzle_reg(comp, num_components);
    format!("%r{index}{prefix}{swizzle}")
}

fn def_string_prefixed(def: &nir_def, comp: u8, prefix: &str) -> String {
    def_string_raw_prefixed(def.index, def.num_components, comp, prefix)
}

fn def_var_string_raw(index: u32, bit_size: u8, num_components: u8, prefix: &str) -> String {
    let vec = vec_string(num_components);

    if bit_size == 1 {
        format!("\t.reg {vec} .pred %r{index}{prefix};")
    } else {
        format!("\t.reg {vec} .b{bit_size} %r{index}{prefix};")
    }
}

fn src_string(src: &nir_alu_src, comp: u8) -> String {
    def_string(src.src.as_def(), src.swizzle[usize::from(comp)])
}

fn mem_from_intrinsic(intrin: &nir_intrinsic_instr) -> &'static str {
    match intrin.intrinsic {
        nir_intrinsic_load_global_constant => "global",
        nir_intrinsic_load_global | nir_intrinsic_store_global => "global",
        nir_intrinsic_load_shared | nir_intrinsic_store_shared => "shared",
        nir_intrinsic_load_scratch | nir_intrinsic_store_scratch => "local",
        _ => unreachable!("intrinsic not a memory operation!"),
    }
}

fn swizzle_reg(swizzle: u8, num_components: u8) -> &'static str {
    if num_components == 1 {
        ""
    } else {
        match swizzle {
            0 => ".x",
            1 => ".y",
            2 => ".z",
            3 => ".w",
            _ => unreachable!("unsupported swizzle"),
        }
    }
}

fn vec_string(num_components: u8) -> &'static str {
    match num_components {
        1 => "",
        2 => ".v2",
        3 | 4 => ".v4",
        8 => ".v8",
        _ => unreachable!("unsupported vec size {num_components}"),
    }
}

impl NirToPtxState<'_> {
    fn finalize(self) -> NirToPtxOutput {
        // Until `String::into_raw_parts` is stabilized, this string needs to be turned
        // into a `Vec` before calling `as_mut_ptr`. `String` does not implement
        // `as_mut_ptr` itself but relies on `Deref<Target = str>`.
        // By going through a slice the resulting pointer only has access rights to the
        // portion of the string containing the actual string data, that is in the range
        // `0..len`. The pointer does not have access rights to the over-allocated part
        // in the range `len..capacity` though.
        // Full access rights are later needed to reconstruct the string soundly under
        // Stack Borrows rules. `Vec` does implement `as_mut_ptr` directly specifically
        // to avoid this problem.
        let mut ptx = self.lines.join("\n").into_bytes();
        ptx.push(b'\0');

        let mut md_ptx = std::mem::ManuallyDrop::new(ptx);
        let (ptr, len, capacity) = (md_ptx.as_mut_ptr(), md_ptx.len(), md_ptx.capacity());
        let result = NirToPtxOutput {
            ptx: ptr,
            ptx_len: len,
            ptx_capacity: capacity,
        };

        result
    }

    fn init(&mut self) {
        // We need to cap the versions otherwise compilation can fail on newer GPUs
        let target_ptx = cmp::min(83, self.options.target_ptx);
        let sm = cmp::min(80, self.options.target_sm);
        let address_size = unsafe { self.nir.info.__bindgen_anon_1.cs }.ptr_size;

        let ptx_major = target_ptx / 10;
        let ptx_minor = target_ptx % 10;

        self.lines.extend_from_slice(&[
            format!(".version {ptx_major}.{ptx_minor}"),
            format!(".target sm_{sm}, texmode_independent"),
            format!(".address_size {address_size}"),
        ]);
    }

    fn new(nir: *const nir_shader, options: NirToPtxOptions) -> Self {
        Self {
            nir: unsafe { &*nir },
            options: options,
            vars: Vec::new(),
            block: Vec::new(),
            lines: Vec::new(),
            regs: HashMap::new(),
        }
    }

    fn parse(&mut self) -> Result<(), Utf8Error> {
        for func in self.nir.iter_functions() {
            assert!(!func.impl_.is_null());
            assert!(func.is_entrypoint);

            for var in self
                .nir
                .iter_variables()
                .filter(|var| unsafe { *var.type_ }.base_type() == GLSL_TYPE_TEXTURE)
            {
                let binding = var.data.binding;
                self.lines.push(format!(".global .texref tex{binding};"))
            }

            for var in self
                .nir
                .iter_variables()
                .filter(|var| unsafe { *var.type_ }.base_type() == GLSL_TYPE_SAMPLER)
            {
                let binding = var.data.binding;
                self.lines
                    .push(format!(".global .samplerref sampler{binding};"))
            }

            for var in self
                .nir
                .iter_variables()
                .filter(|var| unsafe { *var.type_ }.base_type() == GLSL_TYPE_IMAGE)
            {
                let binding = var.data.binding;
                self.lines.push(format!(".global .surfref surf{binding};"))
            }

            self.lines.push(format!(
                ".entry {}(",
                unsafe { CStr::from_ptr(func.name) }.to_str()?
            ));

            let mut iter = self
                .nir
                .iter_variables()
                .filter(|var| var.data.mode() == nir_var_uniform)
                .peekable();

            let mut last_offset = 0;
            while let Some(var) = iter.next() {
                let mut byte_size = 0;
                let mut align = 0;
                let vec: u32;
                let driver_location = var.data.driver_location;

                let bit_size;
                unsafe { glsl_get_cl_type_size_align(var.type_, &mut byte_size, &mut align) };
                if unsafe { glsl_type_is_vector_or_scalar(var.type_) } {
                    vec = unsafe { *var.type_ }.vector_elements.into();
                    bit_size = (byte_size / u32::from(vec)) * 8;
                } else if unsafe { *var.type_ }.base_type() == GLSL_TYPE_TEXTURE {
                    bit_size = 64;
                    vec = 1;
                } else {
                    // If we have anything we don't parse properly, just emit a byte array.
                    bit_size = 8;
                    vec = byte_size;
                }

                // Add explicit padding, *sigh*
                if last_offset != driver_location {
                    self.lines.push(format!(
                        "\t.param .b8 padding{last_offset}[{}],",
                        driver_location - last_offset,
                    ));
                }

                self.lines.push(format!(
                    "\t.param .u{bit_size} param{driver_location}{}{}",
                    if vec > 1 {
                        format!("[{vec}]")
                    } else {
                        "".to_owned()
                    },
                    if iter.peek().is_some() { "," } else { "" }
                ));

                last_offset = driver_location + byte_size;
            }

            self.lines.push(") {".to_owned());

            // declare local memory inside the function so we don't run into ABI issues
            if self.nir.scratch_size != 0 {
                self.lines.extend_from_slice(&[
                    format!("\t.local .u8 local_mem[{}];", self.nir.scratch_size),
                    "\t.reg .b32 %LMEM;".to_owned(),
                    "\t.reg .b32 %LMEM_TMP;".to_owned(),
                    "\tmov.u32 %LMEM, local_mem;".to_owned(),
                ]);
            }

            let func_impl = func.get_impl().unwrap();
            for cf_node in func_impl.iter_body() {
                match cf_node.type_ {
                    nir_cf_node_block => {
                        let block = cf_node.as_block().unwrap();
                        let index = block.index;
                        self.lines.push(format!("b{index}:"));

                        for instr in block.iter_instr_list() {
                            self.parse_instruction(instr);
                        }

                        self.lines.append(&mut self.vars);
                        self.lines.append(&mut self.block);
                    }
                    _ => unreachable!("Unsupported cf_node type"),
                }
            }

            let end_block = func_impl.end_block().index;
            self.lines.push(format!("b{end_block}:"));

            self.lines.push("}".to_owned());
        }

        Ok(())
    }

    fn create_dest_var(&mut self, def: &nir_def) {
        self.create_dest_var_prefixed(def, "");
    }

    fn create_dest_var_prefixed(&mut self, def: &nir_def, prefix: &str) {
        self.create_dest_var_raw(def.index, def.bit_size, def.num_components, prefix);
    }

    fn create_dest_var_raw(&mut self, index: u32, bit_size: u8, num_components: u8, prefix: &str) {
        self.vars
            .push(def_var_string_raw(index, bit_size, num_components, prefix));
    }

    fn parse_alu(&mut self, alu: &nir_alu_instr) {
        let info = alu.info();
        let dst_bit_size = alu.def.bit_size;
        let src0_bit_size = alu.get_src(0).bit_size();
        self.create_dest_var(&alu.def);

        let float_exec_mode = self.nir.info.float_controls_execution_mode;
        #[rustfmt::skip]
        let ftz = (info.input_types[0] & nir_type_float != 0 && (
            (src0_bit_size == 16 && float_exec_mode & FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP16 != 0) ||
            (src0_bit_size == 32 && float_exec_mode & FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP32 != 0) ||
            (src0_bit_size == 64 && float_exec_mode & FLOAT_CONTROLS_DENORM_FLUSH_TO_ZERO_FP64 != 0)
        )).then_some(".ftz").unwrap_or_default();

        if let Some((op_str, type_str)) = opcode(alu) {
            let dst = def_string(&alu.def, 0);
            let op_bit_size = bit_size_string(src0_bit_size);
            self.block.push(format!(
                "\t{op_str}{ftz}.{type_str}{op_bit_size} {dst}, {};",
                alu.srcs_as_slice()
                    .iter()
                    .map(|src| { src_string(src, 0) })
                    .collect::<Vec<String>>()
                    .join(", "),
            ));

            return;
        }

        match alu.op {
            // conversions
            nir_op_b2b1 => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tsetp.eq.b{src0_bit_size} {dst}, {src}, 1;"));
            }
            nir_op_b2f16 => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tselp.b16 {dst}, 0x3c00, 0x0000, {src};"));
            }
            nir_op_b2f32 => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tselp.f32 {dst}, 1.0, 0.0, {src};"));
            }
            nir_op_b2i16 | nir_op_b2b32 | nir_op_b2i32 | nir_op_b2i64 => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tselp.s{dst_bit_size} {dst}, 1, 0, {src};"));
            }
            nir_op_bcsel => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let src2 = src_string(alu.get_src(2), 0);
                let dst = def_string(&alu.def, 0);

                self.block.push(format!(
                    "\tselp.b{dst_bit_size} {dst}, {src1}, {src2}, {src0};"
                ));
            }
            nir_op_i32csel_ge => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let src2 = src_string(alu.get_src(2), 0);
                let dst = def_string(&alu.def, 0);

                self.block.push(format!(
                    "\tslct.s{dst_bit_size}.s32 {dst}, {src1}, {src2}, {src0};"
                ));
            }

            #[rustfmt::skip]
            nir_op_f2i8   |
            nir_op_f2u8   |
            nir_op_f2i16  |
            nir_op_f2u16  |
            nir_op_f2i32  |
            nir_op_f2u32  |
            nir_op_f2i64  |
            nir_op_f2u64  |
            nir_op_i2f16  |
            nir_op_i2f32  |
            nir_op_i2f64  |
            nir_op_u2f16  |
            nir_op_u2f32  |
            nir_op_u2f64  |
            nir_op_fceil  |
            nir_op_ffloor |
            nir_op_ftrunc |
            nir_op_fround_even => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);

                let dtype = match alu.op {
                    nir_op_f2i8   |
                    nir_op_f2i16  |
                    nir_op_f2i32  |
                    nir_op_f2i64       => "s",
                    nir_op_f2u8   |
                    nir_op_f2u16  |
                    nir_op_f2u32  |
                    nir_op_f2u64       => "u",
                    nir_op_i2f16  |
                    nir_op_i2f32  |
                    nir_op_i2f64  |
                    nir_op_u2f16  |
                    nir_op_u2f32  |
                    nir_op_u2f64  |
                    nir_op_fceil  |
                    nir_op_ffloor |
                    nir_op_ftrunc |
                    nir_op_fround_even => "f",
                    _ => unreachable!("invalid conversion dtype"),
                };

                let stype = match alu.op {
                    nir_op_i2f16  |
                    nir_op_i2f32  |
                    nir_op_i2f64       => "s",
                    nir_op_u2f16  |
                    nir_op_u2f32  |
                    nir_op_u2f64       => "u",
                    nir_op_f2i8   |
                    nir_op_f2u8   |
                    nir_op_f2i16  |
                    nir_op_f2u16  |
                    nir_op_f2i32  |
                    nir_op_f2u32  |
                    nir_op_f2i64  |
                    nir_op_f2u64  |
                    nir_op_fceil  |
                    nir_op_ffloor |
                    nir_op_ftrunc |
                    nir_op_fround_even => "f",
                    _ => unreachable!("invalid conversion stype"),
                };

                let rnd = match alu.op {
                    nir_op_fceil       => "rpi",
                    nir_op_ffloor      => "rmi",
                    nir_op_fround_even => "rni",
                    nir_op_ftrunc      => "rzi",
                    nir_op_f2i8   |
                    nir_op_f2i16  |
                    nir_op_f2i32  |
                    nir_op_f2i64  |
                    nir_op_f2u8   |
                    nir_op_f2u16  |
                    nir_op_f2u32  |
                    nir_op_f2u64       => "rzi",
                    nir_op_i2f16  |
                    nir_op_i2f32  |
                    nir_op_i2f64  |
                    nir_op_u2f16  |
                    nir_op_u2f32  |
                    nir_op_u2f64       => "rn",
                    _ => unreachable!("invalid conversion rounding mode"),
                };

                self.block.push(format!(
                    "\tcvt.{rnd}{ftz}.{dtype}{dst_bit_size}.{stype}{src0_bit_size} {dst}, {src};"
                ));
            }

            // extract
            nir_op_extract_i8 => {
                let src0 = src_string(alu.get_src(0), 0);
                let index = alu.get_src(1).comp_as_uint(0).unwrap();
                let sign = 0x8 | index;
                let index = sign << 12 | sign << 8 | sign << 4 | index;
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tprmt.b32 {dst}, {src0}, 0, 0x{index:x};"));
            }
            nir_op_extract_i16 => {
                let src0 = src_string(alu.get_src(0), 0);
                let index = 2 * alu.get_src(1).comp_as_uint(0).unwrap();
                let indexp1 = index + 1;
                let sign = 0x8 | indexp1;
                let index = sign << 12 | sign << 8 | indexp1 << 4 | index;
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tprmt.b32 {dst}, {src0}, 0, 0x{index:x};"));
            }
            nir_op_extract_u8 => {
                let src0 = src_string(alu.get_src(0), 0);
                let index = 0x4440 | alu.get_src(1).comp_as_uint(0).unwrap();
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tprmt.b32 {dst}, {src0}, 0, 0x{index:x};"));
            }
            nir_op_extract_u16 => {
                let src0 = src_string(alu.get_src(0), 0);
                let index = 2 * alu.get_src(1).comp_as_uint(0).unwrap();
                let indexp1 = index + 1;
                let index = 0x4400 | indexp1 << 4 | index;
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tprmt.b32 {dst}, {src0}, 0, 0x{index:x};"));
            }

            // bitfield
            nir_op_bitfield_insert => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let src2 = src_string(alu.get_src(2), 0);
                let src3 = src_string(alu.get_src(3), 0);
                let dst = def_string(&alu.def, 0);

                self.block
                    .push(format!("\tbfi.b{dst_bit_size} {dst}, {src1}, {src0}, {src2}, {src3};"));
            }

            // pack and unpack
            nir_op_pack_32_4x8 | nir_op_pack_64_4x16 => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(0), 1);
                let src2 = src_string(alu.get_src(0), 2);
                let src3 = src_string(alu.get_src(0), 3);
                let dst = def_string(&alu.def, 0);
                self.block.push(format!(
                    "\tmov.b{dst_bit_size} {dst}, {{{src0}, {src1}, {src2}, {src3}}};"
                ));
            }
            nir_op_pack_32_2x16 | nir_op_pack_64_2x32 => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(0), 1);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tmov.b{dst_bit_size} {dst}, {{{src0}, {src1}}};"));
            }
            nir_op_pack_64_2x32_split => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tmov.b64 {dst}, {{{src0}, {src1}}};"));
            }

            nir_op_unpack_32_4x8
            | nir_op_unpack_32_2x16
            | nir_op_unpack_64_4x16
            | nir_op_unpack_64_2x32 => {
                let index = alu.def.index;
                let src = src_string(alu.get_src(0), 0);

                // TODO: PTX seems to ignore the vector component on unpack movs?
                if alu.get_src(0).src.num_components() != 1 {
                    self.create_dest_var_raw(index, src0_bit_size, 1, "unpack");
                    self.block.extend_from_slice(&[
                        format!("\tmov.b{src0_bit_size} %r{index}unpack, {src};"),
                        format!("\tmov.b{src0_bit_size} %r{index}, %r{index}unpack;"),
                    ]);
                } else {
                    self.block
                        .push(format!("\tmov.b{src0_bit_size} %r{index}, {src};"));
                }
            }
            nir_op_unpack_64_2x32_split_x => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block.push(format!("\tmov.b64 {{{dst}, _}}, {src};"));
            }
            nir_op_unpack_32_2x16_split_y | nir_op_unpack_64_2x32_split_y => {
                let src = src_string(alu.get_src(0), 0);
                let dst = def_string(&alu.def, 0);
                self.block
                    .push(format!("\tmov.b{src0_bit_size} {{_, {dst}}}, {src};"));
            }

            // rotate
            nir_op_urol | nir_op_uror => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let dst = def_string(&alu.def, 0);

                let op = match alu.op {
                    nir_op_urol => "shf.l.wrap.b",
                    nir_op_uror => "shf.r.wrap.b",
                    _ => unreachable!(),
                };

                self.block
                    .push(format!("\t{op}32 {dst}, {src0}, {src0}, {src1};"))
            }

            nir_op_bitfield_select => {
                let src0 = src_string(alu.get_src(0), 0);
                let src1 = src_string(alu.get_src(1), 0);
                let src2 = src_string(alu.get_src(2), 0);
                let dst = def_string(&alu.def, 0);

                self.block
                    .push(format!("\tlop3.b32 {dst}, {src0}, {src1}, {src2}, 0xca;"));
            }

            // movs
            nir_op_mov | nir_op_vec3 => {
                if src0_bit_size == 8 {
                    let index = alu.def.index;
                    let vec = vec_string(alu.def.num_components);
                    self.vars.push(format!("\t.reg {vec} .b16 %r{index}mov;"));
                }

                for lane in 0..info.num_inputs {
                    let src = src_string(alu.get_src(lane.into()), 0);
                    let dst = def_string(&alu.def, lane);
                    let dst_tmp = def_string_prefixed(&alu.def, lane, "mov");

                    // TODO: mov.b8 does not exist. Is there a better solution here?
                    //       Maybe we should track movs and just copy prop while generating PTX?
                    if src0_bit_size == 8 {
                        self.block.extend_from_slice(&[
                            format!("\tmov.b16 {dst_tmp}, {{{src}, {src}}};"),
                            format!("\tmov.b16 {{{dst}, _}}, {dst_tmp};"),
                        ]);
                    } else {
                        self.block
                            .push(format!("\tmov.b{src0_bit_size} {dst}, {src};"));
                    }
                }
            }
            nir_op_vec2 | nir_op_vec4 => {
                // TODO: mov.b8 does not exist. Is there a better solution here?
                //       Maybe we should track movs and just copy prop while generating PTX?
                if src0_bit_size == 8 {
                    let def_bit_size = 8 * info.num_inputs;
                    let index = alu.def.index;
                    let mut srcs = Vec::new();
                    for lane in 0..info.num_inputs {
                        srcs.push(src_string(alu.get_src(lane.into()), 0));
                    }
                    let srcs = srcs.join(", ");

                    self.vars
                        .push(format!("\t.reg .b{def_bit_size} %r{index}mov;"));
                    self.block.extend_from_slice(&[
                        format!("\tmov.b{def_bit_size} %r{index}mov, {{{srcs}}};"),
                        format!("\tmov.b{def_bit_size} %r{index}, %r{index}mov;"),
                    ]);
                } else {
                    // We can't move from vectors to vectors, so we need to do it lane by lane.
                    for lane in 0..info.num_inputs {
                        let src = src_string(alu.get_src(lane.into()), 0);
                        let dst = def_string(&alu.def, lane);
                        self.block
                            .push(format!("\tmov.b{src0_bit_size} {dst}, {src};"));
                    }
                }
            }
            _ => unreachable!("Unknown ALU {}", info.name()),
        }
    }

    fn parse_intrinsic(&mut self, intrin: &nir_intrinsic_instr) {
        let vec;
        let info = intrin.info();
        let bit_size = intrin.def.bit_size;
        let num_components = intrin.def.num_components;
        let index = intrin.def.index;

        if info.has_dest && intrin.intrinsic != nir_intrinsic_decl_reg {
            self.create_dest_var(&intrin.def);
            vec = vec_string(num_components);
        } else {
            vec = "";
        }

        match intrin.intrinsic {
            // registers
            nir_intrinsic_decl_reg => {
                assert_eq!(intrin.get_const_index(NIR_INTRINSIC_NUM_ARRAY_ELEMS), 0);
                assert_eq!(intrin.get_const_index(NIR_INTRINSIC_NUM_COMPONENTS), 1);

                let bit_size = intrin.get_const_index(NIR_INTRINSIC_BIT_SIZE);

                // Create temporary for 8 bit movs
                if bit_size == 8 {
                    self.vars.push(format!("\t.reg .b16 %r{index}store_reg;"));
                }

                self.vars.push(if bit_size == 1 {
                    format!("\t.reg .pred %r{index};")
                } else {
                    format!("\t.reg .b{bit_size} %r{index};")
                });

                self.regs.insert(
                    index,
                    Reg {
                        index: index,
                        bit_size: bit_size as u8,
                    },
                );
            }
            nir_intrinsic_load_reg => {
                assert_eq!(intrin.base(), 0);

                let reg = intrin.get_src(0);
                let reg = &self.regs[&reg.as_def().index];
                let val = def_string(&intrin.def, 0);

                let type_ = if reg.bit_size == 1 { "pred" } else { "b" };
                let bit_size = reg.bit_size;
                let bit_size_str = bit_size_string(bit_size);
                let reg = reg.src_string();

                if bit_size == 8 {
                    self.vars.push(format!("\t.reg .b16 {val}load_reg;"));
                    self.block.extend_from_slice(&[
                        format!("\tmov.b16 {val}load_reg, {{{reg}, {reg}}};"),
                        format!("\tmov.b16 {{{val}, _}}, {val}load_reg;"),
                    ]);
                } else {
                    self.block
                        .push(format!("\tmov.{type_}{bit_size_str} {val}, {reg};"));
                }
            }
            nir_intrinsic_store_reg => {
                assert_eq!(intrin.base(), 0);
                assert_eq!(intrin.write_mask(), 1);

                let reg = intrin.get_src(1);
                let reg = &self.regs[&reg.as_def().index];
                let val = def_string(intrin.get_src(0).as_def(), 0);

                let type_ = if reg.bit_size == 1 { "pred" } else { "b" };
                let bit_size = reg.bit_size;
                let bit_size_str = bit_size_string(bit_size);
                let reg = reg.src_string();

                if bit_size == 8 {
                    self.block.extend_from_slice(&[
                        format!("\tmov.b16 {reg}store_reg, {{{val}, {val}}};"),
                        format!("\tmov.b16 {{{reg}, _}}, {reg}store_reg;"),
                    ]);
                } else {
                    self.block
                        .push(format!("\tmov.{type_}{bit_size_str} {reg}, {val};"));
                }
            }

            // system values
            nir_intrinsic_load_local_invocation_id
            | nir_intrinsic_load_workgroup_id
            | nir_intrinsic_load_workgroup_size => {
                let sreg = match intrin.intrinsic {
                    nir_intrinsic_load_local_invocation_id => "tid",
                    nir_intrinsic_load_workgroup_id => "ctaid",
                    nir_intrinsic_load_workgroup_size => "ntid",
                    _ => unreachable!("unknown intrinsic"),
                };

                self.block.extend_from_slice(&[
                    format!("\tmov.b32 %r{index}.x, %{sreg}.x;"),
                    format!("\tmov.b32 %r{index}.y, %{sreg}.y;"),
                    format!("\tmov.b32 %r{index}.z, %{sreg}.z;"),
                ]);
            }
            nir_intrinsic_load_subgroup_invocation
            | nir_intrinsic_load_subgroup_eq_mask
            | nir_intrinsic_load_subgroup_ge_mask
            | nir_intrinsic_load_subgroup_gt_mask
            | nir_intrinsic_load_subgroup_le_mask
            | nir_intrinsic_load_subgroup_lt_mask => {
                let sreg = match intrin.intrinsic {
                    nir_intrinsic_load_subgroup_invocation => "laneid",
                    nir_intrinsic_load_subgroup_eq_mask => "lanemask_eq",
                    nir_intrinsic_load_subgroup_ge_mask => "lanemask_ge",
                    nir_intrinsic_load_subgroup_gt_mask => "lanemask_gt",
                    nir_intrinsic_load_subgroup_le_mask => "lanemask_le",
                    nir_intrinsic_load_subgroup_lt_mask => "lanemask_lt",
                    _ => unreachable!("unknown intrinsic"),
                };

                if num_components != 1 {
                    self.block
                        .push(format!("\tmov.b{bit_size} %r{index}.x, %{sreg};"));
                    for comp in 1..num_components {
                        let def = def_string(&intrin.def, comp);
                        self.block.push(format!("\tmov.b{bit_size} {def}, 0;"));
                    }
                } else {
                    self.block
                        .push(format!("\tmov.b{bit_size} %r{index}, %{sreg};"));
                }
            }
            nir_intrinsic_shader_clock => {
                self.block
                    .push(format!("\tmov.b64 {{%r{index}.x, %r{index}.y}}, %clock64;"));
            }

            // memory
            nir_intrinsic_global_atomic
            | nir_intrinsic_global_atomic_swap
            | nir_intrinsic_shared_atomic
            | nir_intrinsic_shared_atomic_swap => {
                let address = intrin.get_src(0).as_def().index;
                let value = intrin.get_src(1).as_def().index;

                let op = match intrin.atomic_op() {
                    nir_atomic_op_cmpxchg => "cas.b",
                    nir_atomic_op_iadd => "add.s",
                    nir_atomic_op_iand => "and.b",
                    nir_atomic_op_imax => "max.s",
                    nir_atomic_op_imin => "min.s",
                    nir_atomic_op_ior => "or.b",
                    nir_atomic_op_ixor => "xor.b",
                    nir_atomic_op_umax => "max.u",
                    nir_atomic_op_umin => "min.u",
                    nir_atomic_op_xchg => "exch.b",
                    op => unreachable!("unknown atomic op {op}"),
                };

                let mem = match intrin.intrinsic {
                    nir_intrinsic_global_atomic | nir_intrinsic_global_atomic_swap => "global",
                    nir_intrinsic_shared_atomic | nir_intrinsic_shared_atomic_swap => "shared",
                    _ => unreachable!(""),
                };

                let scope = match intrin.intrinsic {
                    _ if self.options.target_sm < 60 => "",
                    nir_intrinsic_global_atomic | nir_intrinsic_global_atomic_swap => ".gpu",
                    nir_intrinsic_shared_atomic | nir_intrinsic_shared_atomic_swap => ".cta",
                    _ => unreachable!(""),
                };

                let src1 = match intrin.intrinsic {
                    nir_intrinsic_global_atomic_swap | nir_intrinsic_shared_atomic_swap => {
                        let src1 = intrin.get_src(2).as_def().index;
                        format!(", %r{src1}")
                    }
                    _ => "".to_owned(),
                };

                self.block.push(format!(
                    "\tatom{scope}.{mem}.{op}{bit_size} %r{index}, [%r{address}], %r{value}{src1};"
                ));
            }
            nir_intrinsic_load_kernel_input => {
                let src = intrin.get_src(0);
                let param = unsafe { (*nir_src_as_const_value(*src)).u64_ };

                // Not sure if this is defined behavior, but we can offset the kernel parameter.
                // TODO: only do it for array arguments?
                self.block.push(format!(
                    "\tld.param{vec}.b{bit_size} %r{index}, [param0 + {param}];"
                ));
            }
            nir_intrinsic_load_global
            | nir_intrinsic_load_global_constant
            | nir_intrinsic_load_shared => {
                let address = intrin.get_src(0);
                let address = address.as_def().index;
                let mem = mem_from_intrinsic(intrin);

                self.block.push(format!(
                    "\tld.{mem}{vec}.b{bit_size} %r{index}, [%r{address}];"
                ));
            }
            nir_intrinsic_store_global | nir_intrinsic_store_shared => {
                let value = intrin.get_src(0);
                let address = intrin.get_src(1);
                let bit_size = value.bit_size();
                let num_components = value.num_components();
                let address = address.as_def().index;
                let index = value.as_def().index;
                let mem = mem_from_intrinsic(intrin);
                let vec = if num_components > 1 {
                    format!(".v{num_components}")
                } else {
                    "".to_owned()
                };

                self.block.push(format!(
                    "\tst.{mem}{vec}.b{bit_size} [%r{address}], %r{index};"
                ));
            }
            nir_intrinsic_load_scratch => {
                let address = intrin.get_src(0);
                let address = address.as_def().index;

                self.block.extend_from_slice(&[
                    format!("\tadd.u32 %LMEM_TMP, %LMEM, %r{address};"),
                    format!("\tld.local{vec}.b{bit_size} %r{index}, [%LMEM_TMP];"),
                ]);
            }
            nir_intrinsic_store_scratch => {
                let value = intrin.get_src(0);
                let address = intrin.get_src(1);
                let bit_size = value.bit_size();
                let num_components = value.num_components();
                let address = address.as_def().index;
                let index = value.as_def().index;
                let vec = if num_components > 1 {
                    format!(".v{num_components}")
                } else {
                    "".to_owned()
                };

                self.block.extend_from_slice(&[
                    format!("\tadd.u32 %LMEM_TMP, %LMEM, %r{address};"),
                    format!("\tst.local{vec}.b{bit_size} [%LMEM_TMP], %r{index};"),
                ]);
            }

            // barriers
            nir_intrinsic_barrier => {
                let exec_scope = intrin.execution_scope();
                let mem_scope = intrin.memory_scope();
                let mem_sem = intrin.memory_semantics();
                let mem_modes = intrin.memory_modes();

                match exec_scope {
                    SCOPE_SUBGROUP => {
                        self.block.push(format!("\tbar.warp.sync 0xffffffff;"));
                    }
                    SCOPE_WORKGROUP => {
                        self.block.push(format!("\tbar.sync 0;"));
                    }
                    _ => {}
                }

                if mem_modes & (nir_var_mem_global | nir_var_image | nir_var_mem_shared) != 0 {
                    if self.options.target_sm >= 70 {
                        let mem_sem = match mem_sem {
                            // TODO: bug in the PTX compiler?
                            NIR_MEMORY_ACQUIRE | //=> "acquire",
                            NIR_MEMORY_RELEASE | //=> "release",
                            NIR_MEMORY_ACQ_REL => "acq_rel",
                            _ => unreachable!("unkown barrier semantics"),
                        };

                        let mem_scope = match mem_scope {
                            SCOPE_SUBGROUP | SCOPE_SHADER_CALL | SCOPE_WORKGROUP => "cta",
                            SCOPE_QUEUE_FAMILY | SCOPE_DEVICE => "gpu",
                            _ => unreachable!("unkown barrier scope"),
                        };

                        self.block.push(format!("\tfence.{mem_sem}.{mem_scope};"));
                    } else {
                        let level = match mem_scope {
                            SCOPE_SUBGROUP | SCOPE_SHADER_CALL | SCOPE_WORKGROUP => "cta",
                            SCOPE_QUEUE_FAMILY | SCOPE_DEVICE => "gl",
                            _ => unreachable!("unkown barrier scope"),
                        };

                        self.block.push(format!("\tmembar.{level};"));
                    }
                }
            }

            // subgroups
            nir_intrinsic_ballot => {
                let value = intrin.get_src(0).as_def().index;

                self.block.push(format!(
                    "\tvote.sync.ballot.b32 %r{index}, %r{value}, 0xffffffff;"
                ));
            }
            // TODO: sm90+
            // nir_intrinsic_elect => {
            //     self.block.push(format!(
            //         "\telect.sync _|%r{index}, 0xffffffff;"
            //     ));
            // }
            nir_intrinsic_read_invocation
            | nir_intrinsic_shuffle
            | nir_intrinsic_shuffle_down
            | nir_intrinsic_shuffle_up
            | nir_intrinsic_shuffle_xor => {
                let value = intrin.get_src(0).as_def().index;
                let lane = intrin.get_src(1).as_def().index;

                let (mode, val) = match intrin.intrinsic {
                    nir_intrinsic_shuffle_down => ("down", 0x1f),
                    nir_intrinsic_shuffle_up => ("up", 0),
                    nir_intrinsic_shuffle_xor => ("bfly", 0x1f),
                    nir_intrinsic_read_invocation | nir_intrinsic_shuffle => ("idx", 0x1f),
                    _ => unreachable!(),
                };

                self.block.push(format!(
                    "\tshfl.sync.{mode}.b32 %r{index}, %r{value}, %r{lane}, 0x{val:x}, 0xffffffff;"
                ));
            }
            nir_intrinsic_reduce => {
                let value = intrin.get_src(0).as_def().index;

                let op = match intrin.reduction_op() {
                    nir_op_iadd => "add.s",
                    nir_op_iand => "and.b",
                    nir_op_imax => "max.s",
                    nir_op_imin => "min.s",
                    nir_op_ior => "or.b",
                    nir_op_ixor => "xor.b",
                    nir_op_umax => "max.u",
                    nir_op_umin => "min.u",
                    op => unreachable!("Unknown reduction op: {op}"),
                };

                self.block.push(format!(
                    "\tredux.sync.{op}32 %r{index}, %r{value}, 0xffffffff;",
                ));
            }
            nir_intrinsic_vote_all | nir_intrinsic_vote_any => {
                let value = intrin.get_src(0).as_def().index;
                let mode = match intrin.intrinsic {
                    nir_intrinsic_vote_all => "all",
                    nir_intrinsic_vote_any => "any",
                    _ => unreachable!(""),
                };

                self.block.push(format!(
                    "\tvote.sync.{mode}.pred %r{index}, %r{value}, 0xffffffff;"
                ));
            }
            nir_intrinsic_vote_ieq => {
                let value = intrin.get_src(0).as_def();
                let bit_size = value.bit_size;
                let value = value.index;

                self.block.push(format!(
                    "\tmatch.all.sync.b{bit_size} _|%r{index}, %r{value}, 0xffffffff;"
                ));
            }

            // images
            nir_intrinsic_image_size => {

                for comp in 0..intrin.def.num_components {
                    let query = match comp {
                        0 => "width",
                        1 => "height",
                        2 => "depth",
                        _ => unreachable!("unknown tex query"),
                    };

                    let dest = def_string(&intrin.def, comp);
                    let surf = intrin.get_src(0).as_uint().unwrap();
                    self.block
                        .push(format!("\tsuq.{query}.b32 {dest}, [surf{surf}];"));
                }
            }

            _ => unreachable!("Unknown intrinsic {}", info.name()),
        }
    }

    fn parse_jump(&mut self, jump: &nir_jump_instr) {
        match jump.type_ {
            nir_jump_goto => {
                let jump_target = jump.target().unwrap().index;
                self.block.push(format!("\t\tbra b{jump_target};"));
            }
            nir_jump_goto_if => {
                let jump_target = jump.target().unwrap().index;
                let else_target = jump.else_target().unwrap().index;
                let cond = &jump.condition.as_def().index;

                self.block.extend_from_slice(&[
                    format!("\t@%r{cond}\tbra b{jump_target};"),
                    format!("\t\tbra b{else_target};"),
                ]);
            }
            _ => unreachable!("Unsupported jump instruction: {}", jump.type_),
        }
    }

    fn parse_tex(&mut self, tex: &nir_tex_instr) {
        let tex_idx = tex.texture_index;
        let index = tex.def.index;
        self.create_dest_var(&tex.def);

        let mut coords = 0;
        for src in tex.srcs_as_slice() {
            match src.src_type {
                nir_tex_src_coord => {
                    coords = src.src.as_def().index;
                },
                nir_tex_src_lod => {
                    assert_eq!(src.src.as_uint(), Some(0));
                },
                _ => unreachable!("unknown tex src type {}", src.src_type),
            }
        }

        match tex.op {
            nir_texop_txl => {
                let sampler_idx = tex.sampler_index;
                let geom = match tex.sampler_dim {
                    GLSL_SAMPLER_DIM_1D => "1d",
                    _ => unreachable!("unkown sampler dimension"),
                };

                let dtype = match tex.dest_type {
                    nir_type_float32 => "f32",
                    _ => unreachable!("unknown dest type"),
                };

                // TODO: are coords always f32?
                self.block.push(format!(
                    "\ttex.{geom}.v4.{dtype}.f32 %r{index}, [tex{tex_idx}, sampler{sampler_idx}, {{%r{coords}}}];"
                ));
            }
            nir_texop_txs => {
                for comp in 0..tex.def.num_components {
                    let query = match comp {
                        0 => "width",
                        1 => "height",
                        2 => "depth",
                        _ => unreachable!("unknown tex query"),
                    };
                    let dest = def_string(&tex.def, comp);
                    self.block
                        .push(format!("\ttxq.{query}.b32 {dest}, [tex{tex_idx}];"));
                }
            }
            _ => unreachable!("Unsupported tex instruction: {}", tex.op),
        }
    }

    fn parse_instruction(&mut self, instr: &nir_instr) {
        match instr.type_ {
            nir_instr_type_load_const => {
                let load_const = instr.as_load_const().unwrap();
                debug_assert_eq!(load_const.def.num_components, 1);

                let index = load_const.def.index;
                let bit_size = load_const.def.bit_size;

                self.create_dest_var(&load_const.def);
                let val = match bit_size {
                    64 => unsafe { load_const.values()[0].u64_ },
                    32 => unsafe { load_const.values()[0].u32_ }.into(),
                    16 => unsafe { load_const.values()[0].u16_ }.into(),
                    8 => unsafe { load_const.values()[0].u8_ }.into(),
                    1 => unsafe { load_const.values()[0].b }.into(),
                    _ => unreachable!("unsupported load_const"),
                };

                // Yeah....
                if bit_size == 1 {
                    self.block.push(format!("\tmov.pred %r{index}, {val};"));
                } else if bit_size == 8 {
                    self.vars.push(format!("\t.reg .b16 %r{index}load_const;"));
                    self.block.extend_from_slice(&[
                        format!("\tmov.b16 %r{index}load_const, {{{val}, 0}};"),
                        format!("\tmov.b16 {{%r{index}, _}}, %r{index}load_const;"),
                    ]);
                } else {
                    self.block
                        .push(format!("\tmov.b{bit_size} %r{index}, {val};"));
                }
            }
            nir_instr_type_undef => {
                let undef = instr.as_undef().unwrap();
                self.create_dest_var(&undef.def);
            }
            nir_instr_type_alu => self.parse_alu(instr.as_alu().unwrap()),
            nir_instr_type_intrinsic => self.parse_intrinsic(instr.as_intrinsic().unwrap()),
            nir_instr_type_jump => self.parse_jump(instr.as_jump().unwrap()),
            nir_instr_type_tex => self.parse_tex(instr.as_tex().unwrap()),
            _ => unreachable!("Unsupported instruction type {}", instr.type_),
        }
    }
}

#[no_mangle]
pub extern "C" fn nir_to_ptx(nir: *const nir_shader, options: NirToPtxOptions) -> NirToPtxOutput {
    let mut state = NirToPtxState::new(nir, options);
    state.init();
    state.parse().unwrap();
    state.finalize()
}

#[no_mangle]
pub extern "C" fn nir_to_ptx_free(ptx: NirToPtxOutput) {
    unsafe { Vec::from_raw_parts(ptx.ptx, ptx.ptx_len, ptx.ptx_capacity) };
}
