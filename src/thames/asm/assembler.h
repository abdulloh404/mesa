/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* The assembler for the C7x, TI's VLIW DSP core; the NPU this driver
 * targets is a C7x with a matrix multiply accelerator (MMA) attached, and
 * the driver hands the firmware a buffer of C7x code that it calls into.
 * This is the one header a user of the assembler includes.
 *
 * The unit of emission is the execute packet: the instructions that issue
 * in one cycle.  Each is a 32-bit word whose bit 0, the packet-continue
 * bit, says whether the next word issues with it, and a packet may open
 * with header words: CCEXT0/CCEXT1 carry predicates an instruction word
 * has no room for, CSTX0/CSTX1 extend a constant past its field.  The
 * EMIT macros below queue one instruction per call as a slot;
 * packet_flush() (packet_dispatch.c) encodes the whole packet when the
 * last slot's packet-continue bit is clear and appends the words to a
 * thames_kernel_buffer.
 *
 * Names follow TI's assembly syntax.  Functional units come in two
 * mirrored sides, 1 and 2: .L and .S (arithmetic and logic), .M
 * (multiply), .D (addressing, loads and stores), .C (control, streams and
 * the accelerator), .N and .P, with the B unit for branches; an X suffix
 * (.L1X, .M2X, ...) is the cross path, on which one operand comes from
 * the other side's register file.  The register files as the operands
 * name them: the scalar A, AL and AM files on side 1 and B, BL and BM on
 * side 2, the D address registers, the VB vector registers with their VBL
 * and VBM sub-files, the P predicate registers, the CUCR control
 * registers, and the SE and SA stream engine and stream address
 * generator tokens.  A vector register's low 64 bits are also its B
 * scalar of the same number.
 *
 * Every mnemonic has an asm_<MNEMONIC>() encoder of its own, hand-written
 * against what TI's assembler (asm7x), disassembler (dis7x) and C
 * compiler (cl7x) produce, the only public sources of the encodings; the
 * bit layouts they share are the XML under isa/, turned into
 * c7x_encoder.h at build time.  The tests under isa/tests hold the words
 * those tools produced for every form this assembler emits and check
 * each encoder against them.  What a field cannot carry, an encoder
 * refuses (THAMES_ENCODING_FAIL) rather than encodes.
 */

#ifndef C7X_ASSEMBLER_H
#define C7X_ASSEMBLER_H

#include "addab.h"
#include "addah.h"
#include "addaw.h"
#include "addd.h"
#include "addkpc.h"
#include "addw.h"
#include "andd.h"
#include "andw.h"
#include "asm_types.h"
#include "b.h"
#include "ba.h"
#include "bnl.h"
#include "call.h"
#include "calla.h"
#include "cmpeqd.h"
#include "cmpeqw.h"
#include "cmpged.h"
#include "cmpgeud.h"
#include "cmpgeuw.h"
#include "cmpgew.h"
#include "cmpgtd.h"
#include "cmpgtud.h"
#include "cmpgtuw.h"
#include "cmpgtw.h"
#include "divuw.h"
#include "divw.h"
#include "ext.h"
#include "extu.h"
#include "extuv.h"
#include "extv.h"
#include "hwaclose.h"
#include "hwalda.h"
#include "hwaldab.h"
#include "hwaldb.h"
#include "hwaldbc.h"
#include "hwaldc.h"
#include "hwaop.h"
#include "hwaopen.h"
#include "hwaopxfer.h"
#include "hwarcvs.h"
#include "hwaxfer.h"
#include "hwaxferb.h"
#include "hwaxferh.h"
#include "ilutinitb.h"
#include "ilutinith.h"
#include "ilutrdhwab.h"
#include "ilutrdhwah.h"
#include "ldb.h"
#include "ldd.h"
#include "ldh.h"
#include "ldub.h"
#include "lduw.h"
#include "ldw.h"
#include "maskb.h"
#include "maskh.h"
#include "moddw.h"
#include "moduw.h"
#include "modw.h"
#include "mpydd.h"
#include "mpyhw.h"
#include "mpysuhw.h"
#include "mpyww.h"
#include "mv.h"
#include "mv_p2.h"
#include "mvc.h"
#include "mvdly2.h"
#include "mvdly3.h"
#include "mvdly4.h"
#include "mvk32.h"
#include "mvk64.h"
#include "mvku32.h"
#include "nlcinitw.h"
#include "nop.h"
#include "ord.h"
#include "orw.h"
#include "packw.h"
#include "prot.h"
#include "protclr.h"
#include "ret.h"
#include "sabrk.h"
#include "saclose.h"
#include "saopen.h"
#include "sebrk.h"
#include "seclose.h"
#include "seopen.h"
#include "shld.h"
#include "shlw.h"
#include "shrd.h"
#include "shrud.h"
#include "shruw.h"
#include "shrw.h"
#include "sldd.h"
#include "sldub.h"
#include "slduw.h"
#include "stb.h"
#include "std.h"
#include "sth.h"
#include "stkd.h"
#include "stkw.h"
#include "stw.h"
#include "subab.h"
#include "subah.h"
#include "subd.h"
#include "subrd.h"
#include "subrw.h"
#include "subw.h"
#include "syscall.h"
#include "tick.h"
#include "unprot.h"
#include "vabsb.h"
#include "vaddsp.h"
#include "vaddw.h"
#include "vandw.h"
#include "vbunpkwu.h"
#include "vcmpltsp.h"
#include "vdupb.h"
#include "vduph.h"
#include "vdupw.h"
#include "vgetub.h"
#include "vgetuh.h"
#include "vgetuw.h"
#include "vhlmv.h"
#include "vintsp.h"
#include "vld16b.h"
#include "vld16h.h"
#include "vld2d.h"
#include "vld32b.h"
#include "vld4d.h"
#include "vld8w.h"
#include "vlddup16h.h"
#include "vlddup32b.h"
#include "vlddup4d.h"
#include "vlddup8w.h"
#include "vllmv.h"
#include "vlmbd1d.h"
#include "vmaxh.h"
#include "vmaxsp.h"
#include "vmaxuh.h"
#include "vmaxw.h"
#include "vminh.h"
#include "vminsp.h"
#include "vminuh.h"
#include "vminw.h"
#include "vmpydd.h"
#include "vmpysp.h"
#include "vmpyww.h"
#include "vmv.h"
#include "vmvk32.h"
#include "vorw.h"
#include "vpackl4.h"
#include "vpackp2.h"
#include "vpackw.h"
#include "vperm.h"
#include "vputb.h"
#include "vputd.h"
#include "vputh.h"
#include "vputw.h"
#include "vsel.h"
#include "vshlw.h"
#include "vshrm1b.h"
#include "vshrm2b.h"
#include "vshrm4b.h"
#include "vshrrd.h"
#include "vshrrw.h"
#include "vshruw.h"
#include "vshrw.h"
#include "vspackuhb.h"
#include "vspackwh.h"
#include "vsptrunc.h"
#include "vst16h.h"
#include "vst2d.h"
#include "vst32b.h"
#include "vst4d.h"
#include "vst8w.h"
#include "vstbsvpackl.h"
#include "vsthsvpackl.h"
#include "vstp16b.h"
#include "vstp16h.h"
#include "vstp32b.h"
#include "vstwsvpackb.h"
#include "vwunpkd.h"
#include "vxorw.h"
#include "xord.h"
#include "xorw.h"

#endif
