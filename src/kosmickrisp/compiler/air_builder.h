/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * AIR module builder.
 *
 * Builds one LLVM 14-style bitcode module for Apple's AIR: interned types and
 * constants, globals, declares from air_decls.h, one kernel function with an
 * in-memory instruction list per basic block, metadata, and the writer that
 * numbers values and emits the records. The emitter (air_emit.c) does the
 * lowering on top of this API; every expansion lives there, the builder only
 * stores and writes instructions.
 *
 * No Mesa dependencies (libc only), so a standalone unit tool can compile it
 * with kk_air_bitcode.c and kk_air_metallib.c. No static mutable state: one
 * air_module per compile, several may exist on different threads.
 *
 * Error handling: allocation failures and API misuse set m->error (sticky);
 * calls after an error return 0 handles and air_module_write() fails.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "kk_air_types.h"

struct kk_air_bitstream;
struct air_module;

/* Type handle: index into the module's type table. 0 is never a valid type. */
typedef uint32_t air_type;

/* Value handle: kind in the top 3 bits, index below. 0 is "no value". */
typedef uint32_t air_value;

enum air_value_kind {
   AIR_VK_NONE = 0,
   AIR_VK_GVAR = 1,  /* global variable */
   AIR_VK_FUNC = 2,  /* kernel or declare */
   AIR_VK_CONST = 3, /* module-level constant */
   AIR_VK_ARG = 4,   /* kernel argument */
   AIR_VK_INST = 5,  /* instruction (with or without a result) */
};

#define AIR_VALUE_KIND(v)  ((enum air_value_kind)((v) >> 29))
#define AIR_VALUE_INDEX(v) ((v) & 0x1FFFFFFFu)

/* Basic block handle: 1-based, 0 = none. */
typedef uint32_t air_block;

/* Metadata handle: 1-based, 0 = null operand. */
typedef uint32_t air_md;

struct air_module *air_module_create(void);
void air_module_destroy(struct air_module *m);
bool air_module_failed(const struct air_module *m);
/* First error message, or NULL. */
const char *air_module_error(const struct air_module *m);

/* ---- Types (interned by structure) ---- */
air_type air_t_void(struct air_module *m);
air_type air_t_int(struct air_module *m, unsigned bits);
air_type air_t_half(struct air_module *m);
air_type air_t_float(struct air_module *m);
air_type air_t_metadata(struct air_module *m);
air_type air_t_label(struct air_module *m);
air_type air_t_vec(struct air_module *m, unsigned n, air_type elem);
air_type air_t_array(struct air_module *m, uint64_t n, air_type elem);
air_type air_t_ptr(struct air_module *m, air_type pointee, unsigned addrspace);
/* Named struct ("struct.Buffer"); one per name. */
air_type air_t_struct(struct air_module *m, const char *name, unsigned n,
                      const air_type *elems);
air_type air_t_fn(struct air_module *m, air_type ret, unsigned n,
                  const air_type *params);
/* Opaque named struct ("struct._texture_2d_t"); one per name. */
air_type air_t_opaque(struct air_module *m, const char *name);
/* Literal (anonymous) struct "{ a, b }" or packed "<{ a, b }>". */
air_type air_t_literal(struct air_module *m, unsigned n, const air_type *elems);
air_type air_t_packed_literal(struct air_module *m, unsigned n,
                              const air_type *elems);
/* Parse LLVM type text ("float", "<4 x i32>", "i32 addrspace(1)*",
 * "%struct.Buffer addrspace(2)*" for an existing named struct,
 * "{ <4 x float>, i8 }"). An unknown "%struct._*" name becomes an opaque
 * struct (Apple's texture and sampler handle types). */
air_type air_t_parse(struct air_module *m, const char *text);

bool air_t_is_float(const struct air_module *m, air_type t);  /* half/float, or vector of */
bool air_t_is_vector(const struct air_module *m, air_type t);
unsigned air_t_vec_len(const struct air_module *m, air_type t); /* 0 if not a vector */
air_type air_t_elem(const struct air_module *m, air_type t);    /* vector/array/pointer */
unsigned air_t_int_bits(const struct air_module *m, air_type t); /* 0 if not int */
unsigned air_t_scalar_bits(const struct air_module *m, air_type t);

/* ---- Constants (module level, interned by type and bits) ---- */
air_value air_c_int(struct air_module *m, air_type t, uint64_t bits);
/* half: low 16 bits, float: low 32 bits of the IEEE encoding */
air_value air_c_fp(struct air_module *m, air_type t, uint64_t bits);
air_value air_c_undef(struct air_module *m, air_type t);
air_value air_c_null(struct air_module *m, air_type t);
/* Vector or array of constant elements. */
air_value air_c_aggregate(struct air_module *m, air_type t, unsigned n,
                          const air_value *elems);
