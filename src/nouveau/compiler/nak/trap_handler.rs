// Copyright © 2026 Christoph Bumiller
// SPDX-License-Identifier: MIT

use crate::api::ShaderBin;
use crate::ir::*;
use compiler::cfg::CFGBuilder;
use nak_bindings::*;
use rustc_hash::FxBuildHasher;

const _: () = assert!(std::mem::size_of::<nak_trap_warp_data>() % 8 == 0);

const B64_LO_OFFSET: usize = if cfg!(target_endian = "little") { 0 } else { 4 };
const B64_HI_OFFSET: usize = if cfg!(target_endian = "little") { 4 } else { 0 };

/// The trap handler does the following:
///
/// ╭─[ENTRY] save clobbered registers to high local memory
/// │    │    check for warp error and resume if zero
/// │    │
/// │ [REPORT TO DRIVER] dump registers
/// │    │               increment active_counter and set status
/// │ [SAVE TIMER]<───╮
/// │    │            │
/// │ [SPIN TIMER]<╮  │ delay between reading request value
/// │    │ ╰───────╯  │
/// │    │            │
/// │ [CHECK REQUEST] │ check for resume/exit/no request
/// │    │     ╰──────╯
/// │    │
/// ╰>[RESUME] restore registers and jump to TRAP_RETURN_PC

#[derive(Copy, Clone)]
enum HandlerBlock {
    Entry = 0,
    ReportToDriver = 1,
    TimerSave = 2,
    TimerSpin = 3,
    CheckRequest = 4,
    CheckTermination = 5,
    Resume = 6,
    Count = 7,
}
impl From<HandlerBlock> for u32 {
    fn from(value: HandlerBlock) -> Self {
        value as u32
    }
}

pub struct TrapHandlerBuilder<'a> {
    sm: &'a ShaderModelInfo,
    alloc: SSAValueAllocator,
    b: InstrBuilder<'a>,
    cfg: CFGBuilder<u32, BasicBlock, FxBuildHasher>,
    temp_reg: RegRef,
    temp_ureg: RegRef, // NOTE: shares spill slot with pred_reg
    addr_reg_lo: RegRef,
    addr_reg_hi: RegRef,
    addr_reg: RegRef,
    pred_reg: RegRef, // NOTE: shares spill slot with temp_ureg
    trap_area_addr: u64,
    labels: [Label; HandlerBlock::Count as usize],
    always_resume: bool,
}

impl<'a> TrapHandlerBuilder<'a> {
    pub fn new(
        sm: &'a ShaderModelInfo,
        trap_area_addr: u64,
        always_resume: bool,
    ) -> Self {
        let mut label_alloc = LabelAllocator::new();
        TrapHandlerBuilder {
            sm: sm,
            alloc: SSAValueAllocator::new(),
            b: InstrBuilder::new(sm),
            cfg: CFGBuilder::<_, _, FxBuildHasher>::new(),
            temp_reg: RegRef::new(RegFile::GPR, 0, 1),
            temp_ureg: RegRef::new(RegFile::UGPR, 0, 1),
            addr_reg_lo: RegRef::new(RegFile::GPR, 2, 1),
            addr_reg_hi: RegRef::new(RegFile::GPR, 3, 1),
            addr_reg: RegRef::new(RegFile::GPR, 2, 2),
            pred_reg: RegRef::new(RegFile::Pred, 0, 1),
            trap_area_addr: trap_area_addr,
            labels: std::array::from_fn(|_| label_alloc.alloc()),
            always_resume: always_resume,
        }
    }

