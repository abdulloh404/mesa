/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Ground-truth Apple AIR 2.8 (macOS 26.0+, Metal 4.0) LLVM Bitstream v2 and
 * MTLB v2.8 container constants, block IDs, and record codes.
 */

#ifndef KK_AIR_TYPES_H
#define KK_AIR_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* ============================================================================
 * 1. MTLB v2.8 Container & Bitcode Wrapper Constants (AIR 2.8 / macOS 26.0+)
 * ============================================================================ */

#define KK_MTLB_MAGIC            0x424C544Du /* "MTLB" */
#define KK_MTLB_PLATFORM_MACOS64 0x8001u
#define KK_MTLB_FORMAT_MAJOR     2u
#define KK_MTLB_FORMAT_MINOR     9u
#define KK_MTLB_LIB_EXECUTABLE   0u
#define KK_MTLB_TARGET_OS_MACOS  0x81u       /* 129 = macOS */
#define KK_MTLB_OS_MAJOR         26u
#define KK_MTLB_OS_MINOR         0u
#define KK_MTLB_HEADER_SIZE      88u

#define KK_AIR_MAJOR_VERSION     2u
#define KK_AIR_MINOR_VERSION     8u
#define KK_MSL_MAJOR_VERSION     4u
#define KK_MSL_MINOR_VERSION     0u

#define KK_AIR_BC_WRAPPER_MAGIC  0x0B17C0DEu
#define KK_AIR_BC_WRAPPER_SIZE   20u
#define KK_AIR_BC_CPU_TYPE_ANY   0xFFFFFFFFu

enum kk_air_shader_stage {
   KK_AIR_STAGE_VERTEX   = 0,
   KK_AIR_STAGE_FRAGMENT = 1,
   KK_AIR_STAGE_COMPUTE  = 2,
};

enum kk_air_address_space {
   KK_AIR_AS_PRIVATE     = 0, /* stack / alloca */
   KK_AIR_AS_DEVICE      = 1, /* device buffer / texture */
   KK_AIR_AS_CONSTANT    = 2, /* constant buffer / sampler */
   KK_AIR_AS_THREADGROUP = 3, /* threadgroup shared memory */
};

/* ============================================================================
 * 2. LLVM Bitstream Standard Fixed Abbrev IDs & Block IDs
 * ============================================================================ */

enum kk_llvm_fixed_abbrev {
   KK_LLVM_END_BLOCK        = 0,
   KK_LLVM_ENTER_SUBBLOCK   = 1,
   KK_LLVM_DEFINE_ABBREV    = 2,
   KK_LLVM_UNABBREV_RECORD  = 3,
   KK_LLVM_FIRST_APP_ABBREV = 4,
};

enum kk_llvm_block_id {
   KK_LLVM_BLOCKINFO_BLOCK_ID           = 0,
   KK_LLVM_MODULE_BLOCK_ID              = 8,
   KK_LLVM_PARAMATTR_BLOCK_ID           = 9,
   KK_LLVM_PARAMATTR_GROUP_BLOCK_ID     = 10,
   KK_LLVM_CONSTANTS_BLOCK_ID           = 11,
   KK_LLVM_FUNCTION_BLOCK_ID            = 12,
   KK_LLVM_IDENTIFICATION_BLOCK_ID      = 13,
   KK_LLVM_VALUE_SYMTAB_BLOCK_ID        = 14,
   KK_LLVM_METADATA_BLOCK_ID            = 15,
   KK_LLVM_METADATA_ATTACHMENT_BLOCK_ID = 16,
   KK_LLVM_TYPE_BLOCK_ID_NEW            = 17, /* NOTE: 17, NOT 10! */
   KK_LLVM_METADATA_KIND_BLOCK_ID       = 22,
   KK_LLVM_STRTAB_BLOCK_ID              = 23,
   KK_LLVM_SYMTAB_BLOCK_ID              = 25,
};

/* ============================================================================
 * 3. LLVM Bitstream Record Codes per Block
 * ============================================================================ */