/* Integer array or vector written as CST_CODE_DATA (global initialisers). */
air_value air_c_data(struct air_module *m, air_type t, unsigned n,
                     const uint64_t *elems);
/* Scalar or splat constant of t from raw bits (int or fp by t). */
air_value air_c_splat(struct air_module *m, air_type t, uint64_t bits);

/* ---- Globals ---- */
enum air_linkage { AIR_LINKAGE_EXTERNAL = 0, AIR_LINKAGE_INTERNAL = 3 };
air_value air_global(struct air_module *m, const char *name, air_type valtype,
                     unsigned addrspace, bool is_const,
                     enum air_linkage linkage, unsigned align, air_value init);

/* ---- Functions ---- */
/* A declare from air_decls.h by name (interned); 0 if not in the table. */
air_value air_declare(struct air_module *m, const char *name);
/* llvm.fmuladd.f32/f16 etc. are in the table too. */

enum air_fp_strictness {
   AIR_FP_FAST = 0,    /* every op FAST */
   AIR_FP_RELAXED = 1, /* at least one RELAXED op, no SAFE */
   AIR_FP_SAFE = 2,    /* at least one SAFE op */
};

/* Kernel arguments: a built-in vector/scalar (noundef) or the root buffer. */
enum air_arg_kind {
   AIR_ARG_BUILTIN,       /* noundef */
   AIR_ARG_ROOT,          /* constant Buffer& [[buffer(0)]] */
   AIR_ARG_SAMPLERS,      /* constant SamplerTable& [[buffer(1)]] */
   AIR_ARG_PER_DRAW,      /* constant Buffer& [[buffer(2)]] */
   AIR_ARG_THREADGROUP,   /* threadgroup uint* [[threadgroup(0)]] (WA19) */
   AIR_ARG_FRAG_POS,      /* float4 [[position]] in FS (center, no_perspective) */
   AIR_ARG_FRAG_INPUT,    /* [[user(vary_NN)]] FS stage_in */
   AIR_ARG_RENDER_TARGET, /* [[color(N)]] FS framebuffer fetch input */
};

struct air_arg_desc {
   enum air_arg_kind kind;
   air_type type;
   /* AIR_ARG_BUILTIN / FRAG_POS: "air.thread_position_in_grid" / "air.position"
    * AIR_ARG_FRAG_INPUT: air_name = "user(vary_00)", interp1 = "air.center" /
    *   "air.centroid" / "air.sample" / "air.flat", interp2 = "air.perspective" /
    *   "air.no_perspective" (NULL for flat)
    * AIR_ARG_RENDER_TARGET: index = color attachment index (0..7) */
   const char *air_name;
   const char *type_name;
   const char *arg_name;
   const char *interp1;
   const char *interp2;
   uint32_t index;
};

enum air_out_kind {
   AIR_OUT_BUILTIN,       /* "air.position", "air.point_size", "air.stencil", etc. */
   AIR_OUT_VERTEX_OUTPUT, /* "air.vertex_output", user_name = "user(vary_00)" */
   AIR_OUT_RENDER_TARGET, /* "air.render_target", index = 0..7 */
   AIR_OUT_DEPTH,         /* "air.depth", depth_qual = "air.any"|"air.greater"|"air.less" */
   AIR_OUT_CLIP_DISTANCE, /* "air.clip_distance", index = array_size */
};

struct air_out_desc {
   enum air_out_kind kind;
   const char *air_name;   /* builtin name, user(vary_NN), or depth_qual */
   const char *type_name;
   const char *arg_name;
   uint32_t index;
};

/* Most arguments a shader entry function can have. */
#define AIR_MAX_ENTRY_ARGS 224

/* Creates the shader entry function (compute, vertex, or fragment) with an
 * empty entry block placed and selected. Writes argument handles to args[]. */
air_value air_entry_create(struct air_module *m, const char *name,
                           air_type ret_type, unsigned nargs,
                           const struct air_arg_desc *descs, air_value *args,
                           air_block *entry);

/* Compute kernel convenience wrapper around air_entry_create. */
air_value air_kernel_create(struct air_module *m, const char *name,
                            unsigned nargs, const struct air_arg_desc *descs,
                            air_value *args, air_block *entry);
/* Kernel attribute strings follow the most conservative fp mode used.
 * The emitter calls this with every mode it emits (cheap; keeps the max). */
void air_kernel_note_fp(struct air_module *m, enum air_fp_strictness s);

/* ---- Blocks ---- */
/* New block handle, not yet placed. */
air_block air_block_new(struct air_module *m);
/* Place the block at the end of the layout and make it the insertion point.
 * Each block is placed once. */
void air_block_begin(struct air_module *m, air_block b);
air_block air_block_current(const struct air_module *m);
bool air_block_terminated(const struct air_module *m, air_block b);

