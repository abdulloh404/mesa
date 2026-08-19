/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#include "pco_internal.h"
#include "pco_builder.h"
#include "util/macros.h"
#include "util/sparse_bitset.h"

/**
 * \brief Register allocation pass.
 *
 * \param[in,out] shader PCO shader.
 * \return True if the pass made progress.
 */
bool pco_ssa_ra(pco_shader *shader)
{
   assert(false);
   return true;
fail:
   pco_print_shader(shader, stderr, "register allocation failed");
}