/* IDENTIFICATION_BLOCK_ID (13) */
enum kk_llvm_ident_code {
   KK_LLVM_IDENT_CODE_STRING = 1,
   KK_LLVM_IDENT_CODE_EPOCH  = 2,
};

/* MODULE_BLOCK_ID (8) */
enum kk_llvm_module_code {
   KK_LLVM_MODULE_CODE_VERSION         = 1,
   KK_LLVM_MODULE_CODE_TRIPLE          = 2,
   KK_LLVM_MODULE_CODE_DATALAYOUT      = 3,
   KK_LLVM_MODULE_CODE_GLOBALVAR       = 7,
   KK_LLVM_MODULE_CODE_FUNCTION        = 8,
   KK_LLVM_MODULE_CODE_VSTOFFSET       = 13,
   KK_LLVM_MODULE_CODE_SOURCE_FILENAME = 16,
};

/* TYPE_BLOCK_ID_NEW (17) */
enum kk_llvm_type_code {
   KK_LLVM_TYPE_CODE_NUMENTRY     = 1,
   KK_LLVM_TYPE_CODE_VOID         = 2,
   KK_LLVM_TYPE_CODE_FLOAT        = 3,
   KK_LLVM_TYPE_CODE_DOUBLE       = 4,
   KK_LLVM_TYPE_CODE_LABEL        = 5,
   KK_LLVM_TYPE_CODE_OPAQUE       = 6,
   KK_LLVM_TYPE_CODE_INTEGER      = 7,
   KK_LLVM_TYPE_CODE_POINTER      = 8,  /* [pointee_type_id, addrspace] */
   KK_LLVM_TYPE_CODE_HALF         = 10,
   KK_LLVM_TYPE_CODE_ARRAY        = 11, /* [num_elts, elt_type_id] */
   KK_LLVM_TYPE_CODE_VECTOR       = 12, /* [num_elts, elt_type_id] */
   KK_LLVM_TYPE_CODE_METADATA     = 16,
   KK_LLVM_TYPE_CODE_STRUCT_ANON  = 18, /* [is_packed, elt_types...] */
   KK_LLVM_TYPE_CODE_STRUCT_NAME  = 19, /* [char...] */
   KK_LLVM_TYPE_CODE_STRUCT_NAMED = 20, /* [is_packed, elt_types...] */
   KK_LLVM_TYPE_CODE_FUNCTION     = 21, /* [vararg, ret_type, param_types...] */
};

/* PARAMATTR_GROUP_BLOCK_ID (10) & PARAMATTR_BLOCK_ID (9) */
enum kk_llvm_paramattr_code {
   KK_LLVM_PARAMATTR_CODE_ENTRY     = 2,
   KK_LLVM_PARAMATTR_GRP_CODE_ENTRY = 3,
};

/* CONSTANTS_BLOCK_ID (11) */
enum kk_llvm_constants_code {
   KK_LLVM_CST_CODE_SETTYPE   = 1,
   KK_LLVM_CST_CODE_NULL      = 2,
   KK_LLVM_CST_CODE_UNDEF     = 3,
   KK_LLVM_CST_CODE_INTEGER   = 4, /* signed VBR */
   KK_LLVM_CST_CODE_WIDE_INT  = 5,
   KK_LLVM_CST_CODE_FLOAT     = 6,
   KK_LLVM_CST_CODE_AGGREGATE = 7,
   KK_LLVM_CST_CODE_DATA      = 22,
};

/* METADATA_BLOCK_ID (15) & METADATA_KIND_BLOCK_ID (22) */
enum kk_llvm_metadata_code {
   KK_LLVM_MD_STRING_OLD    = 1,
   KK_LLVM_MD_VALUE         = 2,  /* [type_id, value_id] */
   KK_LLVM_MD_NODE          = 3,  /* [md_id_plus_1...] */
   KK_LLVM_MD_NAME          = 4,  /* [char...] */
   KK_LLVM_MD_DISTINCT_NODE = 5,
   KK_LLVM_MD_KIND          = 6,  /* [id, char...] */
   KK_LLVM_MD_NAMED_NODE    = 10, /* [md_id...] */
   KK_LLVM_MD_STRINGS       = 11,
};

