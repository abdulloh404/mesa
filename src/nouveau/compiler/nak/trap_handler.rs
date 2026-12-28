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
/// │ [REPORT TO DRIVER] increment active_counter and set status
/// │    │
/// │ [TIMER SAVE]◄───────╮ ! temp_reg blocked by timeout counter in ! area
/// │    │                │ !
/// │ [TIMER SPIN]◄╮      │ ! delay between reading request value
/// │    ╭╯╰───────╯      │ !
/// │    │                │ !
/// │ [CHECK REQUEST 1]   │ ! load request into addr_reg_lo and check for NONE
/// │    ╭╯ ╰╮            │ !
/// │    ▼ [CHECK TIMEOUT]│ ! if NONE, check for timeout
/// │╭───│◄─────╯ ╰─────▶─┤
/// ││   │                │
/// ││[CHECK REQUEST 2]   ▲ check for DUMP_REGISTERS
/// ││   ╭╯   ╰╮          │
/// ││   │ [DUMP REGS]    │
/// ││   │     ╰──────────╯
/// ││   │
/// │╰▶[CHECK TERMINATION] decrement active_counter, reset status
/// │    ╭╯ ╰EXIT
/// │    │
/// ╰▶[RESUME] restore registers and return (rtt)

#[derive(Copy, Clone)]
enum HandlerBlock {
    Entry = 0,
    ReportToDriver = 1,
    TimerSave = 2,
    TimerSpin = 3,
    CheckRequest1 = 4,
    CheckTimeout = 5,
    CheckRequest2 = 6,
    CheckTermination = 7,
    RegisterDump = 8,
    Resume = 9,
    Count = 10,
}
impl From<HandlerBlock> for u32 {
    fn from(value: HandlerBlock) -> Self {
        value as u32
    }
}

const CFG_EDGES: [(HandlerBlock, HandlerBlock); 14] = [
    (HandlerBlock::Entry, HandlerBlock::Resume),
    (HandlerBlock::Entry, HandlerBlock::ReportToDriver),
    (HandlerBlock::ReportToDriver, HandlerBlock::TimerSave),
    (HandlerBlock::TimerSave, HandlerBlock::TimerSpin),
    (HandlerBlock::TimerSpin, HandlerBlock::TimerSpin),
    (HandlerBlock::TimerSpin, HandlerBlock::CheckRequest1),
    (HandlerBlock::CheckRequest1, HandlerBlock::CheckTimeout),
    (HandlerBlock::CheckRequest1, HandlerBlock::CheckRequest2),
    (HandlerBlock::CheckTimeout, HandlerBlock::TimerSave),
    (HandlerBlock::CheckTimeout, HandlerBlock::CheckTermination),
    (HandlerBlock::CheckRequest2, HandlerBlock::RegisterDump),
    (HandlerBlock::CheckRequest2, HandlerBlock::CheckTermination),
    (HandlerBlock::CheckTermination, HandlerBlock::Resume),
    (HandlerBlock::RegisterDump, HandlerBlock::TimerSave),
];

