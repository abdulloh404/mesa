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

/* A monomorphized ALU evaluator: opcode and bit size are fixed, mirroring one
 * arm of nir_eval_const_opcode. */
typedef nir_component_mask_t (*nir_exec_alu_func)(nir_const_value *dst,
                                                  unsigned num_components,
                                                  nir_const_value **src,
                                                  unsigned execution_mode);

/* Resolve (op, bit_size) to its evaluator once, when the instr binding table
 * is built; the hot path then stores and calls the returned pointer. */
nir_exec_alu_func bind_alu_func(nir_op op, unsigned bit_size);

#ifdef __cplusplus
}
#endif

#endif /* NIR_EXEC_ALU_H */