    pub fn build(mut self) -> Box<ShaderBin> {
        self.build_entry();
        self.end_block(HandlerBlock::Entry);
        self.build_report();
        self.end_block(HandlerBlock::ReportToDriver);
        self.build_timer_save();
        self.end_block(HandlerBlock::TimerSave);
        self.build_timer_spin(5000);
        self.end_block(HandlerBlock::TimerSpin);
        self.build_check_request();
        self.end_block(HandlerBlock::CheckRequest);
        self.build_check_termination();
        self.end_block(HandlerBlock::CheckTermination);
        self.build_resume();
        self.end_block(HandlerBlock::Resume);
        self.cfg
            .add_edge(HandlerBlock::Entry.into(), HandlerBlock::Resume.into());
        self.cfg.add_edge(
            HandlerBlock::Entry.into(),
            HandlerBlock::ReportToDriver.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::ReportToDriver.into(),
            HandlerBlock::TimerSave.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::TimerSave.into(),
            HandlerBlock::TimerSpin.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::TimerSpin.into(),
            HandlerBlock::TimerSpin.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::TimerSpin.into(),
            HandlerBlock::CheckRequest.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::CheckRequest.into(),
            HandlerBlock::TimerSave.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::CheckRequest.into(),
            HandlerBlock::CheckTermination.into(),
        );
        self.cfg.add_edge(
            HandlerBlock::CheckTermination.into(),
            HandlerBlock::Resume.into(),
        );
        let f = Function {
            ssa_alloc: self.alloc,
            phi_alloc: PhiAllocator::new(),
            blocks: self.cfg.as_cfg(true),
        };
        let cs_info_dummy = ComputeShaderInfo {
            local_size: [32, 1, 1],
            smem_size: 0,
        };
        let info = ShaderInfo {
            internal: true,
            max_warps_per_sm: 0,
            num_gprs: 4,
            num_control_barriers: 0,
            num_instrs: 0,
            num_static_cycles: 0,
            num_spills_to_mem: 0,
            num_fills_from_mem: 0,
            num_spills_to_reg: 0,
            num_fills_from_reg: 0,
            slm_size: 0x10,
            max_crs_depth: 0,
            uses_global_mem: true,
            writes_global_mem: true,
            uses_fp64: false,
            uses_ttu: false,
            stage: ShaderStageInfo::Compute(cs_info_dummy),
            io: ShaderIoInfo::None,
        };
        let s = Shader {
            sm: self.sm,
            info: info,
            functions: vec![f],
        };
        let code = self.sm.encode_shader(&s);
        Box::new(ShaderBin::new(&self.sm, &s.info, None, code, ""))
    }

    fn end_block(&mut self, label: HandlerBlock) {
        let instrs = std::mem::replace(&mut self.b, InstrBuilder::new(self.sm))
            .into_vec();
        self.cfg.add_node(
            label.into(),
            BasicBlock {
                label: self.labels[label as usize],
                uniform: true,
                instrs: instrs,
            },
        );
    }

