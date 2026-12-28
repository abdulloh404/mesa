/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

/* packet_dispatch.c — deferred instruction encoding.
 *
 * packet_flush() is called when the last instruction in a fetch packet
 * is stored (packet_continue == 0).  It:
 *   1. Dispatches every slot to the corresponding asm_*() encoder.
 *   2. Writes encoded words to the output buffer.
 *   3. Clears packet state.
 */

#include <assert.h>

#include "asm_types.h"
#include "c7x_encoder.h"
#include "vput_common.h"

/* ── forward declarations of all asm_* functions ─────────── */

thames_encoded asm_ADDAB(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_ADDAH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_ADDAW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_ADDD(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_ADDKPC(thames_unit, uint32_t, thames_reg, uint32_t);
thames_encoded asm_ADDW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_ANDD(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_ANDW_unit(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_B(thames_unit, int32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_BA(thames_unit, thames_reg, uint32_t);
thames_encoded asm_BNL(uint32_t, uint32_t);
thames_encoded asm_CALL(int32_t, uint32_t);
thames_encoded asm_CALLA(thames_unit, thames_reg, uint32_t);
thames_encoded asm_CMPEQW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGED(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGEW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGEUW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGEUD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_CMPEQD(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGTD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_CMPGTD_I(thames_unit, thames_reg, int32_t, thames_reg, uint32_t);
thames_encoded asm_CMPGTUD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_CMPGTUW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_CMPGTW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_DIVUW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_DIVW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_EXT(thames_unit, thames_reg, uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_EXTU(thames_unit, thames_reg, uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_EXTUV(thames_unit, thames_reg, uint32_t, uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_EXTV(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_EXTV_VB(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWACLOSE(thames_unit, uint32_t);
thames_encoded asm_HWALDA(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDAB(thames_unit, uint32_t);
thames_encoded asm_HWALDAB_SE0PP_VBL(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDAB_SE0PP_VBM(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDAB_SE0PP_VB(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDAB_VBL_SE1PP(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDAB_SE0_SE1PP(thames_unit, uint32_t);
thames_encoded asm_HWALDBC(thames_unit, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWALDBC_VBL_SE(thames_unit, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWALDBC_SE_VBL(thames_unit, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWALDBC_SE(thames_unit, uint32_t);
thames_encoded asm_HWALDB(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWALDC(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWAOP(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWAOPEN(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWAOPXFER(thames_unit, uint32_t);
thames_encoded asm_HWAOPXFER_A(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWAOPXFER_MASK(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWARCVS(thames_unit, thames_reg, uint32_t);
thames_encoded asm_HWAXFER(thames_unit, uint32_t, uint32_t);
thames_encoded asm_HWAXFERB(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_HWAXFERH(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_ILUTINITB(thames_reg, uint32_t);
thames_encoded asm_ILUTINITH(uint32_t);
thames_encoded asm_ILUTRDHWAB(thames_reg, uint32_t);
thames_encoded asm_ILUTRDHWAH(thames_reg, uint32_t);
thames_encoded asm_LDB(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDB_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_MASKB_S(thames_unit, thames_reg, uint32_t, uint32_t);
thames_encoded asm_MASKB_P(uint32_t, uint32_t, uint32_t);
thames_encoded asm_MASKB_PSA(uint32_t, uint32_t, uint32_t);
thames_encoded asm_MASKH_PSA(uint32_t, uint32_t, uint32_t);
thames_encoded asm_LDD(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDD_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDH(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDH_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUB(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUB_POST(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUB_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUH(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUW(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUW_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDUW_SA1(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_LDW(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_LDW_R(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, thames_pred, uint32_t);
thames_encoded asm_MODUW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MODDW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MODW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MPYDD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MPYWW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MPYHW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MPYSUHW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MV(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MV_P(thames_unit, thames_reg, thames_reg, thames_pred, uint32_t);
thames_encoded asm_MVC(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MVDLY2(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MVDLY3(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MVDLY4(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_MVK32(thames_unit, int64_t, thames_reg, uint32_t, thames_pred, uint32_t);
thames_encoded asm_MVK64(thames_unit, uint64_t, thames_reg, uint32_t);
thames_encoded asm_MVKU32(thames_unit, uint32_t, thames_reg, uint32_t);
thames_encoded asm_MVKU32_P(thames_unit, uint32_t, thames_reg, thames_pred, uint32_t);
thames_encoded asm_NOP(uint32_t, int);
thames_encoded asm_ORW_unit(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_TICK(uint32_t);
thames_encoded asm_PROT(uint32_t);
thames_encoded asm_PROTCLR(void);
thames_encoded asm_PACKW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_RET(thames_unit);
thames_encoded asm_SYSCALL(thames_unit, uint32_t, uint32_t);
thames_encoded asm_SABRK(uint32_t, uint32_t, uint32_t);
thames_encoded asm_SABRK_M2(uint32_t, uint32_t, uint32_t);
thames_encoded asm_SACLOSE(uint32_t, uint32_t);
thames_encoded asm_SEBRK(thames_unit, uint32_t, uint32_t, uint32_t);
thames_encoded asm_SECLOSE(uint32_t, uint32_t);
thames_encoded asm_SAOPEN(thames_reg, uint32_t, uint32_t);
thames_encoded asm_SAOPEN_VBM0(uint32_t, uint32_t);
thames_encoded asm_SEOPEN(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHLD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SHLD_I(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHLW(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHRD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SHRD_I(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHRUW(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHRUW_R(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SHRUD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SHRUD_I(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_SHRW(thames_unit, thames_reg, thames_src, thames_reg, uint32_t);
thames_encoded asm_SLDD(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_SLDUB(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_SLDUW(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_STB(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_STB_DR(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_STH(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_STH_DR(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_STD(thames_unit, thames_reg, thames_reg, uint64_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_STKD(thames_unit, uint32_t, thames_reg, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_STKW(thames_unit, uint32_t, thames_reg, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_STW(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_SUBAB(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SUBAH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SUBD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_SUBRW(thames_unit, thames_reg, int32_t, thames_reg, uint32_t);
thames_encoded asm_SUBRD(thames_unit, thames_reg, int32_t, thames_reg, uint32_t);
thames_encoded asm_SUBW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_UNPROT(uint32_t, uint32_t);
thames_encoded asm_VLMBD1D(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_NLCINITW(thames_unit, thames_reg, uint32_t, uint32_t, uint32_t);
thames_encoded asm_VABSB(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VABSH(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VADDSP(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VADDW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMAXSP(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMINSP(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VANDW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VDUPB(thames_unit, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VDUPH(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VDUPW(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VGETUB(uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VGETUH(uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VGETUW(uint32_t, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD32B(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD16B_PI(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD32B_PI(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD32B_SA(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD32B_SA1(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLD32B_SA2(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD16H(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLD16H_SA2_PI(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLD2D(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD4D(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD4D_SA1_PI(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLD8W(uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLD8W_OFF(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLDDUP32B(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLDDUP32B_D2(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLDDUP4D(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLDDUP4D_D2(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VMPYSP(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMPYWW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VBUNPKWU(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VWUNPKDL(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VWUNPKDH(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMPYDD(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRRD(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VSHRRW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRRW_I(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VSHLW_I(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VPACKW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSPACKWH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSPACKUHB(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VCMPLTSP(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSPTRUNC(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VINTSP(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLDDUP16H(thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VLDDUP8W(uint32_t, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMAXW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMINW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMAXUH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMINUH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMAXH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMINH(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMV(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VMV_P(thames_unit, thames_reg, thames_reg, thames_pred, uint32_t);
thames_encoded asm_VMVK32(thames_unit, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VORW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VXORW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VPERM(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VPERM4(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_VHPACKL(thames_unit, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_VPACKP2(thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VPACKL4(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VPUTB(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VPUTD(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VPUTH(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VPUTW(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VSHLW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHLW_SCALAR(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRUW(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRM1B(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRM2B(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRM4B(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRW(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_VSHRW_VEC(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSHRW_SCALAR(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSEL(thames_reg, thames_reg, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VST16H(thames_reg, uint32_t);
thames_encoded asm_VST16H_OFF(thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST2D(thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST32B(thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST32B_PI(thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST32B_SA(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VST4D(thames_unit, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST8W(thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VST8W_SA0PP(thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSTP32B(thames_unit, uint32_t, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VSTP16B(thames_unit, uint32_t, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VSTP16H(thames_unit, uint32_t, thames_reg, thames_reg, uint32_t, uint32_t);
thames_encoded asm_VSTBSVPACKL(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSTHSVPACKL(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VSTWSVPACKB(thames_unit, thames_reg, thames_reg, uint32_t);
thames_encoded asm_VLLMV(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_VHLMV(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
thames_encoded asm_XORD(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_ORD(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_XORW(thames_unit, thames_reg, uint32_t, thames_reg, uint32_t);
thames_encoded asm_XORW_REG(thames_unit, thames_reg, thames_reg, thames_reg, uint32_t);

/* ── helpers ─────────────────────────────────────────────── */

#define REG(n) ((thames_reg){(uint32_t)p[n], (uint32_t)p[(n) + 1]})
#undef PRED /* shadow the user-facing PRED(reg) from asm_types.h */
#define PRED(n) ((thames_pred){(uint32_t)p[n], (uint32_t)p[(n) + 1], (uint32_t)p[(n) + 2]})
#define SRC(n)  (p[n] ? THAMES_SRC_IMM(p[(n) + 1]) : (thames_src){0, 0, {(uint32_t)p[(n) + 2], (uint32_t)p[(n) + 3]}})
#define U32(n)  ((uint32_t)p[n])
#define S32(n)  ((int32_t)p[n])
#define U64(n)  ((uint64_t)p[n])
#define S64(n)  ((int64_t)p[n])
#define UNIT(n) ((thames_unit)p[n])
#define PC      (slot->packet_continue)

/* Convert (bank, num) → flat VB index for VDUPB. */
static inline uint32_t
_vb_flat(uint32_t bank, uint32_t num)
{
   if (bank == BANK_VBM)
      return 32u + num;
   if (bank == BANK_VBL)
      return 48u + num;
   return num; /* BANK_VB */
}

/* Wrap an encoder result with CCEXT predication. */
static inline thames_encoded
_with_ccext(thames_encoded r, thames_pred pr)
{
   r.ccext_pred = thames_ccext_nibble(pr);
   return r;
}

/* ── dispatch: encode one slot ───────────────────────────── */

static thames_encoded
packet_dispatch(struct insn_slot *slot)
{
   int64_t *p = slot->params;
   thames_encoded r;

   switch (slot->insn) {

   case THAMES_INSN_ADDAB:
      r = asm_ADDAB(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_ADDAB_P:
      r = _with_ccext(asm_ADDAB(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_ADDAH:
      r = asm_ADDAH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_ADDAW:
      r = asm_ADDAW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_ADDD:
      r = asm_ADDD(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_ADDD_P:
      r = _with_ccext(asm_ADDD(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_ADDKPC:
      r = asm_ADDKPC(UNIT(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_ADDKPC_P:
      r = _with_ccext(asm_ADDKPC(UNIT(0), U32(1), REG(2), PC), PRED(4));
      break;

   case THAMES_INSN_ADDW:
      r = asm_ADDW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_ADDW_P:
      r = _with_ccext(asm_ADDW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_ANDD:
      r = asm_ANDD(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_ANDW:
      r = asm_ANDW_unit(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_ANDW_P:
      r = _with_ccext(asm_ANDW_unit(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_B:
      r = asm_B(UNIT(0), S32(1), U32(2), PRED(3), PC);
      break;

   case THAMES_INSN_BA:
      r = asm_BA(UNIT(0), REG(1), PC);
      break;

   case THAMES_INSN_BNL:
      r = asm_BNL(U32(0), PC);
      break;

   case THAMES_INSN_CALL:
      r = asm_CALL(S32(0), PC);
      break;

   case THAMES_INSN_CALLA:
      r = asm_CALLA(UNIT(0), REG(1), PC);
      break;

   case THAMES_INSN_CMPEQD:
      r = asm_CMPEQD(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPEQW:
      r = asm_CMPEQW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPEQW_P:
      r = _with_ccext(asm_CMPEQW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_CMPGED:
      r = asm_CMPGED(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPGED_P:
      r = _with_ccext(asm_CMPGED(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_CMPGEUD:
      r = asm_CMPGEUD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_CMPGEW:
      r = asm_CMPGEW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPGEW_P:
      r = _with_ccext(asm_CMPGEW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_CMPGEUW:
      r = asm_CMPGEUW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPGEUW_P:
      r = _with_ccext(asm_CMPGEUW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_CMPGTD:
      r = asm_CMPGTD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_CMPGTD_I:
      r = asm_CMPGTD_I(UNIT(0), REG(1), S32(3), REG(4), PC);
      break;

   case THAMES_INSN_CMPGTD_P:
      r = _with_ccext(asm_CMPGTD(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_CMPGTUD:
      r = asm_CMPGTUD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_CMPGTUW:
      r = asm_CMPGTUW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPGTUW_P:
      r = _with_ccext(asm_CMPGTUW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_CMPGTW:
      r = asm_CMPGTW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_CMPGTW_P:
      r = _with_ccext(asm_CMPGTW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_DIVUW:
      r = asm_DIVUW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_DIVW:
      r = asm_DIVW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_DIVW_P:
      r = _with_ccext(asm_DIVW(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_EXT:
      r = asm_EXT(UNIT(0), REG(1), U32(3), U32(4), REG(5), PC);
      break;

   case THAMES_INSN_EXTU:
      r = asm_EXTU(UNIT(0), REG(1), U32(3), U32(4), REG(5), PC);
      break;

   case THAMES_INSN_EXT_P:
      r = _with_ccext(asm_EXT(UNIT(0), REG(1), U32(3), U32(4), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_EXTUV:
      r = asm_EXTUV(UNIT(0), REG(1), U32(3), U32(4), U32(5), REG(6), PC);
      break;

   case THAMES_INSN_EXTV:
      r = asm_EXTV(UNIT(0), U32(1), U32(2), U32(3), U32(4), U32(5), PC);
      break;

   case THAMES_INSN_EXTV_VB:
      r = asm_EXTV_VB(UNIT(0), U32(1), U32(2), U32(3), U32(4), U32(5), U32(6), PC);
      break;

   case THAMES_INSN_HWACLOSE:
      r = asm_HWACLOSE(UNIT(0), PC);
      break;

   case THAMES_INSN_HWALDA:
      r = asm_HWALDA(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDA_P:
      r = _with_ccext(asm_HWALDA(UNIT(0), U32(1), PC), PRED(2));
      break;

   case THAMES_INSN_HWALDAB:
      r = asm_HWALDAB(UNIT(0), PC);
      break;

   case THAMES_INSN_HWALDAB_SE0PP_VBL:
      r = asm_HWALDAB_SE0PP_VBL(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDAB_SE0PP_VBM:
      r = asm_HWALDAB_SE0PP_VBM(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDAB_SE0PP_VB:
      r = asm_HWALDAB_SE0PP_VB(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDAB_VBL_SE1PP:
      r = asm_HWALDAB_VBL_SE1PP(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDAB_SE0_SE1PP:
      r = asm_HWALDAB_SE0_SE1PP(UNIT(0), PC);
      break;

   case THAMES_INSN_HWALDBC:
      r = asm_HWALDBC(UNIT(0), U32(1), U32(2), PC);
      break;

   case THAMES_INSN_HWALDBC_VBL_SE:
      r = asm_HWALDBC_VBL_SE(UNIT(0), U32(1), U32(2), PC);
      break;

   case THAMES_INSN_HWALDBC_SE_VBL:
      r = asm_HWALDBC_SE_VBL(UNIT(0), U32(1), U32(2), PC);
      break;

   case THAMES_INSN_HWALDBC_SE:
      r = asm_HWALDBC_SE(UNIT(0), PC);
      break;

   case THAMES_INSN_HWALDB:
      r = asm_HWALDB(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWALDB_P:
      r = _with_ccext(asm_HWALDB(UNIT(0), U32(1), PC), PRED(2));
      break;

   case THAMES_INSN_HWALDC:
      r = asm_HWALDC(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWAOP:
      r = asm_HWAOP(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWAOP_P:
      r = _with_ccext(asm_HWAOP(UNIT(0), U32(1), PC), PRED(2));
      break;

   case THAMES_INSN_HWAOPEN:
      r = asm_HWAOPEN(UNIT(0), REG(1), REG(3), U32(5), PC, 0);
      break;

   case THAMES_INSN_HWAOPEN_P:
      r = _with_ccext(asm_HWAOPEN(UNIT(0), REG(1), REG(3), U32(5), PC, 1), (thames_pred){BANK_A, U32(6), U32(7)});
      break;

   case THAMES_INSN_HWAOPXFER:
      r = asm_HWAOPXFER(UNIT(0), PC);
      break;
   case THAMES_INSN_HWAOPXFER_A:
      r = asm_HWAOPXFER_A(UNIT(0), U32(1), PC);
      break;
   case THAMES_INSN_HWAOPXFER_MASK:
      r = asm_HWAOPXFER_MASK(UNIT(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_HWAOPXFER_MASK_P:
      r = _with_ccext(asm_HWAOPXFER_MASK(UNIT(0), U32(1), U32(2), U32(3), PC), PRED(4));
      break;

   case THAMES_INSN_HWARCVS:
      r = asm_HWARCVS(UNIT(0), REG(1), PC);
      break;

   case THAMES_INSN_HWARCVS_P:
      r = _with_ccext(asm_HWARCVS(UNIT(0), REG(1), PC), PRED(3));
      break;

   case THAMES_INSN_HWAXFER:
      r = asm_HWAXFER(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_HWAXFERB:
      r = asm_HWAXFERB(UNIT(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_HWAXFERH:
      r = asm_HWAXFERH(UNIT(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_ILUTINITB:
      r = asm_ILUTINITB(REG(0), PC);
      break;

   case THAMES_INSN_ILUTINITB_P:
      r = _with_ccext(asm_ILUTINITB(REG(0), PC), PRED(2));
      break;

   case THAMES_INSN_ILUTINITH:
      r = asm_ILUTINITH(PC);
      break;

   case THAMES_INSN_ILUTRDHWAB:
      r = asm_ILUTRDHWAB(REG(0), PC);
      break;

   case THAMES_INSN_ILUTRDHWAB_P:
      r = _with_ccext(asm_ILUTRDHWAB(REG(0), PC), PRED(2));
      break;

   case THAMES_INSN_ILUTRDHWAH:
      r = asm_ILUTRDHWAH(REG(0), PC);
      break;

   case THAMES_INSN_LDB:
      r = asm_LDB(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDB_R:
      r = asm_LDB_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_MASKB_S:
      r = asm_MASKB_S(UNIT(0), REG(1), U32(3), PC);
      break;

   case THAMES_INSN_MASKB_IMM:
      r = asm_MASKB_P(U32(0), U32(1), PC);
      break;

   case THAMES_INSN_MASKB_PSA:
      r = asm_MASKB_PSA(U32(0), U32(1), PC);
      break;

   case THAMES_INSN_MASKH_PSA:
      r = asm_MASKH_PSA(U32(0), U32(1), PC);
      break;

   case THAMES_INSN_LDD:
      r = asm_LDD(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDD_R:
      r = asm_LDD_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDH:
      r = asm_LDH(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDH_R:
      r = asm_LDH_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUB:
      r = asm_LDUB(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUB_POST:
      r = asm_LDUB_POST(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUB_R:
      r = asm_LDUB_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUH:
      r = asm_LDUH(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUW:
      r = asm_LDUW(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUW_R:
      r = asm_LDUW_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDUW_SA1:
      r = asm_LDUW_SA1(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_LDW:
      r = asm_LDW(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_LDW_R:
      r = asm_LDW_R(UNIT(0), REG(1), REG(3), U32(5), U32(6), PRED(7), PC);
      break;

   case THAMES_INSN_MODUW:
      r = asm_MODUW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MODDW:
      r = asm_MODDW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MODW:
      r = asm_MODW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MPYDD:
      r = asm_MPYDD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MPYHW:
      r = asm_MPYHW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MPYSUHW:
      r = asm_MPYSUHW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MPYWW:
      r = asm_MPYWW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_MPYWW_P:
      r = _with_ccext(asm_MPYWW(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_MV:
      r = asm_MV(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_MV_P: {
      thames_pred pr = PRED(5);
      if (UNIT(0) == THAMES_UNIT_P2) {
         r = _with_ccext(asm_MV(UNIT(0), REG(1), REG(3), PC), pr);
      } else {
         r = asm_MV_P(UNIT(0), REG(1), REG(3), pr, PC);
      }
      break;
   }

   case THAMES_INSN_MVC:
      r = asm_MVC(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_MVC_P:
      r = _with_ccext(asm_MVC(UNIT(0), REG(1), REG(3), PC), PRED(5));
      break;

   case THAMES_INSN_MVDLY2:
      r = asm_MVDLY2(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_MVDLY3:
      r = asm_MVDLY3(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_MVDLY4:
      r = asm_MVDLY4(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_MVK32:
      r = asm_MVK32(UNIT(0), S64(1), REG(2), U32(4), PRED(5), PC);
      break;

   case THAMES_INSN_MVK64:
      r = asm_MVK64(UNIT(0), U64(1), REG(2), PC);
      break;

   case THAMES_INSN_MVK64_P:
      r = _with_ccext(asm_MVK64(UNIT(0), U64(1), REG(2), PC), (thames_pred){BANK_A, U32(4), U32(5)});
      break;

   case THAMES_INSN_MVKU32:
      r = asm_MVKU32(UNIT(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_MVKU32_P:
      r = _with_ccext(asm_MVKU32(UNIT(0), U32(1), REG(2), PC), PRED(4));
      break;

   case THAMES_INSN_NOP:
      r = asm_NOP(U32(0), PC);
      break;

   case THAMES_INSN_TICK:
      r = asm_TICK(PC);
      break;

   case THAMES_INSN_NLCINITW:
      r = asm_NLCINITW(UNIT(0), REG(1), U32(3), U32(4), PC);
      break;

   case THAMES_INSN_ORW:
      r = asm_ORW_unit(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_ORW_P:
      r = _with_ccext(asm_ORW_unit(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_PROT:
      r = asm_PROT(PC);
      break;

   case THAMES_INSN_PROTCLR:
      r = asm_PROTCLR();
      break;

   case THAMES_INSN_PACKW:
      r = asm_PACKW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_RET:
      r = asm_RET(UNIT(0));
      break;

   case THAMES_INSN_SYSCALL:
      r = asm_SYSCALL(UNIT(0), U32(1), PC);
      break;

   case THAMES_INSN_SABRK:
      r = asm_SABRK(U32(0), U32(1), PC);
      break;

   case THAMES_INSN_SABRK_M2:
      r = asm_SABRK_M2(U32(0), U32(1), PC);
      break;

   case THAMES_INSN_SEBRK:
      r = asm_SEBRK(UNIT(0), U32(1), U32(2), PC);
      break;

   case THAMES_INSN_SEBRK_P:
      /* The p-bit is packet_continue; the predicate rides the CCEXT word. */
      r = _with_ccext(asm_SEBRK(UNIT(0), U32(1), U32(2), PC), PRED(3));
      break;

   case THAMES_INSN_SACLOSE:
      r = asm_SACLOSE(U32(0), PC);
      break;

   case THAMES_INSN_SECLOSE:
      r = asm_SECLOSE(U32(0), PC);
      break;

   case THAMES_INSN_SAOPEN:
      r = asm_SAOPEN(REG(0), U32(2), PC);
      break;

   case THAMES_INSN_SAOPEN_P:
      r = _with_ccext(asm_SAOPEN(REG(1), U32(3), PC), (thames_pred){BANK_A, U32(4), U32(5)});
      break;

   case THAMES_INSN_SAOPEN_VBM0:
      r = asm_SAOPEN_VBM0(U32(0), PC);
      break;

   case THAMES_INSN_SEOPEN:
      /* Unpredicated: bit0 = packet_continue (p-bit). */
      r = asm_SEOPEN(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SEOPEN_P: {
      thames_pred pr = PRED(6);
      /* The p-bit is packet_continue; the predicate rides the CCEXT word. */
      r = _with_ccext(asm_SEOPEN(UNIT(0), REG(1), U32(3), REG(4), PC), pr);
      break;
   }

   case THAMES_INSN_SHLD:
      r = asm_SHLD(UNIT(0), REG(1), REG(5), REG(7), PC);
      break;

   case THAMES_INSN_SHLD_I:
      r = asm_SHLD_I(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SHLD_I_P:
      r = _with_ccext(asm_SHLD_I(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SHLW:
      r = asm_SHLW(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SHLW_P:
      r = _with_ccext(asm_SHLW(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SHRD:
      r = asm_SHRD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SHRD_I:
      r = asm_SHRD_I(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SHRD_P:
      r = _with_ccext(asm_SHRD(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_SHRUW:
      r = asm_SHRUW(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SHRUW_R:
      r = asm_SHRUW_R(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SHRUW_P:
      r = _with_ccext(asm_SHRUW(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SHRUD:
      r = asm_SHRUD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SHRUD_P:
      r = _with_ccext(asm_SHRUD(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_SHRUD_I:
      r = asm_SHRUD_I(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_SHRUD_I_P:
      r = _with_ccext(asm_SHRUD_I(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SHRW:
      r = asm_SHRW(UNIT(0), REG(1), SRC(3), REG(7), PC);
      break;

   case THAMES_INSN_SHRW_P:
      r = _with_ccext(asm_SHRW(UNIT(0), REG(1), SRC(3), REG(7), PC), PRED(9));
      break;

   case THAMES_INSN_SLDD:
      r = asm_SLDD(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_SLDUB:
      r = asm_SLDUB(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_SLDUW:
      r = asm_SLDUW(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_STB:
      r = asm_STB(UNIT(0), REG(1), REG(3), U32(5), U32(6), U32(7), U32(8), U32(9), PC);
      break;

   case THAMES_INSN_STB_DR:
      /* p[0]=unit, p[1:2]=src, p[3:4]=base, p[5]=D_reg_num */
      r = asm_STB_DR(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_STD:
      r = asm_STD(UNIT(0), REG(1), REG(3), U64(5), U32(6), U32(7), U32(8), U32(9), PC);
      break;

   case THAMES_INSN_STH:
      r = asm_STH(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_STH_DR:
      /* p[0]=unit, p[1:2]=src, p[3:4]=base, p[5]=D_reg_num */
      r = asm_STH_DR(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_STKD:
      r = asm_STKD(UNIT(0), U32(1), REG(2), U32(4), U32(5), U32(6), U32(7), PC);
      break;

   case THAMES_INSN_STKW:
      r = asm_STKW(UNIT(0), U32(1), REG(2), U32(4), U32(5), U32(6), U32(7), PC);
      break;

   case THAMES_INSN_STW:
      r = asm_STW(UNIT(0), REG(1), REG(3), U32(5), U32(6), U32(7), U32(8), PC);
      break;

   case THAMES_INSN_SUBAB:
      r = asm_SUBAB(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SUBAB_P:
      r = _with_ccext(asm_SUBAB(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_SUBAH:
      r = asm_SUBAH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SUBAH_P:
      r = _with_ccext(asm_SUBAH(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_SUBD:
      r = asm_SUBD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SUBD_P:
      r = _with_ccext(asm_SUBD(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_SUBRW:
      r = asm_SUBRW(UNIT(0), REG(1), S32(3), REG(4), PC);
      break;

   case THAMES_INSN_SUBRW_P:
      r = _with_ccext(asm_SUBRW(UNIT(0), REG(1), S32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SUBRD:
      r = asm_SUBRD(UNIT(0), REG(1), S32(3), REG(4), PC);
      break;

   case THAMES_INSN_SUBRD_P:
      r = _with_ccext(asm_SUBRD(UNIT(0), REG(1), S32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_SUBW:
      r = asm_SUBW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_SUBW_P:
      r = _with_ccext(asm_SUBW(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_UNPROT:
      r = asm_UNPROT(U32(0), PC);
      break;

   case THAMES_INSN_VABSB:
      r = asm_VABSB(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VABSB_P:
      r = _with_ccext(asm_VABSB(UNIT(0), REG(1), REG(3), PC), (thames_pred){BANK_A, U32(5), U32(6)});
      break;

   case THAMES_INSN_VABSH:
      r = asm_VABSH(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VABSH_P:
      r = _with_ccext(asm_VABSH(UNIT(0), REG(1), REG(3), PC), (thames_pred){BANK_A, U32(5), U32(6)});
      break;

   case THAMES_INSN_VADDSP:
      r = asm_VADDSP(REG(0), REG(2), REG(4), PC);
      break;

   case THAMES_INSN_VADDW:
      r = asm_VADDW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMAXSP:
      r = asm_VMAXSP(REG(0), REG(2), REG(4), PC);
      break;

   case THAMES_INSN_VMINSP:
      r = asm_VMINSP(REG(0), REG(2), REG(4), PC);
      break;

   case THAMES_INSN_VMPYSP:
      /* p[0:1]=src1, p[2:3]=src2, p[4:5]=dst */
      r = asm_VMPYSP(REG(0), REG(2), REG(4), PC);
      break;

   case THAMES_INSN_VMPYWW:
      r = asm_VMPYWW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VBUNPKWU:
      r = asm_VBUNPKWU(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VWUNPKDL:
      r = asm_VWUNPKDL(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VWUNPKDH:
      r = asm_VWUNPKDH(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VMPYDD:
      r = asm_VMPYDD(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRRD:
      /* p[1:2]=src, p[3]=imm, p[4:5]=dst */
      r = asm_VSHRRD(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VSHRRW:
      r = asm_VSHRRW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRRW_I:
      /* p[1:2]=src, p[3]=imm, p[4:5]=dst */
      r = asm_VSHRRW_I(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VSHLW_I:
      r = asm_VSHLW_I(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VPACKW:
      r = asm_VPACKW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSPACKWH:
      r = asm_VSPACKWH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSPACKUHB:
      r = asm_VSPACKUHB(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VCMPLTSP:
      /* p[0:1]=src1(VB), p[2:3]=src2(VBL), p[4:5]=dst(PRED) */
      r = asm_VCMPLTSP(REG(0), REG(2), REG(4), PC);
      break;

   case THAMES_INSN_VSPTRUNC:
      /* p[0:1]=src(VBL), p[2:3]=dst(VBL) */
      r = asm_VSPTRUNC(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VINTSP:
      /* p[0:1]=src(VBL/SE), p[2:3]=dst */
      r = asm_VINTSP(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VANDW:
      r = asm_VANDW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VDUPB:
      r = asm_VDUPB(UNIT(0), REG(1), _vb_flat(U32(3), U32(4)), PC);
      break;

   case THAMES_INSN_VDUPH:
      r = asm_VDUPH(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VDUPW:
      r = asm_VDUPW(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VGETUB:
      r = asm_VGETUB(U32(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_VGETUH:
      r = asm_VGETUH(U32(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_VGETUB_P:
      r = _with_ccext(asm_VGETUB(U32(1), U32(2), REG(3), PC), PRED(5));
      break;

   case THAMES_INSN_VGETUW:
      r = asm_VGETUW(U32(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_VLMBD1D:
      r = asm_VLMBD1D(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VHLMV:
      r = asm_VHLMV(U32(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_VLLMV:
      r = asm_VLLMV(U32(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_VLD32B:
      r = asm_VLD32B(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD32B_P:
      r = _with_ccext(asm_VLD32B(REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VLD16B_PI:
      r = asm_VLD16B_PI(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD32B_PI:
      r = asm_VLD32B_PI(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD32B_SA:
      r = asm_VLD32B_SA(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD32B_SA1:
      r = asm_VLD32B_SA1(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VLD32B_SA2:
      r = asm_VLD32B_SA2(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD16H:
      r = asm_VLD16H(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VLD16H_SA2PI:
      r = asm_VLD16H_SA2_PI(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VLD32B_SA_P:
      r = _with_ccext(asm_VLD32B_SA(REG(1), U32(3), REG(4), PC), (thames_pred){BANK_A, U32(6), U32(7)});
      break;

   case THAMES_INSN_VLD32B_SA2_P:
      r = _with_ccext(asm_VLD32B_SA2(REG(1), U32(3), REG(4), PC), (thames_pred){BANK_A, U32(6), U32(7)});
      break;

   case THAMES_INSN_VLD2D:
      r = asm_VLD2D(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD4D:
      r = asm_VLD4D(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLD4D_SA1PI:
      r = asm_VLD4D_SA1_PI(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VLD4D_P:
      r = _with_ccext(asm_VLD4D(REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VLD8W:
      r = asm_VLD8W(U32(0), REG(1), PC);
      break;

   case THAMES_INSN_VLD8W_OFF: {
      thames_reg base_reg = {.bank = U32(0), .num = U32(1)};
      thames_reg dst_reg = {.bank = U32(3), .num = U32(4)};
      r = asm_VLD8W_OFF(base_reg, U32(2), dst_reg, PC);
      break;
   }

   case THAMES_INSN_VLD8W_P:
      r = _with_ccext(asm_VLD8W(U32(1), REG(2), PC), (thames_pred){BANK_A, U32(4), U32(5)});
      break;

   case THAMES_INSN_VLDDUP32B:
      r = asm_VLDDUP32B(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP32B_D2:
      r = asm_VLDDUP32B_D2(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP4D:
      r = asm_VLDDUP4D(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP4D_D2:
      r = asm_VLDDUP4D_D2(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP16H:
      r = asm_VLDDUP16H(REG(0), U32(2), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP8W:
      r = asm_VLDDUP8W(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VLDDUP32B_P:
      r = _with_ccext(asm_VLDDUP32B(REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VMAXW:
      r = asm_VMAXW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMINW:
      r = asm_VMINW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMAXUH:
      r = asm_VMAXUH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMINUH:
      r = asm_VMINUH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMAXH:
      r = asm_VMAXH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMINH:
      r = asm_VMINH(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VMV:
      r = asm_VMV(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VMV_P:
      r = asm_VMV_P(UNIT(0), REG(1), REG(3), PRED(5), PC);
      break;

   case THAMES_INSN_VMVK32:
      r = asm_VMVK32(UNIT(0), U32(1), REG(2), PC);
      break;

   case THAMES_INSN_VORW:
      r = asm_VORW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VORW_P:
      r = _with_ccext(asm_VORW(UNIT(0), REG(1), REG(3), REG(5), PC), (thames_pred){BANK_A, U32(7), U32(8)});
      break;

   case THAMES_INSN_VXORW:
      r = asm_VXORW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VXORW_P:
      r = _with_ccext(asm_VXORW(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_VPACKP2:
      /* slots: 0=unit(unused), 1/2=src1 bank/num, 3/4=src2 bank/num, 5/6=dst bank/num */
      r = asm_VPACKP2(REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VPERM:
      r = asm_VPERM(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VPERM4:
      /* slots: 0=unit, 1=src1_num, 2=src2_num, 3=dst_flat, 4=opcode,
       * 5=src2_is_vbm */
      r = asm_VPERM4(UNIT(0), U32(1), U32(2), U32(3), U32(4), U32(5), PC);
      break;

   case THAMES_INSN_VHPACKL:
      /* slots: 0=unit, 1=vbmx_num, 2=vbmy_num, 3=vbl_flat */
      r = asm_VHPACKL(UNIT(0), U32(1), U32(2), U32(3), PC);
      break;

   case THAMES_INSN_VPUTB:
      r = asm_VPUTB(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VPACKL4:
      /* src1=REG(1), src2=REG(3), dst=REG(5) */
      r = asm_VPACKL4(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VPUTB_P:
      r = _with_ccext(asm_VPUTB(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VPUTD:
      r = asm_VPUTD(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VPUTD_P:
      r = _with_ccext(asm_VPUTD(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VPUTH:
      r = asm_VPUTH(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VPUTH_P:
      r = _with_ccext(asm_VPUTH(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VPUTW:
      r = asm_VPUTW(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VPUTW_P:
      r = _with_ccext(asm_VPUTW(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_VSHLW:
      r = asm_VSHLW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHLW_P:
      r = _with_ccext(asm_VSHLW(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_VSHLW_SCALAR:
      r = asm_VSHLW_SCALAR(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRUW:
      r = asm_VSHRUW(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRM1B:
      r = asm_VSHRM1B(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRM1B_P:
      r = _with_ccext(asm_VSHRM1B(UNIT(0), REG(1), REG(3), REG(5), PC), PRED(7));
      break;

   case THAMES_INSN_VSHRM2B:
      r = asm_VSHRM2B(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRM4B:
      r = asm_VSHRM4B(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRW:
      r = asm_VSHRW(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_VSHRW_VEC:
      r = asm_VSHRW_VEC(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSHRW_SCALAR:
      r = asm_VSHRW_SCALAR(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_VSEL:
      /* pred=REG(0), src1=REG(2), src2=REG(4), dst=REG(6) */
      r = asm_VSEL(REG(0), REG(2), REG(4), REG(6), PC);
      break;

   case THAMES_INSN_VST16H:
      r = asm_VST16H(REG(0), PC);
      break;

   case THAMES_INSN_VST16H_OFF:
      r = asm_VST16H_OFF(REG(0), REG(2), U32(4), PC);
      break;

   case THAMES_INSN_VST2D: {
      thames_reg src_reg = {.bank = U32(0), .num = U32(1)};
      thames_reg base_reg = {.bank = U32(2), .num = U32(3)};
      r = asm_VST2D(src_reg, base_reg, U32(4), PC);
      break;
   }

   case THAMES_INSN_VST2D_P: {
      thames_reg src_reg = {.bank = U32(0), .num = U32(1)};
      thames_reg base_reg = {.bank = U32(2), .num = U32(3)};
      r = _with_ccext(asm_VST2D(src_reg, base_reg, U32(4), PC), PRED(5));
      break;
   }

   case THAMES_INSN_VST32B:
      r = asm_VST32B(REG(0), REG(2), U32(4), PC);
      break;

   case THAMES_INSN_VST32B_PI:
      r = asm_VST32B_PI(REG(0), REG(2), U32(4), PC);
      break;

   case THAMES_INSN_VST32B_SA:
      r = asm_VST32B_SA(REG(0), REG(2), PC);
      break;

   case THAMES_INSN_VST32B_SA_P:
      r = _with_ccext(asm_VST32B_SA(REG(0), REG(2), PC), PRED(4));
      break;

   case THAMES_INSN_VST4D:
      r = asm_VST4D(UNIT(0), REG(1), REG(3), U32(5), PC);
      break;

   case THAMES_INSN_VST4D_P:
      r = _with_ccext(asm_VST4D(UNIT(0), REG(1), REG(3), U32(5), PC), PRED(6));
      break;

   case THAMES_INSN_VST8W: {
      thames_reg src_reg = {.bank = U32(0), .num = U32(1)};
      thames_reg base_reg = {.bank = U32(2), .num = U32(3)};
      r = asm_VST8W(src_reg, base_reg, U32(4), PC);
      break;
   }

   case THAMES_INSN_VST8W_SA0PP: {
      thames_reg src_reg = {.bank = U32(0), .num = U32(1)};
      thames_reg base_reg = {.bank = U32(2), .num = U32(3)};
      r = asm_VST8W_SA0PP(src_reg, base_reg, PC);
      break;
   }

   case THAMES_INSN_VSTBSVPACKL:
      r = asm_VSTBSVPACKL(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VSTHSVPACKL:
      r = asm_VSTHSVPACKL(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VSTWSVPACKB:
      r = asm_VSTWSVPACKB(UNIT(0), REG(1), REG(3), PC);
      break;

   case THAMES_INSN_VSTP32B:
      r = asm_VSTP32B(UNIT(0), U32(1), REG(2), REG(4), U32(6), PC);
      break;

   case THAMES_INSN_VSTP32B_P:
      r = _with_ccext(asm_VSTP32B(UNIT(0), U32(1), REG(2), REG(4), U32(6), PC), PRED(7));
      break;

   case THAMES_INSN_VSTP16B:
      r = asm_VSTP16B(UNIT(0), U32(1), REG(2), REG(4), U32(6), PC);
      break;

   case THAMES_INSN_VSTP16H:
      r = asm_VSTP16H(UNIT(0), U32(1), REG(2), REG(4), U32(6), PC);
      break;

   case THAMES_INSN_XORD:
      r = asm_XORD(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_XORD_P:
      r = _with_ccext(asm_XORD(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_ORD:
      r = asm_ORD(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_ORD_P:
      r = _with_ccext(asm_ORD(UNIT(0), REG(1), U32(3), REG(4), PC), PRED(6));
      break;

   case THAMES_INSN_XORW:
      r = asm_XORW(UNIT(0), REG(1), U32(3), REG(4), PC);
      break;

   case THAMES_INSN_XORW_REG:
      r = asm_XORW_REG(UNIT(0), REG(1), REG(3), REG(5), PC);
      break;

   case THAMES_INSN_XORW_P:
      if (U32(3)) {
         r = _with_ccext(asm_XORW(UNIT(0), REG(1), U32(4), REG(7), PC), PRED(9));
      } else {
         r = _with_ccext(asm_XORW_REG(UNIT(0), REG(1), REG(5), REG(7), PC), PRED(9));
      }
      break;

   default:
      r = THAMES_ENCODING_FAIL();
      break;
   }

   /* Generic: encoder may have set ccext_pred (dual-mode mnemonics) */
   if (r.ccext_pred)
      slot->ccext_pred = r.ccext_pred;

   return r;
}

#undef REG
#undef PRED
#undef SRC
#undef U32
#undef S32
#undef U64
#undef S64
#undef UNIT
#undef PC

/* Which functional unit a slot claims, for the collision check in
 * packet_flush() below.  Most encoders take an explicit thames_unit in
 * params[0] (the UNIT(0) macro above), and that is the default here too.
 * The exceptions:
 *   - vector loads/stores whose opcode fixes the unit outright (TI's split
 *     is D1 for every load, D2 for every store) rather than taking one as
 *     an argument;
 *   - VSTP32B/VSTP16B/VSTP16H and the three VST*SVPACK* store-pack forms,
 *     whose asm_*() encoders accept a thames_unit parameter but discard it
 *     (`(void)unit`) and always encode .D2 -- so trusting params[0] for
 *     these would check what the caller wrote, not what the hardware does;
 *   - a handful of control/streaming-address and table-lookup ops fixed to
 *     one specific unit by their own encoding, found by reading each one;
 *   - ops with no functional-unit slot to contend for (NOP, TICK, PROT*,
 *     SAOPEN/SACLOSE/SECLOSE, BNL, CALL, ...), or whose unit is chosen from
 *     a register bank the slot does not carry uniformly (VPACKP2, VGETUB,
 *     VGETUW) -- left unchecked.
 */
static int
thames_slot_unit(const struct insn_slot *slot, thames_unit *unit)
{
   switch (slot->insn) {
   case THAMES_INSN_VLD32B:
   case THAMES_INSN_VLD32B_P:
   case THAMES_INSN_VLD16B_PI:
   case THAMES_INSN_VLD32B_PI:
   case THAMES_INSN_VLD32B_SA:
   case THAMES_INSN_VLD32B_SA1:
   case THAMES_INSN_VLD32B_SA2:
   case THAMES_INSN_VLD32B_SA_P:
   case THAMES_INSN_VLD32B_SA2_P:
   case THAMES_INSN_VLD16H:
   case THAMES_INSN_VLD16H_SA2PI:
   case THAMES_INSN_VLD4D:
   case THAMES_INSN_VLD4D_SA1PI:
   case THAMES_INSN_VLD4D_P:
   case THAMES_INSN_VLD2D:
   case THAMES_INSN_VLD8W:
   case THAMES_INSN_VLD8W_OFF:
   case THAMES_INSN_VLD8W_P:
   case THAMES_INSN_VLDDUP32B:
   case THAMES_INSN_VLDDUP32B_P:
   case THAMES_INSN_VLDDUP4D:
   case THAMES_INSN_VLDDUP16H:
      *unit = THAMES_UNIT_D1;
      return 1;

   case THAMES_INSN_VLDDUP32B_D2:
   case THAMES_INSN_VLDDUP4D_D2:
   case THAMES_INSN_VST16H:
   case THAMES_INSN_VST16H_OFF:
   case THAMES_INSN_VST2D:
   case THAMES_INSN_VST2D_P:
   case THAMES_INSN_VST32B:
   case THAMES_INSN_VST32B_PI:
   case THAMES_INSN_VST32B_SA:
   case THAMES_INSN_VST32B_SA_P:
   case THAMES_INSN_VST8W:
   case THAMES_INSN_VST8W_SA0PP:
   case THAMES_INSN_VSTP32B:
   case THAMES_INSN_VSTP32B_P:
   case THAMES_INSN_VSTP16B:
   case THAMES_INSN_VSTP16H:
   case THAMES_INSN_VSTBSVPACKL:
   case THAMES_INSN_VSTHSVPACKL:
   case THAMES_INSN_VSTWSVPACKB:
      *unit = THAMES_UNIT_D2;
      return 1;

   case THAMES_INSN_VADDSP:
   case THAMES_INSN_VMAXSP:
   case THAMES_INSN_VMINSP:
   case THAMES_INSN_SABRK:
      *unit = THAMES_UNIT_C2;
      return 1;

   case THAMES_INSN_VMPYSP:
      *unit = THAMES_UNIT_N2;
      return 1;

   case THAMES_INSN_VCMPLTSP:
   case THAMES_INSN_VSPTRUNC:
   case THAMES_INSN_VINTSP:
   case THAMES_INSN_VSEL:
   case THAMES_INSN_VLLMV:
      *unit = THAMES_UNIT_L2;
      return 1;

   case THAMES_INSN_VHLMV:
      *unit = THAMES_UNIT_S2;
      return 1;

   case THAMES_INSN_SABRK_M2:
      *unit = THAMES_UNIT_M2;
      return 1;

   case THAMES_INSN_ILUTRDHWAB:
   case THAMES_INSN_ILUTRDHWAB_P:
   case THAMES_INSN_ILUTRDHWAH:
      *unit = THAMES_UNIT_S2;
      return 1;

   case THAMES_INSN_ILUTINITB:
   case THAMES_INSN_ILUTINITB_P:
      /* .S2X reads the base pointer across the path from A; a B-side
       * operand keeps it on .S2.  Both forms keep the src bank at
       * params[0]. */
      *unit = (slot->params[0] == BANK_A) ? THAMES_UNIT_S2X : THAMES_UNIT_S2;
      return 1;

   case THAMES_INSN_ILUTINITH:
      *unit = THAMES_UNIT_S2X;
      return 1;

   case THAMES_INSN_MASKB_IMM:
   case THAMES_INSN_MASKB_PSA:
   case THAMES_INSN_MASKH_PSA:
      *unit = THAMES_UNIT_P2;
      return 1;

   case THAMES_INSN_NOP:
   case THAMES_INSN_TICK:
   case THAMES_INSN_PROT:
   case THAMES_INSN_PROTCLR:
   case THAMES_INSN_UNPROT:
   case THAMES_INSN_SAOPEN:
   case THAMES_INSN_SAOPEN_VBM0:
   case THAMES_INSN_SACLOSE:
   case THAMES_INSN_SECLOSE:
   case THAMES_INSN_BNL:
   case THAMES_INSN_CALL:
   case THAMES_INSN_VPACKP2:
   case THAMES_INSN_VGETUB:
   case THAMES_INSN_VGETUB_P:
   case THAMES_INSN_VGETUH:
   case THAMES_INSN_VGETUW:
      return 0;

   default:
      *unit = (thames_unit)slot->params[0];
      return 1;
   }
}

/* ── packet_flush ────────────────────────────────────────── */

void
packet_flush(struct packet_state *ps, struct thames_kernel_buffer *buf)
{
   if (ps->count == 0)
      return;

   thames_encoded results[24];

   /* Encode every slot. */
   for (uint32_t i = 0; i < ps->count; i++)
      results[i] = packet_dispatch(&ps->slots[i]);

   /* Copy the predicate an encoder placed in the CCEXT word back to its
    * slot, where the promotion and the header steps below read it. */
   for (uint32_t i = 0; i < ps->count; i++) {
      if (ps->slots[i].ccext_pred == 0 && results[i].ccext_pred != 0)
         ps->slots[i].ccext_pred = results[i].ccext_pred;
   }

   /* Promote the D-unit loads' and stores' inline predicates to the CCEXT
    * word.
    *
    * When a CCEXT0 header is required (because some instruction has a
    * "wide" predicate that cannot be encoded inline), TI's assembler
    * promotes ALL D-unit inline predicates to the CCEXT word too.
    * Without this promotion the CCEXT0 word is missing slots and the
    * instruction words keep their inline pred_code instead of 3.
    */
   {
      /* Pre-scan: determine whether CCEXT0/CCEXT1 is already needed. */
      int pre_need_ccext0 = 0, pre_need_ccext1 = 0;
      for (uint32_t i = 0; i < ps->count; i++) {
         uint8_t pred_nib = ps->slots[i].ccext_pred;
         if (pred_nib == 0)
            continue;
         thames_unit u = (thames_unit)ps->slots[i].params[0];
         int is_ccext1, ccslot;
         thames_ccext_slot(u, &is_ccext1, &ccslot);
         if (ccslot < 0)
            continue;
         if (is_ccext1)
            pre_need_ccext1 = 1;
         else
            pre_need_ccext0 = 1;
      }

      if (pre_need_ccext0) {
         for (uint32_t i = 0; i < ps->count; i++) {
            if (ps->slots[i].ccext_pred != 0)
               continue; /* already routed */

            thames_unit u = (thames_unit)ps->slots[i].params[0];
            if (u != THAMES_UNIT_D1 && u != THAMES_UNIT_D1X && u != THAMES_UNIT_D2 && u != THAMES_UNIT_D2X)
               continue;

            enum thames_insn insn = ps->slots[i].insn;
            int is_load = 0, is_store = 0;
            switch (insn) {
            case THAMES_INSN_LDD:
            case THAMES_INSN_LDD_R:
            case THAMES_INSN_LDB:
            case THAMES_INSN_LDB_R:
            case THAMES_INSN_LDH:
            case THAMES_INSN_LDH_R:
            case THAMES_INSN_LDUB:
            case THAMES_INSN_LDUB_POST:
            case THAMES_INSN_LDUB_R:
            case THAMES_INSN_LDUH:
            case THAMES_INSN_LDUW:
            case THAMES_INSN_LDUW_R:
            case THAMES_INSN_LDUW_SA1:
            case THAMES_INSN_LDW:
            case THAMES_INSN_LDW_R:
               is_load = 1;
               break;
            case THAMES_INSN_STB:
            case THAMES_INSN_STD:
            case THAMES_INSN_STW:
            case THAMES_INSN_STKW:
               is_store = 1;
               break;
            default:
               break;
            }
            if (!is_load && !is_store)
               continue;

            uint32_t word = results[i].word;
            uint32_t pred_code;

            /* D-unit loads: pred_code at word bits [11:10]
             * D-unit stores: pred_code at word bits [9:8]  */
            if (is_load)
               pred_code = (word >> 10) & 3u;
            else
               pred_code = (word >> 8) & 3u;

            if (pred_code == 3u)
               continue; /* unconditional / already deferred */

            /* Convert inline pred_code → CCEXT nibble: 0→2, 1→3, 2→4 */
            ps->slots[i].ccext_pred = (uint8_t)(pred_code + 2u);

            /* Set pred_code=3 (deferred) in the instruction word */
            if (is_load) {
               results[i].word = (word & ~(3u << 10)) | (3u << 10);
               /* For register-indexed loads, bit 24 of the word
                * encodes the dreg bank (D=1, A=0) for LDB_R/LDUB_R.
                * Those encoders already set it correctly, so leave
                * it alone.  LDD_R/LDH_R use a different layout and
                * need bit 24 cleared when promoting to CCEXT. */
               switch (insn) {
               case THAMES_INSN_LDD_R:
               case THAMES_INSN_LDH_R:
                  results[i].word &= ~(1u << 24);
                  break;
               default:
                  break;
               }
            } else {
               results[i].word = (word & ~(3u << 8)) | (3u << 8);
            }
         }
      }

      /* Promote the MV_P and VMV_P inline predicates to the CCEXT word.
       *
       * MV_P and VMV_P encode the conditional predicate inline (MV in
       * bits 23:20, VMV in bits 21:20).  When the CCEXT header that covers
       * the move's unit is already needed by another slot, the predicate
       * must be carried in that header with the inline bits cleared;
       * do that by re-encoding the move unconditionally and setting
       * ccext_pred.  The promotion fires only when the header is already
       * forced, so a move that owns its packet's only predicate keeps its
       * inline form and its word is unchanged.
       *
       * M1/M2/C2 → CCEXT1;  L1/L2/S1/S2/D1/D2 → CCEXT0.
       */
      if (pre_need_ccext0 || pre_need_ccext1) {
         for (uint32_t i = 0; i < ps->count; i++) {
            if (ps->slots[i].insn != THAMES_INSN_MV_P && ps->slots[i].insn != THAMES_INSN_VMV_P)
               continue;
            if (ps->slots[i].ccext_pred != 0)
               continue; /* already routed */

            thames_unit mv_unit = (thames_unit)ps->slots[i].params[0];

            /* Only promote if the CCEXT header for this unit is needed. */
            int mv_is_ccext1, mv_ccslot;
            thames_ccext_slot(mv_unit, &mv_is_ccext1, &mv_ccslot);
            if (mv_ccslot < 0)
               continue;
            if (mv_is_ccext1 && !pre_need_ccext1)
               continue;
            if (!mv_is_ccext1 && !pre_need_ccext0)
               continue;
            thames_reg mv_src = {ps->slots[i].params[1], ps->slots[i].params[2]};
            thames_reg mv_dst = {ps->slots[i].params[3], ps->slots[i].params[4]};
            thames_encoded uncond = ps->slots[i].insn == THAMES_INSN_VMV_P
                                       ? asm_VMV(mv_unit, mv_src, mv_dst, ps->slots[i].packet_continue)
                                       : asm_MV(mv_unit, mv_src, mv_dst, ps->slots[i].packet_continue);
            if (uncond.word == 0u)
               continue;

            uint32_t pred_num = ps->slots[i].params[6];
            uint32_t pred_neg = ps->slots[i].params[7];
            ps->slots[i].ccext_pred = thames_ccext_nibble((thames_pred){BANK_A, pred_num, pred_neg});
            results[i].word = uncond.word;
         }
      }
   }

   /* Collect the CSTX constants across all slots.  A packet holds at
    * most one constant per side, so two slots that both want one on the same
    * side would silently merge into a constant neither asked for. */
   uint32_t cstx0 = 0, cstx1 = 0;
   for (uint32_t i = 0; i < ps->count; i++) {
      assert(!(cstx0 & results[i].cstx0_constant & THAMES_CSTX_PRESENT));
      assert(!(cstx1 & results[i].cstx1_constant & THAMES_CSTX_PRESENT));
      cstx0 |= results[i].cstx0_constant;
      cstx1 |= results[i].cstx1_constant;
   }

   /* Assert no two slots claim the same functional unit.  The
    * hardware accepts two instructions naming e.g. .L1 in one execute
    * packet and drops one of them silently; nothing else here catches it. */
   {
      int ccext0_unit_seen[6] = {0};
      int ccext1_unit_seen[6] = {0};
      for (uint32_t i = 0; i < ps->count; i++) {
         thames_unit u;
         if (!thames_slot_unit(&ps->slots[i], &u))
            continue;
         int is_ccext1, slot;
         thames_ccext_slot(u, &is_ccext1, &slot);
         if (slot < 0)
            continue;
         int *seen = is_ccext1 ? ccext1_unit_seen : ccext0_unit_seen;
         if (seen[slot])
            (void)THAMES_ENCODING_FAIL_WORD();
         seen[slot] = 1;
      }
   }

   /* Compute the CCEXT0/CCEXT1 headers from the per-slot predicates.
    *
    * CCEXT0 slot mapping (unit → pred_slotN):
    *   slot0 (bits 31:28) = L1/L1X
    *   slot1 (bits 27:24) = L2/L2X
    *   slot2 (bits 23:20) = S1/S1X
    *   slot3 (bits 19:16) = S2/S2X
    *   slot4 (bits 15:12) = D1/D1X
    *   slot5 (bits 11:8)  = D2/D2X
    *
    * CCEXT1 slot mapping (unit → pred_slotN):
    *   slot0 (bits 31:28) = M1/M1X
    *   slot1 (bits 27:24) = M2/M2X
    *   slot2 (bits 23:20) = C2/C2X
    *   slot4 (bits 15:12) = N1/N1X
    *   slot5 (bits 11:8)  = N2/N2X
    */
   uint32_t ccext0_slots[6] = {0};
   uint32_t ccext1_slots[6] = {0};
   int need_ccext0 = 0, need_ccext1 = 0;
   for (uint32_t i = 0; i < ps->count; i++) {
      uint8_t pred_nib = ps->slots[i].ccext_pred;
      if (pred_nib == 0)
         continue;
      /* The CCEXT slot follows the instruction's functional unit.  Most
       * predicated forms carry that unit at params[0], but some (ILUTINITB,
       * whose unit side is chosen by its source bank) do not, so ask the
       * same resolver the promotion above uses and fall back to params[0]. */
      thames_unit u;
      if (!thames_slot_unit(&ps->slots[i], &u))
         u = (thames_unit)ps->slots[i].params[0];
      int is_ccext1, slot;
      thames_ccext_slot(u, &is_ccext1, &slot);
      if (slot < 0)
         continue;
      if (is_ccext1) {
         ccext1_slots[slot] = pred_nib;
         need_ccext1 = 1;
      } else {
         ccext0_slots[slot] = pred_nib;
         need_ccext0 = 1;
      }
   }

   /* Emit the header words (CCEXT0, CCEXT1, CSTX0, CSTX1). */
   if (need_ccext0)
      thames_kernel_buffer_emit32(buf, c7x_encode_ccext0((c7x_ccext0_fields){
                                          .pred_slot0 = ccext0_slots[0],
                                          .pred_slot1 = ccext0_slots[1],
                                          .pred_slot2 = ccext0_slots[2],
                                          .pred_slot3 = ccext0_slots[3],
                                          .pred_slot4 = ccext0_slots[4],
                                          .pred_slot5 = ccext0_slots[5],
                                       }));
   if (need_ccext1)
      thames_kernel_buffer_emit32(buf, c7x_encode_ccext1((c7x_ccext1_fields){
                                          .pred_slot0 = ccext1_slots[0],
                                          .pred_slot1 = ccext1_slots[1],
                                          .pred_slot2 = ccext1_slots[2],
                                          .pred_slot3 = ccext1_slots[3],
                                          .pred_slot4 = ccext1_slots[4],
                                          .pred_slot5 = ccext1_slots[5],
                                       }));
   if (cstx0 & THAMES_CSTX_PRESENT)
      thames_kernel_buffer_emit32(
         buf, c7x_encode_cstx0((c7x_cstx0_fields){.constant = cstx0 & 0x7FFFFFFu, .packet_continue = 1}));
   if (cstx1 & THAMES_CSTX_PRESENT)
      thames_kernel_buffer_emit32(
         buf, c7x_encode_cstx1((c7x_cstx1_fields){.constant = cstx1 & 0x7FFFFFFu, .packet_continue = 1}));

   /* Emit the instruction words. */
   for (uint32_t i = 0; i < ps->count; i++)
      thames_kernel_buffer_emit32(buf, results[i].word);

   /* Clear the packet state. */
   ps->count = 0;
}