/* FUNCTION_BLOCK_ID (12) */
enum kk_llvm_function_code {
   KK_LLVM_FUNC_CODE_DECLAREBLOCKS    = 1,
   KK_LLVM_FUNC_CODE_INST_BINOP       = 2,
   KK_LLVM_FUNC_CODE_INST_CAST        = 3,
   KK_LLVM_FUNC_CODE_INST_GEP_OLD     = 4,
   KK_LLVM_FUNC_CODE_INST_SELECT      = 5,
   KK_LLVM_FUNC_CODE_INST_EXTRACTELT  = 6,
   KK_LLVM_FUNC_CODE_INST_INSERTELT   = 7,
   KK_LLVM_FUNC_CODE_INST_SHUFFLEVEC  = 8,
   KK_LLVM_FUNC_CODE_INST_CMP         = 9,
   KK_LLVM_FUNC_CODE_INST_RET         = 10,
   KK_LLVM_FUNC_CODE_INST_BR          = 11,
   KK_LLVM_FUNC_CODE_INST_SWITCH      = 12,
   KK_LLVM_FUNC_CODE_INST_UNREACHABLE = 15,
   KK_LLVM_FUNC_CODE_INST_PHI         = 16,
   KK_LLVM_FUNC_CODE_INST_ALLOCA      = 19,
   KK_LLVM_FUNC_CODE_INST_LOAD        = 20,
   KK_LLVM_FUNC_CODE_INST_EXTRACTVAL  = 26,
   KK_LLVM_FUNC_CODE_INST_INSERTVAL   = 27,
   KK_LLVM_FUNC_CODE_INST_CMP2        = 28,
   KK_LLVM_FUNC_CODE_INST_VSELECT     = 29,
   KK_LLVM_FUNC_CODE_INST_INBOUNDS_GEP_OLD = 30,
   KK_LLVM_FUNC_CODE_INST_CALL        = 34,
   KK_LLVM_FUNC_CODE_INST_GEP         = 43,
   KK_LLVM_FUNC_CODE_INST_STORE       = 44,
   KK_LLVM_FUNC_CODE_INST_LOADATOMIC  = 45,
   KK_LLVM_FUNC_CODE_INST_STOREATOMIC = 46,
   KK_LLVM_FUNC_CODE_INST_UNOP        = 56,
};

/* LLVM Unary Opcode Encodings (FUNC_CODE_INST_UNOP) */
enum kk_llvm_unop {
   KK_LLVM_UNOP_FNEG = 0,
};

/* LLVM Comparison Predicates (FUNC_CODE_INST_CMP2) */
enum kk_llvm_predicate {
   /* Floating-point predicates (0-15) */
   KK_LLVM_FCMP_FALSE = 0,
   KK_LLVM_FCMP_OEQ   = 1,
   KK_LLVM_FCMP_OGT   = 2,
   KK_LLVM_FCMP_OGE   = 3,
   KK_LLVM_FCMP_OLT   = 4,
   KK_LLVM_FCMP_OLE   = 5,
   KK_LLVM_FCMP_ONE   = 6,
   KK_LLVM_FCMP_ORD   = 7,
   KK_LLVM_FCMP_UNO   = 8,
   KK_LLVM_FCMP_UEQ   = 9,
   KK_LLVM_FCMP_UGT   = 10,
   KK_LLVM_FCMP_UGE   = 11,
   KK_LLVM_FCMP_ULT   = 12,
   KK_LLVM_FCMP_ULE   = 13,
   KK_LLVM_FCMP_UNE   = 14,
   KK_LLVM_FCMP_TRUE  = 15,

   /* Integer predicates (32-41) */
   KK_LLVM_ICMP_EQ    = 32,
   KK_LLVM_ICMP_NE    = 33,
   KK_LLVM_ICMP_UGT   = 34,
   KK_LLVM_ICMP_UGE   = 35,
   KK_LLVM_ICMP_ULT   = 36,
   KK_LLVM_ICMP_ULE   = 37,
   KK_LLVM_ICMP_SGT   = 38,
   KK_LLVM_ICMP_SGE   = 39,
   KK_LLVM_ICMP_SLT   = 40,
   KK_LLVM_ICMP_SLE   = 41,
};