pub struct TrapHandlerBuilder<'a> {
    sm: &'a ShaderModelInfo,
    alloc: SSAValueAllocator,
    b: InstrBuilder<'a>,
    cfg: CFGBuilder<u32, BasicBlock, FxBuildHasher>,
    temp_reg: RegRef,    // timeout counter and misc temporaries
    addr_reg_lo: RegRef, // address, driver request, delay timer
    addr_reg_hi: RegRef, // address, delay timer start
    addr_reg: RegRef,    // 64-bit
    pred_reg: RegRef,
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
        self.load_request();
        self.build_check_request(
            NAK_TRAP_DRIVER_REQUEST_NONE,
            HandlerBlock::CheckTimeout,
            HandlerBlock::CheckRequest2,
        );
        self.end_block(HandlerBlock::CheckRequest1);
        self.build_check_timeout();
        self.end_block(HandlerBlock::CheckTimeout);
        self.build_check_request(
            NAK_TRAP_DRIVER_REQUEST_DUMP_REGISTERS,
            HandlerBlock::RegisterDump,
            HandlerBlock::CheckTermination,
        );
        self.end_block(HandlerBlock::CheckRequest2);
        self.build_check_termination();
        self.end_block(HandlerBlock::CheckTermination);
        self.build_resume();
        self.end_block(HandlerBlock::Resume);
        self.build_register_dump();
        self.end_block(HandlerBlock::RegisterDump);

        for (from, to) in CFG_EDGES {
            self.cfg.add_edge(from.into(), to.into());
        }

        let f = Function {
            ssa_alloc: self.alloc,
            phi_alloc: PhiAllocator::new(),
            blocks: self.cfg.as_cfg(true),
        };
        let cs_info_dummy = ComputeShaderInfo {
            local_size: [32, 1, 1],
            smem_size: 0,
        };
        // TODO: Do we need shaders to declare global memory read/write for the trap handler to work?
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

    /// Add new block with current instructions and @label to CFG.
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

    /// Push registers to stack, check WARPERRORSTATUS and resume if 0.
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
        self.pred_branch(HandlerBlock::Resume, HandlerBlock::ReportToDriver);
    }

    /// Increment the global trap active counter, set the warp's trap state,
    /// initialize timeout.
    fn build_report(&mut self) {
        self.load_addr_base();
        self.add_active_counter(1);
        self.load_addr_warp_data();
        self.write_warp_state();
        self.b.push_op(OpMemBar {
            scope: MemScope::System,
        });
        self.set_status(NAK_TRAP_STATUS_ACTIVE);
        self.flush_caches();
        self.reset_timeout();
        self.branch(HandlerBlock::TimerSave);
    }

    /// @temp_reg = number of times we check @driver_request for not NONE
    /// before exiting the trapped threads.
    /// Should be reset after each handled driver request.
    fn reset_timeout(&mut self) {
        self.load_imm(32);
    }
    /// Decrement @temp_reg and exit if it is 0.
    fn build_check_timeout(&mut self) {
        self.iadd2(
            self.temp_reg.into(),
            false,
            self.temp_reg.into(),
            Src::new_imm_u32(0xffffffff),
            false,
        );
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Eq,
            IntCmpType::U32,
            self.temp_reg.into(),
            Src::ZERO,
        );
        self.load_imm_to(self.addr_reg_lo, NAK_TRAP_DRIVER_REQUEST_EXIT as u32);
        self.pred_branch(
            HandlerBlock::CheckTermination,
            HandlerBlock::TimerSave,
        );
    }

    /// Write registers to nak_trap_warp_regs.
    fn build_register_dump(&mut self) {
        self.load_addr_warp_regs();
        self.dump_svals();
        self.dump_ugprs();
        self.dump_upreds();
        self.dump_bars();
        self.load_addr_lane_regs();
        self.dump_gprs();
        self.dump_tids();
        self.dump_preds();
        self.flush_caches();
        self.load_addr_warp_data();
        self.reset_driver_request();
        self.flush_caches();
        self.reset_timeout();
        self.branch(HandlerBlock::TimerSave);
    }

    /// Load the base value of the delay timer.
    fn build_timer_save(&mut self) {
        self.load_sval(self.addr_reg_hi, NAK_SV_GLOBALTIMER_LO);
        // fall through to TimerSpin
    }

    /// Spin for at least `min_ticks` ticks of the global timer so we don't spam memory requests.
    fn build_timer_spin(&mut self, min_ticks: u32) {
        let ticks_start: Src = self.addr_reg_hi.into();
        let ticks_now: Src =
            self.load_sval(self.addr_reg_lo, NAK_SV_GLOBALTIMER_LO);
        let ticks_delta: RegRef = self.addr_reg_lo;
        self.iadd2(
            ticks_delta.into(),
            false,
            ticks_now,
            ticks_start.ineg(),
            false,
        );
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Lt,
            IntCmpType::U32,
            ticks_delta.into(),
            min_ticks.into(),
        );
        self.pred_branch(HandlerBlock::TimerSpin, HandlerBlock::CheckRequest1);
    }

    /// Let the driver know we are done with the request.
    fn reset_driver_request(&mut self) {
        let offset =
            std::mem::offset_of!(nak_trap_warp_data, driver_request) as i32;
        self.store(offset, Src::ZERO, MemType::B32);
    }

    /// Fetch the driver's next request to @addr_reg_lo.
    fn load_request(&mut self) {
        if self.always_resume {
            self.load_imm(NAK_TRAP_DRIVER_REQUEST_RESUME as u32);
        } else {
            self.load_addr_warp_data();
            let offset =
                std::mem::offset_of!(nak_trap_warp_data, driver_request) as i32;
            self.load32_tole(self.addr_reg_lo.into(), offset);
        }
    }

    /// INPUT: driver request in @addr_reg_lo
    /// Check if the request matches @req and branch.
    fn build_check_request(
        &mut self,
        req: u8,
        req_block: HandlerBlock,
        else_block: HandlerBlock,
    ) {
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Eq,
            IntCmpType::U32,
            self.addr_reg_lo.into(),
            Src::new_imm_u32(req as u32),
        );
        self.pred_branch(req_block, else_block);
    }

    /// Increment or decrement the global trap handler active counter.
    fn add_active_counter(&mut self, value: i32) {
        let counter_offset =
            std::mem::offset_of!(nak_trap_data, active_counter) as i32;
        self.load_imm(value as u32);
        self.b.push_op(OpAtom {
            dst: Dst::None,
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

    /// INPUT: address of nak_trap_warp_data in @addr_reg
    /// Set the warp's trap status.
    fn set_status(&mut self, status: u8) {
        let status_offset =
            std::mem::offset_of!(nak_trap_warp_data, status) as i32;
        let src: Src = if status == 0 {
            Src::ZERO
        } else {
            self.load_imm(status as u32);
            self.temp_reg.into()
        };
        self.store(status_offset, src, MemType::B32);
    }

    /// INPUT: @driver_request in @addr_reg_lo
    fn build_check_termination(&mut self) {
        // stash request, we need P0 but not R0 for load_addr()
        self.mov(self.temp_reg, self.addr_reg_lo);
        self.load_addr_warp_data();
        self.isetp(
            self.pred_reg.into(),
            IntCmpOp::Ne,
            IntCmpType::U32,
            self.temp_reg.into(),
            (NAK_TRAP_DRIVER_REQUEST_RESUME as u32).into(),
        );
        self.reset_driver_request();
        self.set_status(NAK_TRAP_STATUS_INACTIVE);
        self.load_addr_base();
        self.add_active_counter(-1);
        self.b.push_op(OpMemBar {
            scope: MemScope::System,
        });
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

    /// Offset of given register @reg into nak_trap_warp_regs.
    fn reg_dump_offset(&self, reg: RegRef) -> i32 {
        let r_base = std::mem::offset_of!(nak_trap_lane_regs, r);
        let p_base = std::mem::offset_of!(nak_trap_lane_regs, p);
        let ur_base = std::mem::offset_of!(nak_trap_warp_regs, ur);
        let up_base = std::mem::offset_of!(nak_trap_warp_regs, up);
        let b_base = std::mem::offset_of!(nak_trap_warp_regs, bar);
        let offset = match reg.file() {
            RegFile::GPR => r_base + reg.base_idx() as usize * 4,
            RegFile::UGPR => ur_base + reg.base_idx() as usize * 4,
            RegFile::Pred => p_base + reg.base_idx() as usize * 1,
            RegFile::UPred => up_base + reg.base_idx() as usize * 1,
            RegFile::Bar => b_base + reg.base_idx() as usize * 4,
            _ => panic!("Unexpected register file"),
        };
        i32::try_from(offset).unwrap()
    }

    #[allow(dead_code)]
    fn dump_ipa(&mut self) {
        let storage = nak_trap_lane_regs::default();
        let start_addr: u16 = 0x0;
        let end_addr: u16 = storage.attr.len() as u16 * 4;
        for addr in (start_addr..end_addr).step_by(4) {
            self.b.push_op(OpIpa {
                dst: self.temp_reg.into(),
                addr: addr,
                freq: InterpFreq::Pass,
                loc: InterpLoc::Default,
                inv_w: Src::ZERO,
                offset: Src::ZERO,
            });
            self.store_le(
                std::mem::offset_of!(nak_trap_lane_regs, attr) as i32
                    + ((addr - start_addr) as i32),
                self.temp_reg.into(),
                MemType::B32,
            );
        }
    }

    /// Zero out MKILL to dump from killed fragments and helper invocations.
    /// TODO: Save the kill flag in P0 and restore if you use this!
    #[allow(dead_code)]
    fn unkill(&mut self, mask: u32) {
        self.load_imm(mask);
        let bar = RegRef::new(RegFile::Bar, BarTSSemantic::MKILL as u32, 1);
        self.b.push_op(OpBMov {
            dst: bar.into(),
            src: self.temp_reg.into(),
            clear: false,
        });
    }

    fn dump_gprs(&mut self) {
        let storage = nak_trap_lane_regs::default();
        let num_regs =
            self.sm.num_regs(RegFile::GPR).min(storage.r.len() as u32);
        for r_idx in 0..num_regs {
            let reg = RegRef::new(RegFile::GPR, r_idx as u32, 1);
            if [self.temp_reg, self.addr_reg_lo, self.addr_reg_hi]
                .contains(&reg)
            {
                self.unspill_to(self.temp_reg.into(), reg);
                self.store_le(
                    self.reg_dump_offset(reg),
                    self.temp_reg.into(),
                    MemType::B32,
                );
            } else {
                self.store_le(
                    self.reg_dump_offset(reg),
                    reg.into(),
                    MemType::B32,
                );
            }
        }
    }

    fn dump_ugprs(&mut self) {
        let storage = nak_trap_warp_regs::default();
        let num_uregs =
            self.sm.num_regs(RegFile::UGPR).min(storage.ur.len() as u32);
        for ur_idx in 0..num_uregs {
            let ureg = RegRef::new(RegFile::UGPR, ur_idx as u32, 1);
            self.b.push_op(OpMov {
                dst: self.temp_reg.into(),
                src: ureg.into(),
                quad_lanes: 0xf,
            });
            self.store_le(
                self.reg_dump_offset(ureg),
                self.temp_reg.into(),
                MemType::B32,
            );
        }
    }

    fn dump_tids(&mut self) {
        for (sv, offset) in [
            (NAK_SV_TID_X, std::mem::offset_of!(nak_trap_lane_regs, tid)),
            (
                NAK_SV_TID_Y,
                std::mem::offset_of!(nak_trap_lane_regs, tid) + 4,
            ),
            (
                NAK_SV_TID_Z,
                std::mem::offset_of!(nak_trap_lane_regs, tid) + 8,
            ),
            (
                NAK_SV_LANE_ID,
                std::mem::offset_of!(nak_trap_lane_regs, lane),
            ),
        ] {
            self.store_sval(offset, sv);
        }
    }

    fn dump_preds(&mut self) {
        let storage = nak_trap_lane_regs::default();
        self.unspill(self.pred_reg);
        let num_preds =
            self.sm.num_regs(RegFile::Pred).min(storage.p.len() as u32);
        // TODO: use P2R
        for p_idx in 0..num_preds {
            let pred = RegRef::new(RegFile::Pred, p_idx as u32, 1);
            self.pred_to_gpr(self.temp_reg, pred);
            self.store(
                self.reg_dump_offset(pred),
                self.temp_reg.into(),
                MemType::U8,
            );
        }
    }

    fn dump_upreds(&mut self) {
        let storage = nak_trap_warp_regs::default();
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
            self.pred_to_gpr(self.temp_reg, self.pred_reg);
            self.store(
                self.reg_dump_offset(upred),
                self.temp_reg.into(),
                MemType::U8,
            );
        }
    }

    fn dump_svals(&mut self) {
        for (sv, offset) in [
            (
                NAK_SV_CLOCK_LO,
                std::mem::offset_of!(nak_trap_warp_regs, clock) + B64_LO_OFFSET,
            ),
            (
                NAK_SV_CLOCK_HI,
                std::mem::offset_of!(nak_trap_warp_regs, clock) + B64_HI_OFFSET,
            ),
            (
                NAK_SV_GLOBALTIMER_LO,
                std::mem::offset_of!(nak_trap_warp_regs, globaltimer)
                    + B64_LO_OFFSET,
            ),
            (
                NAK_SV_GLOBALTIMER_HI,
                std::mem::offset_of!(nak_trap_warp_regs, globaltimer)
                    + B64_HI_OFFSET,
            ),
            (
                NAK_SV_CTAID_X,
                std::mem::offset_of!(nak_trap_warp_regs, ctaid),
            ),
            (
                NAK_SV_CTAID_Y,
                std::mem::offset_of!(nak_trap_warp_regs, ctaid) + 4,
            ),
            (
                NAK_SV_CTAID_Z,
                std::mem::offset_of!(nak_trap_warp_regs, ctaid) + 8,
            ),
            (
                NAK_SV_VIRTID,
                std::mem::offset_of!(nak_trap_warp_regs, virtid),
            ),
            (
                NAK_SV_VIRTCFG,
                std::mem::offset_of!(nak_trap_warp_regs, virtcfg),
            ),
            (
                NAK_SV_SHADER_TYPE,
                std::mem::offset_of!(nak_trap_warp_regs, shader_type),
            ),
            (
                NAK_SV_REGALLOC,
                std::mem::offset_of!(nak_trap_warp_regs, regalloc),
            ),
            (
                NAK_SV_ESR_PC,
                std::mem::offset_of!(nak_trap_warp_regs, esr_pc)
                    + B64_LO_OFFSET,
            ),
            (
                NAK_SV_ESR_PC_HI,
                std::mem::offset_of!(nak_trap_warp_regs, esr_pc)
                    + B64_HI_OFFSET,
            ),
        ] {
            self.store_sval(offset, sv);
        }
    }

    fn dump_bars(&mut self) {
        let storage = nak_trap_warp_regs::default();
        let num_bars =
            self.sm.num_regs(RegFile::Bar).min(storage.bar.len() as u32);
        for b_idx in 0..num_bars {
            let bar = RegRef::new(RegFile::Bar, b_idx as u32, 1);
            self.store_barrier(self.reg_dump_offset(bar), b_idx);
        }
        for (b_idx, offset) in [
            (
                BarTSSemantic::MACTIVE,
                std::mem::offset_of!(nak_trap_warp_regs, mactive),
            ),
            (
                BarTSSemantic::MEXITED,
                std::mem::offset_of!(nak_trap_warp_regs, mexited),
            ),
            (
                BarTSSemantic::MKILL,
                std::mem::offset_of!(nak_trap_warp_regs, mkill),
            ),
        ] {
            self.store_barrier(i32::try_from(offset).unwrap(), b_idx as u32);
        }
    }

    /// Write the register values for which each warp has its own space.
    fn write_warp_state(&mut self) {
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
            self.store_barrier(i32::try_from(offset).unwrap(), b_idx as u32);
        }

        for (sv, offset) in [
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
        ] {
            self.store_sval(offset, sv);
        }
    }

    fn branch(&mut self, target: HandlerBlock) {
        self.b.push_op(OpBra {
            target: self.labels[target as usize],
            cond: true.into(),
        });
    }
    fn pred_branch(&mut self, target: HandlerBlock, else_block: HandlerBlock) {
        self.b.push_op(OpBra {
            target: self.labels[target as usize],
            cond: self.pred_reg.into(),
        });
        self.branch(else_block);
    }

    /// Write barrier register B@b_idx to @addr_reg + offset.
    fn store_barrier(&mut self, offset: i32, b_idx: u32) {
        let bar = RegRef::new(RegFile::Bar, b_idx, 1);
        self.b.push_op(OpBMov {
            dst: self.temp_reg.into(),
            src: bar.into(),
            clear: false,
        });
        self.store_le(offset, self.temp_reg.into(), MemType::B32);
    }

    fn store_sval(&mut self, offset: usize, sv: u8) {
        let off_i32 = i32::try_from(offset).unwrap();
        self.load_sval(self.temp_reg, sv);
        self.store_le(off_i32, self.temp_reg.into(), MemType::B32);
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

    fn load_imm_to(&mut self, dst: RegRef, value: u32) {
        self.b.push_op(OpMov {
            dst: dst.into(),
            src: Src::new_imm_u32(value),
            quad_lanes: 0xf,
        });
    }
    fn load_imm(&mut self, value: u32) {
        self.load_imm_to(self.temp_reg, value);
    }

    fn load_addr_imm64(&mut self, addr: u64) {
        self.load_imm_to(self.addr_reg_lo, addr as u32);
        self.load_imm_to(self.addr_reg_hi, (addr >> 32) as u32);
    }

    /// Load base address of nak_trap_data.
    fn load_addr_base(&mut self) {
        self.load_addr_imm64(self.trap_area_addr);
    }

    /// Load base address for register dump (nak_trap_warp_regs).
    fn load_addr_warp_regs(&mut self) {
        self.load_addr_imm64(
            self.trap_area_addr
                + std::mem::offset_of!(nak_trap_data, regs) as u64,
        );
    }

    /// Load address of current lane in nak_trap_warp_regs.lane[].
    fn load_addr_lane_regs(&mut self) {
        let lane_regs_addr: u64 = self.trap_area_addr
            + std::mem::offset_of!(nak_trap_data, regs) as u64
            + std::mem::offset_of!(nak_trap_warp_regs, lane) as u64;
        let lane = self.load_sval(self.addr_reg_lo, NAK_SV_LANE_ID);
        let lane_stride = std::mem::size_of::<nak_trap_lane_regs>();
        self.b.push_op(OpIMad {
            dst: self.addr_reg_lo.into(),
            srcs: [lane, Src::new_imm_u32(lane_stride as u32), Src::ZERO],
            signed: false,
        });
        self.iadd2_imm64_reg32(
            (self.addr_reg_lo, self.addr_reg_hi),
            self.addr_reg_lo,
            lane_regs_addr,
        );
    }

    /// Load address of current warp's nak_trap_warp_data:
    /// &nak_trap_data.warp + sm_id * sm_stride + warp_id * warp_stride
    /// Does not clobber @temp_reg which may contain timeout counter!
    fn load_addr_warp_data(&mut self) {
        let base_addr = self.trap_area_addr
            + std::mem::offset_of!(nak_trap_data, warp) as u64;
        let warp_stride = std::mem::size_of::<nak_trap_warp_data>() as u32;
        let sm_stride = warp_stride * max_warps_per_sm(self.sm, 1);

        let warp =
            self.load_sval_bitfield(self.addr_reg_hi, NAK_SV_VIRTID, 8, 6);
        self.b.push_op(OpIMad {
            dst: self.addr_reg_lo.into(),
            srcs: [warp, Src::new_imm_u32(warp_stride), Src::ZERO],
            signed: false,
        });
        let sm =
            self.load_sval_bitfield(self.addr_reg_hi, NAK_SV_VIRTID, 20, 8);
        self.b.push_op(OpIMad {
            dst: self.addr_reg_lo.into(),
            srcs: [sm, Src::new_imm_u32(sm_stride), self.addr_reg_lo.into()],
            signed: false,
        });
        self.iadd2_imm64_reg32(
            (self.addr_reg_lo, self.addr_reg_hi),
            self.addr_reg_lo,
            base_addr,
        );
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
        if reg == self.pred_reg {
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

    fn mov(&mut self, dst: RegRef, src: RegRef) {
        self.b.push_op(OpMov {
            dst: dst.into(),
            src: src.into(),
            quad_lanes: 0xf,
        });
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

    fn iadd2_imm64_reg32(
        &mut self,
        dsts: (RegRef, RegRef),
        src0: RegRef,
        src1: u64,
    ) {
        assert!(src0 != dsts.1);
        self.load_imm_to(dsts.1, src1 as u32);
        self.iadd2(dsts.0.into(), true, src0.into(), dsts.1.into(), false);
        self.load_imm_to(dsts.1, (src1 >> 32) as u32);
        self.iadd2(dsts.1.into(), false, Src::ZERO, dsts.1.into(), true);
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

    /// INPUT: @addr_reg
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

    /// INPUT: @addr_reg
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

    fn flush_caches(&mut self) {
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
}
