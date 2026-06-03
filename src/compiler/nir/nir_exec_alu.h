/*
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/* Interface for the generated, monomorphized ALU evaluators in
 * nir_exec_alu.c.  Each evaluator bakes in one opcode and one bit size, so the
 * interpreter's hot path runs with no opcode or bit-size switch. */

#ifndef NIR_EXEC_ALU_H
#define NIR_EXEC_ALU_H

#include "nir.h"
#include "nir_constant_expressions.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nir_exec_state nir_exec_state;

/* A monomorphized ALU evaluator: one opcode and one bit size baked in.  It is a
 * self-contained instruction handler — given the per-invocation state and the
 * ALU instruction, it fetches each source component from storage, evaluates all
 * lanes, and writes the result back, with no opcode/bit-size switch and no
 * nir_const_value boxing.  Same shape as nir_exec_instr_fn, so a per-instr
 * dispatch table can call it directly. */
typedef void (*nir_exec_alu_func)(nir_exec_state *state, nir_instr *instr);

/* Resolve (op, bit_size) to its evaluator once, when the per-instruction
 * dispatch table is built; the hot path then calls the returned pointer. */
nir_exec_alu_func bind_alu_func(nir_op op, unsigned bit_size);

#ifdef __cplusplus
}
#endif

#endif /* NIR_EXEC_ALU_H */