/* LLVM Binary Opcode Encodings (FUNC_CODE_INST_BINOP) */
enum kk_llvm_binop {
   KK_LLVM_BINOP_ADD  = 0,  /* int add / fadd */
   KK_LLVM_BINOP_SUB  = 1,  /* int sub / fsub */
   KK_LLVM_BINOP_MUL  = 2,  /* int mul / fmul */
   KK_LLVM_BINOP_UDIV = 3,  /* udiv / fdiv */
   KK_LLVM_BINOP_SDIV = 4,  /* sdiv */
   KK_LLVM_BINOP_UREM = 5,  /* urem / frem */
   KK_LLVM_BINOP_SREM = 6,  /* srem */
   KK_LLVM_BINOP_SHL  = 7,
   KK_LLVM_BINOP_LSHR = 8,
   KK_LLVM_BINOP_ASHR = 9,
   KK_LLVM_BINOP_AND  = 10,
   KK_LLVM_BINOP_OR   = 11,
   KK_LLVM_BINOP_XOR  = 12,
};

/* LLVM Cast Opcode Encodings (FUNC_CODE_INST_CAST) */
enum kk_llvm_castop {
   KK_LLVM_CAST_TRUNC    = 0,
   KK_LLVM_CAST_ZEXT     = 1,
   KK_LLVM_CAST_SEXT     = 2,
   KK_LLVM_CAST_FPTOUI   = 3,
   KK_LLVM_CAST_FPTOSI   = 4,
   KK_LLVM_CAST_UITOFP   = 5,
   KK_LLVM_CAST_SITOFP   = 6,
   KK_LLVM_CAST_FPTRUNC  = 7,
   KK_LLVM_CAST_FPEXT    = 8,
   KK_LLVM_CAST_PTRTOINT = 9,
   KK_LLVM_CAST_INTTOPTR = 10,
   KK_LLVM_CAST_BITCAST  = 11,
};

/* LLVM Fast-Math Flags Encodings.
 * Wire format uses bits 1..7 for individual flags; bit 0 is legacy UnsafeAlgebra
 * which forces FMF.setFast() in LLVM BitcodeReader. Always build from 0 with bit 0 = 0.
 */
enum kk_llvm_fast_math_flags {
   KK_LLVM_FMF_UNSAFE_ALGEBRA  = (1u << 0), /* Legacy: reader expands to all flags */
   KK_LLVM_FMF_NO_NANS         = (1u << 1), /* nnan */
   KK_LLVM_FMF_NO_INFS         = (1u << 2), /* ninf */
   KK_LLVM_FMF_NO_SIGNED_ZEROS = (1u << 3), /* nsz */
   KK_LLVM_FMF_ALLOW_RECIP     = (1u << 4), /* arcp */
   KK_LLVM_FMF_ALLOW_CONTRACT  = (1u << 5), /* contract */
   KK_LLVM_FMF_APPROX_FUNC     = (1u << 6), /* afn */
   KK_LLVM_FMF_ALLOW_REASSOC   = (1u << 7), /* reassoc */
   KK_LLVM_FMF_FAST            = 0xFEu,     /* All 7 individual flags (bits 1..7), bit 0 = 0 */
};

/* STRTAB_BLOCK_ID (23) */
enum kk_llvm_strtab_code {
   KK_LLVM_STRTAB_BLOB = 1,
};

/* Target Triple & DataLayout for macOS 26.0+ AIR 2.8 */
#define KK_AIR_TARGET_TRIPLE "air64_v28-apple-macosx26.0.0"
#define KK_AIR_DATALAYOUT \
   "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-" \
   "f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-" \
   "v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-" \
   "v512:512:512-v1024:1024:1024-n8:16:32"
#define KK_AIR_PRODUCER_IDENT \
   "Apple metal version 32023.922 (metalfe-32023.922.4)"

#endif /* KK_AIR_TYPES_H */
