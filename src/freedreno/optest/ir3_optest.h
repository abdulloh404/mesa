/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

#ifndef IR3_OPTEST_H
#define IR3_OPTEST_H

#include "nir_optest.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const char *const ir3_optest_vendors[];

struct ir3_compiler;

/* Appends the opcodes that this ir3 compiler can't be expected to compile,
 * because NIR won't emit them given ir3's compiler options or passes, to a
 * util_dynarray of struct nir_optest_unsupported.  Anything else that fails
 * to compile is an ir3 bug.
 */
void ir3_optest_unsupported(struct ir3_compiler *compiler,
                            struct util_dynarray *unsupported);

#ifdef __cplusplus
}
#endif

#endif /* IR3_OPTEST_H */