    fn build_entry(&mut self) {
        self.b.push_op(OpBPt {
            op: BPtOp::Drain,
            payload: 0,
            cal_target: 0,
        });
        self.push_registers();
        self.load_sval(self.temp_reg, NAK_SV_WARPERRORSTATUS);
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Eq,
            IntCmpType::U32,
            self.temp_reg.into(),
            Src::ZERO,
        );
        self.b.push_op(OpBra {
            target: self.labels[HandlerBlock::Resume as usize],
            cond: self.pred_reg.into(),
        });
    }

    fn build_report(&mut self) {
        self.load_addr_reg_warp();
        self.dump_svals();
        self.dump_ugprs();
        self.dump_upreds();
        self.dump_bars();
        self.load_addr_reg_lane_from_warp();
        self.dump_gprs();
        self.dump_tids();
        self.dump_preds();
        self.b.push_op(OpMemBar {
            scope: MemScope::System,
        });
        self.load_addr_reg_base();
        self.add_active_counter(1);
        self.load_addr_reg_warp();
        self.set_status(NAK_TRAP_STATUS_ACTIVE);
        self.b.push_op(OpMemBar {
            scope: MemScope::System,
        });
        self.b.push_op(OpCCtl {
            op: CCtlOp::IVAll,
            mem_space: MemSpace::Global(MemAddrType::A64),
            addr: Src::ZERO,
            addr_offset: 0,
        });
    }

    fn build_timer_save(&mut self) {
        self.load_sval(self.addr_reg_hi, NAK_SV_GLOBALTIMER_LO);
        // fall through to TimerSpin
    }

    /// Spin for at least `min_ticks` ticks of the global timer so we don't spam memory requests.
    fn build_timer_spin(&mut self, min_ticks: u32) {
        let ticks_start: Src = self.addr_reg_hi.into();
        let ticks_now: Src =
            self.load_sval(self.addr_reg_lo, NAK_SV_GLOBALTIMER_LO);
        self.iadd2(
            self.temp_reg.into(),
            false,
            ticks_now,
            ticks_start.ineg(),
            false,
        );
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Lt,
            IntCmpType::U32,
            self.temp_reg.into(),
            min_ticks.into(),
        );
        self.b.push_op(OpBra {
            target: self.labels[HandlerBlock::TimerSpin as usize],
            cond: self.pred_reg.into(),
        });
        // fall through to CheckRequest
    }

    fn reset_driver_request(&mut self) {
        let offset =
            std::mem::offset_of!(nak_trap_warp_data, driver_request) as i32;
        self.store(offset, Src::ZERO, MemType::B32);
        self.b.push_op(OpMemBar {
            scope: MemScope::System,
        });
    }

    fn build_check_request(&mut self) {
        self.load_addr_reg_warp();
        if self.always_resume {
            self.load_imm(NAK_TRAP_DRIVER_REQUEST_RESUME as u32);
        } else {
            let offset =
                std::mem::offset_of!(nak_trap_warp_data, driver_request) as i32;
            self.load32_tole(self.temp_reg.into(), offset);
        }
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Eq,
            IntCmpType::U32,
            self.temp_reg.into(),
            (NAK_TRAP_DRIVER_REQUEST_NONE as u32).into(),
        );
        self.b.push_op(OpBra {
            target: self.labels[HandlerBlock::TimerSave as usize],
            cond: self.pred_reg.into(),
        });
        // fall through to CheckTermination: only REQUEST_RESUME or EXIT or invalid request are left
    }

    fn build_check_termination(&mut self) {
        self.reset_driver_request();
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Ne,
            IntCmpType::U32,
            self.temp_reg.into(),
            (NAK_TRAP_DRIVER_REQUEST_RESUME as u32).into(),
        );
        self.set_status(NAK_TRAP_STATUS_INACTIVE);
        self.load_addr_reg_base();
        self.add_active_counter(-1);
        self.b
            .predicate(self.pred_reg.into())
            .push_op(OpExit { no_atexit: true });
        // fall through to Resume
    }

    fn build_resume(&mut self) {
        self.pop_registers();
        self.b.push_op(OpRtT { op: RtTOp::Return });
        self.b.push_op(OpExit { no_atexit: true });
    }

    fn add_active_counter(&mut self, value: i32) {
        let counter_offset =
            std::mem::offset_of!(nak_trap_data, active_counter) as i32;
        self.load_imm(value as u32);
        self.b.push_op(OpAtom {
            dst: self.temp_reg.into(),
            addr: self.addr_reg.into(),
            uniform_address: Src::ZERO,
            cmpr: Src::ZERO,
            data: self.temp_reg.into(),
            atom_op: AtomOp::Add,
            atom_type: AtomType::I32,
            addr_offset: counter_offset.into(),
            addr_stride: OffsetStride::X1,
            mem_space: MemSpace::Global(MemAddrType::A64),
            mem_order: MemOrder::Strong(MemScope::System),
            mem_eviction_priority: MemEvictionPriority::First,
        });
    }

    fn set_status(&mut self, status: u8) {
        let status_offset =
            std::mem::offset_of!(nak_trap_warp_data, status) as i32;
        self.load_imm(status as u32);
        self.store(status_offset, self.temp_reg.into(), MemType::B32);
    }

    fn dump_offset_reg(&self, reg: RegRef) -> i32 {
        let r_base = std::mem::offset_of!(nak_trap_lane_data, r) as i32;
        let p_base = std::mem::offset_of!(nak_trap_lane_data, p) as i32;
        let ur_base = std::mem::offset_of!(nak_trap_warp_data, ur) as i32;
        let up_base = std::mem::offset_of!(nak_trap_warp_data, up) as i32;
        let b_base = std::mem::offset_of!(nak_trap_warp_data, bar) as i32;
        match reg.file() {
            RegFile::GPR => r_base + (reg.base_idx() as i32) * 4,
            RegFile::UGPR => ur_base + (reg.base_idx() as i32) * 4,
            RegFile::Pred => p_base + (reg.base_idx() as i32) * 1,
            RegFile::UPred => up_base + (reg.base_idx() as i32) * 1,
            RegFile::Bar => b_base + (reg.base_idx() as i32) * 4,
            _ => panic!("Unexpected register file"),
        }
    }

    fn dump_gprs(&mut self) {
        let storage = nak_trap_lane_data::default();
        let num_regs =
            self.sm.num_regs(RegFile::GPR).min(storage.r.len() as u32);
        for r_idx in 0..num_regs {
            let reg = RegRef::new(RegFile::GPR, r_idx as u32, 1);
            if [self.temp_reg, self.addr_reg_lo, self.addr_reg_hi]
                .contains(&reg)
            {
                self.unspill_to(self.temp_reg.into(), reg);
                self.store_le(
                    self.dump_offset_reg(reg),
                    self.temp_reg.into(),
                    MemType::B32,
                );
            } else {
                self.store_le(
                    self.dump_offset_reg(reg),
                    reg.into(),
                    MemType::B32,
                );
            }
        }
    }

    fn dump_ugprs(&mut self) {
        let storage = nak_trap_warp_data::default();
        let num_regs =
            self.sm.num_regs(RegFile::UGPR).min(storage.ur.len() as u32);
        for r_idx in 0..num_regs {
            let reg = RegRef::new(RegFile::UGPR, r_idx as u32, 1);
            self.b.push_op(OpMov {
                dst: self.temp_reg.into(),
                src: reg.into(),
                quad_lanes: 0xf,
            });
            self.store_le(
                self.dump_offset_reg(reg),
                self.temp_reg.into(),
                MemType::B32,
            );
        }
    }

    fn dump_tids(&mut self) {
        for (sv, offset) in [
            (NAK_SV_TID_X, std::mem::offset_of!(nak_trap_lane_data, tid)),
            (
                NAK_SV_TID_Y,
                std::mem::offset_of!(nak_trap_lane_data, tid) + 4,
            ),
            (
                NAK_SV_TID_Z,
                std::mem::offset_of!(nak_trap_lane_data, tid) + 8,
            ),
        ] {
            let val = self.load_sval(self.temp_reg, sv);
            self.store_le(offset as i32, val, MemType::B32);
        }
    }

    fn dump_preds(&mut self) {
        let storage = nak_trap_lane_data::default();
        self.unspill(self.pred_reg);
        let num_preds =
            self.sm.num_regs(RegFile::Pred).min(storage.p.len() as u32);
        // TODO: use P2R
        for p_idx in 0..num_preds {
            let pred = RegRef::new(RegFile::Pred, p_idx as u32, 1);
            let val = self.pred_to_gpr(self.temp_reg, pred);
            self.store(self.dump_offset_reg(pred), val, MemType::U8);
        }
    }

    fn dump_upreds(&mut self) {
        let storage = nak_trap_warp_data::default();
        let num_upreds = self
            .sm
            .num_regs(RegFile::UPred)
            .min(storage.up.len() as u32);
        if num_upreds == 0 {
            return;
        }
        // TODO: use UP2UR
        for up_idx in 0..num_upreds {
            let upred = RegRef::new(RegFile::UPred, up_idx as u32, 1);
            self.b.push_op(OpPLop3 {
                dsts: [self.pred_reg.into(), Dst::None],
                srcs: [true.into(), true.into(), upred.into()],
                ops: [LogicOp3 { lut: 0xaa }, LogicOp3 { lut: 0xaa }],
            });
            let val = self.pred_to_gpr(self.temp_reg, self.pred_reg);
            self.store(
                self.dump_offset_reg(upred),
                self.temp_reg.into(),
                MemType::U8,
            );
        }
    }

    fn dump_svals(&mut self) {
        for (sv, offset) in [
            (
                NAK_SV_CLOCK_LO,
                std::mem::offset_of!(nak_trap_warp_data, clock) + B64_LO_OFFSET,
            ),
            (
                NAK_SV_CLOCK_HI,
                std::mem::offset_of!(nak_trap_warp_data, clock) + B64_HI_OFFSET,
            ),
            (
                NAK_SV_VIRTCFG,
                std::mem::offset_of!(nak_trap_warp_data, virtcfg),
            ),
            (
                NAK_SV_VIRTID,
                std::mem::offset_of!(nak_trap_warp_data, virtid),
            ),
            (
                NAK_SV_GLOBALERRORSTATUS,
                std::mem::offset_of!(nak_trap_warp_data, globalerrorstatus),
            ),
            (
                NAK_SV_WARPERRORSTATUS,
                std::mem::offset_of!(nak_trap_warp_data, warperrorstatus),
            ),
            (
                NAK_SV_ESR_PC,
                std::mem::offset_of!(nak_trap_warp_data, esr_pc)
                    + B64_LO_OFFSET,
            ),
            (
                NAK_SV_ESR_PC_HI,
                std::mem::offset_of!(nak_trap_warp_data, esr_pc)
                    + B64_HI_OFFSET,
            ),
            (
                NAK_SV_CTAID_X,
                std::mem::offset_of!(nak_trap_warp_data, ctaid),
            ),
            (
                NAK_SV_CTAID_Y,
                std::mem::offset_of!(nak_trap_warp_data, ctaid) + 4,
            ),
            (
                NAK_SV_CTAID_Z,
                std::mem::offset_of!(nak_trap_warp_data, ctaid) + 8,
            ),
            (
                NAK_SV_REGALLOC,
                std::mem::offset_of!(nak_trap_warp_data, regalloc),
            ),
        ] {
            let val = self.load_sval(self.temp_reg, sv);
            self.store_le(offset as i32, val, MemType::B32);
        }
    }

    fn dump_bars(&mut self) {
        let num_bars = self
            .sm
            .num_regs(RegFile::Pred)
            .min(NAK_TRAP_LANE_DATA_MAX_PREDS);
        for b_idx in 0..num_bars {
            let bar = RegRef::new(RegFile::Bar, b_idx as u32, 1);
            self.b.push_op(OpBMov {
                dst: self.temp_reg.into(),
                src: bar.into(),
                clear: false,
            });
            self.store_le(
                self.dump_offset_reg(bar),
                self.temp_reg.into(),
                MemType::B32,
            );
        }
        for (b_idx, offset) in [
            (
                BarTSSemantic::TRAP_RETURN_PC_LO,
                std::mem::offset_of!(nak_trap_warp_data, trap_return_pc)
                    + B64_LO_OFFSET,
            ),
            (
                BarTSSemantic::TRAP_RETURN_PC_HI,
                std::mem::offset_of!(nak_trap_warp_data, trap_return_pc)
                    + B64_HI_OFFSET,
            ),
            (
                BarTSSemantic::TRAP_RETURN_MASK,
                std::mem::offset_of!(nak_trap_warp_data, trap_return_mask),
            ),
        ] {
            let bar = RegRef::new(RegFile::Bar, b_idx as u32, 1);
            self.b.push_op(OpBMov {
                dst: self.temp_reg.into(),
                src: bar.into(),
                clear: false,
            });
            self.store_le(offset as i32, self.temp_reg.into(), MemType::B32);
        }
    }

    fn push_registers(&mut self) {
        self.spill(self.temp_reg);
        self.spill(self.addr_reg_hi);
        self.spill(self.addr_reg_lo);
        self.spill(self.pred_reg);
    }

    fn pop_registers(&mut self) {
        self.unspill(self.pred_reg);
        self.unspill(self.addr_reg_lo);
        self.unspill(self.addr_reg_hi);
        self.unspill(self.temp_reg);
    }

    fn load_imm(&mut self, value: u32) {
        self.b.push_op(OpMov {
            dst: self.temp_reg.into(),
            src: Src::new_imm_u32(value),
            quad_lanes: 0xf,
        });
    }

    fn load_addr_reg_base(&mut self) {
        self.b.push_op(OpMov {
            dst: self.addr_reg_lo.into(),
            src: Src::new_imm_u32(self.trap_area_addr as u32),
            quad_lanes: 0xf,
        });
        self.b.push_op(OpMov {
            dst: self.addr_reg_hi.into(),
            src: Src::new_imm_u32((self.trap_area_addr >> 32) as u32),
            quad_lanes: 0xf,
        });
    }

    fn load_addr_reg_lane_from_warp(&mut self) {
        let lane = self.load_sval(self.temp_reg, NAK_SV_LANE_ID);
        let lane_offset = std::mem::offset_of!(nak_trap_warp_data, lane);
        let lane_stride = std::mem::size_of::<nak_trap_lane_data>();
        self.b.push_op(OpIMad {
            dst: self.temp_reg.into(),
            srcs: [lane, Src::new_imm_u32(lane_stride as u32), Src::ZERO],
            signed: false,
        });
        self.b.push_op(OpIAdd3 {
            dst: self.addr_reg_lo.into(),
            overflow: [self.pred_reg.into(), Dst::None],
            srcs: [
                self.addr_reg_lo.into(),
                Src::new_imm_u32(lane_offset as u32),
                self.temp_reg.into(),
            ],
        });
        self.iadd2(
            self.addr_reg_hi.into(),
            false,
            self.addr_reg_hi.into(),
            Src::ZERO,
            true,
        );
    }

    fn load_addr_reg_warp(&mut self) {
        let warp_offset = std::mem::offset_of!(nak_trap_data, warp) as u32;
        let warp_stride = std::mem::size_of::<nak_trap_warp_data>() as u32;
        let sm_stride = warp_stride * max_warps_per_sm(self.sm, 1);

        let warp = self.load_sval_bitfield(self.temp_reg, NAK_SV_VIRTID, 8, 6);
        self.b.push_op(OpIMad {
            dst: self.addr_reg_lo.into(),
            srcs: [warp, Src::new_imm_u32(warp_stride), Src::ZERO],
            signed: false,
        });
        let sm = self.load_sval_bitfield(self.temp_reg, NAK_SV_VIRTID, 20, 8);
        self.b.push_op(OpIMad {
            dst: self.addr_reg_lo.into(),
            srcs: [sm, Src::new_imm_u32(sm_stride), self.addr_reg_lo.into()],
            signed: false,
        });
        self.load_imm(self.trap_area_addr as u32);
        self.b.push_op(OpIAdd3 {
            dst: self.addr_reg_lo.into(),
            overflow: [self.pred_reg.into(), Dst::None],
            srcs: [
                self.addr_reg_lo.into(),
                Src::new_imm_u32(warp_offset),
                self.temp_reg.into(),
            ],
        });
        self.load_imm((self.trap_area_addr >> 32) as u32);
        self.b.push_op(OpIAdd3X {
            dst: self.addr_reg_hi.into(),
            overflow: [Dst::None, Dst::None],
            srcs: [Src::ZERO, self.temp_reg.into(), Src::ZERO],
            carry: [self.pred_reg.into(), false.into()],
        });
    }

    fn pred_to_gpr(&mut self, dst: RegRef, pred: RegRef) -> Src {
        let cond: Src = pred.into();
        self.b.push_op(OpSel {
            dst: dst.into(),
            cond: cond.bnot(),
            srcs: [Src::ZERO, Src::new_imm_u32(1)],
        });
        dst.into()
    }

    fn load_sval(&mut self, dst: RegRef, sv: u8) -> Src {
        self.b.push_op(OpS2R {
            dst: dst.into(),
            idx: sv,
        });
        dst.into()
    }

    fn load_sval_bitfield(
        &mut self,
        dst: RegRef,
        sv: u8,
        first_bit: u8,
        num_bits: u8,
    ) -> Src {
        let val = self.load_sval(dst, sv);
        self.b.push_op(OpShf {
            dst: dst.into(),
            low: val,
            high: Src::ZERO,
            shift: Src::new_imm_u32(first_bit as u32),
            right: true,
            wrap: false,
            data_type: IntType::U32,
            dst_high: false,
        });
        self.b.push_op(OpLop3 {
            dst: dst.into(),
            srcs: [
                dst.into(),
                Src::new_imm_u32((1 << num_bits) - 1),
                Src::ZERO,
            ],
            op: LogicOp2::And.to_lut(),
        });
        dst.into()
    }

    fn spill_addr(&self, reg: RegRef) -> i32 {
        if reg == self.temp_reg {
            return -4;
        }
        if reg == self.addr_reg_lo {
            return -8;
        }
        if reg == self.addr_reg_hi {
            return -12;
        }
        if reg == self.pred_reg || reg == self.temp_ureg {
            return -16;
        }
        unreachable!()
    }
    fn spill(&mut self, reg: RegRef) {
        let src: Src = if reg.file() == RegFile::Pred {
            self.pred_to_gpr(self.temp_reg, reg)
        } else if reg.file() == RegFile::UGPR {
            self.b.push_op(OpMov {
                dst: self.temp_reg.into(),
                src: reg.into(),
                quad_lanes: 0xf,
            });
            self.temp_reg.into()
        } else {
            reg.into()
        };
        self.b.push_op(OpSt {
            addr: Src::ZERO,
            uniform_addr: Src::ZERO,
            data: src,
            offset: self.spill_addr(reg),
            access: MemAccess {
                mem_type: MemType::B32,
                space: MemSpace::Local,
                order: MemOrder::Strong(MemScope::CTA),
                eviction_priority: MemEvictionPriority::Normal,
            },
            stride: OffsetStride::X1,
        });
    }

    fn unspill_to(&mut self, dst: Dst, reg: RegRef) {
        self.b.push_op(OpLd {
            dst: dst,
            addr: Src::ZERO,
            uniform_addr: Src::ZERO,
            pred: true.into(),
            offset: self.spill_addr(reg),
            stride: OffsetStride::X1,
            access: MemAccess {
                mem_type: MemType::B32,
                space: MemSpace::Local,
                order: MemOrder::Strong(MemScope::CTA),
                eviction_priority: MemEvictionPriority::Normal,
            },
        });
    }

    fn unspill(&mut self, reg: RegRef) {
        let dst: Dst =
            if reg.file() == RegFile::Pred || reg.file() == RegFile::UGPR {
                self.temp_reg.into()
            } else {
                reg.into()
            };
        self.unspill_to(dst, reg);
        if reg.file() == RegFile::Pred {
            self.isetp(
                reg.into(),
                IntCmpOp::Ne,
                IntCmpType::U32,
                self.temp_reg.into(),
                Src::ZERO,
            );
        } else if reg.file() == RegFile::UGPR {
            self.b.push_op(OpR2UR {
                dst: reg.into(),
                src: self.temp_reg.into(),
            });
        }
    }

    fn isetp(
        &mut self,
        dst: Dst,
        op: IntCmpOp,
        ty: IntCmpType,
        src0: Src,
        src1: Src,
    ) {
        self.b.push_op(OpISetP {
            dst: dst,
            set_op: PredSetOp::And,
            cmp_op: op,
            cmp_type: ty,
            ex: false,
            srcs: [src0, src1],
            accum: true.into(),
            low_cmp: true.into(),
        });
    }
    fn iadd2(
        &mut self,
        dst: Dst,
        wr_carry: bool,
        src0: Src,
        src1: Src,
        rd_carry: bool,
    ) {
        let overflow: Dst = if wr_carry {
            self.pred_reg.into()
        } else {
            Dst::None
        };
        if rd_carry {
            self.b.push_op(OpIAdd3X {
                dst: dst,
                overflow: [overflow, Dst::None],
                srcs: [src0, src1, Src::ZERO],
                carry: [self.pred_reg.into(), false.into()],
            });
        } else {
            self.b.push_op(OpIAdd3 {
                dst: dst,
                overflow: [overflow, Dst::None],
                srcs: [src0, src1, Src::ZERO],
            });
        }
    }

    fn to_host_endianness(&mut self, value: Src) -> Src {
        if cfg!(target_endian = "little") {
            value
        } else {
            match value.src_ref {
                SrcRef::Zero => value,
                SrcRef::Imm32(_) => value,
                SrcRef::Reg(reg) => {
                    assert!(reg.file() == RegFile::GPR);
                    self.b.push_op(OpPrmt {
                        dst: self.temp_reg.into(),
                        srcs: [reg.into(), Src::ZERO],
                        sel: Src::new_imm_u32(0x0123),
                        mode: PrmtMode::Index,
                    });
                    self.temp_reg.into()
                }
                _ => panic!("unhandled value type"),
            }
        }
    }
    fn from_host_endianness(&mut self, reg: RegRef) -> RegRef {
        assert!(reg.file() == RegFile::GPR);
        if cfg!(target_endian = "little") {
            reg
        } else {
            self.b.push_op(OpPrmt {
                dst: reg.into(),
                srcs: [reg.into(), Src::ZERO],
                sel: Src::new_imm_u32(0x0123),
                mode: PrmtMode::Index,
            });
            reg
        }
    }

    fn store(&mut self, offset: i32, value: Src, mem_type: MemType) {
        self.b.push_op(OpSt {
            addr: self.addr_reg.into(),
            uniform_addr: Src::ZERO,
            data: value,
            offset: offset as i32,
            access: MemAccess {
                mem_type: mem_type,
                space: MemSpace::Global(MemAddrType::A64),
                order: MemOrder::Strong(MemScope::System),
                eviction_priority: MemEvictionPriority::Normal,
            },
            stride: OffsetStride::X1,
        });
    }
    fn store_le(&mut self, offset: i32, le_value: Src, mem_type: MemType) {
        let value: Src = self.to_host_endianness(le_value);
        self.store(offset, value, mem_type);
    }

    fn load32(&mut self, dst: RegRef, offset: i32) -> RegRef {
        self.b.push_op(OpLd {
            dst: dst.into(),
            addr: self.addr_reg.into(),
            uniform_addr: Src::ZERO,
            pred: true.into(),
            offset: offset,
            stride: OffsetStride::X1,
            access: MemAccess {
                mem_type: MemType::B32,
                space: MemSpace::Global(MemAddrType::A64),
                order: MemOrder::Strong(MemScope::System),
                eviction_priority: MemEvictionPriority::First,
            },
        });
        dst
    }
    fn load32_tole(&mut self, dst: RegRef, offset: i32) -> RegRef {
        self.load32(dst, offset);
        self.from_host_endianness(dst)
    }
}