/* ---- Instructions (appended to the current block) ---- */
enum air_binop {
   AIR_ADD, AIR_SUB, AIR_MUL, AIR_UDIV, AIR_SDIV, AIR_UREM, AIR_SREM,
   AIR_SHL, AIR_LSHR, AIR_ASHR, AIR_AND, AIR_OR, AIR_XOR,
   AIR_FADD, AIR_FSUB, AIR_FMUL, AIR_FDIV, AIR_FREM,
};
enum air_castop {
   AIR_TRUNC = 0, AIR_ZEXT = 1, AIR_SEXT = 2, AIR_FPTOUI = 3, AIR_FPTOSI = 4,
   AIR_UITOFP = 5, AIR_SITOFP = 6, AIR_FPTRUNC = 7, AIR_FPEXT = 8,
   AIR_PTRTOINT = 9, AIR_INTTOPTR = 10, AIR_BITCAST = 11,
};
/* Predicates use LLVM's numbers (KK_LLVM_FCMP_* / KK_LLVM_ICMP_*). */

/* fmf: LLVM bitcode fast-math bits (kk_fp_mode_llvm_flags()); only written
 * for float types, must be 0 otherwise. */
air_value air_binop(struct air_module *m, enum air_binop op, air_value a,
                    air_value b, uint8_t fmf);
air_value air_fneg(struct air_module *m, air_value a, uint8_t fmf);
air_value air_cast(struct air_module *m, enum air_castop op, air_value v,
                   air_type dst);
air_value air_cmp(struct air_module *m, unsigned pred, air_value a,
                  air_value b, uint8_t fmf);
air_value air_select(struct air_module *m, air_value cond, air_value t,
                     air_value f, uint8_t fmf);
air_value air_extract(struct air_module *m, air_value vec, unsigned idx);
/* extractvalue / insertvalue of field idx of a struct value. */
air_value air_extractvalue(struct air_module *m, air_value agg, unsigned idx);
air_value air_insertvalue(struct air_module *m, air_value agg, air_value elt,
                          unsigned idx);
air_value air_insert(struct air_module *m, air_value vec, air_value elt,
                     unsigned idx);
/* Phi with no incoming yet; must be at the top of its block. */
air_value air_phi(struct air_module *m, air_type t, uint8_t fmf);
void air_phi_add(struct air_module *m, air_value phi, air_value v,
                 air_block from);
/* Entry block only. Allocated type t (e.g. [n x i8]), result t addrspace(0)*. */
air_value air_alloca(struct air_module *m, air_type t, unsigned align);
/* getelementptr (never inbounds) on base with element type
 * src_elem; result type given by the caller. */
air_value air_gep(struct air_module *m, air_type src_elem, air_value base,
                  unsigned nidx, const air_value *idx, air_type result);
air_value air_load(struct air_module *m, air_type t, air_value ptr,
                   unsigned align, bool is_volatile);
void air_store(struct air_module *m, air_value val, air_value ptr,
               unsigned align, bool is_volatile);
/* Call a declare. fmf on the call (0 = none). ptr_deref: for pointer
 * arguments, add call-site "nonnull align N dereferenceable(N)" with N =
 * ptr_deref (Apple's coherent load/store form); 0 = declaration's only.
 * Returns the result (or the instruction handle for a void call). */
air_value air_call(struct air_module *m, air_value fn, unsigned nargs,
                   const air_value *args, uint8_t fmf, unsigned ptr_deref);
void air_br(struct air_module *m, air_block target);
void air_condbr(struct air_module *m, air_value cond, air_block t,
                air_block f);
void air_ret_void(struct air_module *m);
void air_ret_val(struct air_module *m, air_value val);

air_type air_value_type(const struct air_module *m, air_value v);

/* ---- Metadata (module level) ---- */
air_md air_md_string(struct air_module *m, const char *s);
air_md air_md_value(struct air_module *m, air_value v);
air_md air_md_i32(struct air_module *m, int32_t v);
air_md air_md_node(struct air_module *m, unsigned n, const air_md *ops);
void air_md_named(struct air_module *m, const char *name, unsigned n,
                  const air_md *nodes);

/* Apple's module flags, ident, air.version, air.language_version,
 * air.compile_options, air.source_file_name and the air.kernel node for the
 * kernel and its arguments. Called once, after the kernel is created. */
void air_module_add_kernel_metadata(struct air_module *m);
void air_module_add_entry_metadata(struct air_module *m,
                                   enum kk_air_shader_stage stage,
                                   unsigned nouts,
                                   const struct air_out_desc *outs,
                                   bool early_frag_tests);

/* ---- Writer ---- */
/* Writes IDENTIFICATION, MODULE and STRTAB into bs (initialised by the
 * caller); the caller then calls kk_air_bs_finish() and wraps the metallib.
 * Every check (blocks, phis, operand order) runs before the first byte is
 * written, so a misuse failure leaves bs untouched. Only an allocation
 * failure during writing can leave partial output: on false, discard bs. */
bool air_module_write(struct air_module *m, struct kk_air_bitstream *bs);
