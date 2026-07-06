/*
 * Copyright © 2026 yserrr <dlwognsdc610@naver.com>
 * SPDX-License-Identifier: MIT
 */

/* Generated ALU evaluator interface.
 *
 * Evaluators are specialized by opcode and bit size.
 */

#ifndef NIR_EXEC_ALU_H
#define NIR_EXEC_ALU_H

#include "nir.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct nir_exec_state nir_exec_state;

/* ALU evaluator specialized for one opcode and bit size.
 *
 * It has the same signature as nir_exec_instr_fn, so the instruction dispatch
 * table can call it directly without an opcode or bit-size switch in the hot
 * path. */
typedef void (*nir_exec_alu_func)(nir_exec_state *state, nir_instr *instr);

/* Pick the specialized ALU evaluator while building the instruction dispatch
 * table; execution then calls the cached function pointer directly. */
nir_exec_alu_func bind_alu_func(nir_op op, unsigned bit_size);

#ifdef __cplusplus
}
#endif

#endif /* NIR_EXEC_ALU_H */
