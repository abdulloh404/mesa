# Copyright © 2024 Imagination Technologies Ltd.
# SPDX-License-Identifier: MIT

from mako.template import Template, exceptions
from pco_ops import *

template = """/*
 * Copyright © 2024 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PCO_BUILDER_OPS_H
#define PCO_BUILDER_OPS_H

/**
 * \\file pco_builder_ops.h
 *
 * \\brief PCO op building functions.
 */

#include "pco_internal.h"
#include "pco_common.h"
#include "pco_ops.h"
#include "util/macros.h"

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

/** Ref mod info. */
static inline
bool pco_instr_src_has_mods(const pco_instr *instr, unsigned src, uint64_t mod_bitset)
{
   if (!mod_bitset)
      return true;

   const struct pco_op_info *info = &pco_op_info[instr->op];
   if (info->num_srcs == ~0)
      return false;

   assert(src < info->num_srcs);
   assert(util_last_bit64(mod_bitset) <= _PCO_REF_MOD_COUNT);
   return (info->src_mods[src] & mod_bitset) == mod_bitset;
}

static inline
bool pco_instr_src_has_mod(const pco_instr *instr, unsigned src, enum pco_ref_mod mod)
{
   return pco_instr_src_has_mods(instr, src, BITFIELD64_BIT(mod));
}

% for ref_mod in ref_mods.values():
static inline
bool pco_instr_src_has_${ref_mod.t.tname}(const pco_instr *instr, unsigned src)
{
   return pco_instr_src_has_mod(instr, src, ${ref_mod.cname});
}

% endfor
/** Op mod getting/setting. */
static inline
unsigned pco_op_num_mods(enum pco_op op)
{
   return util_bitcount64(pco_op_info[op].mods);
}

static inline
bool pco_instr_has_mod(const pco_instr *instr, enum pco_op_mod mod)
{
   assert(mod < _PCO_OP_MOD_COUNT);
   return (pco_op_info[instr->op].mods & BITFIELD64_BIT(mod)) != 0;
}

static inline
unsigned pco_instr_mod_index(const pco_instr *instr, enum pco_op_mod mod)
{
   if (!pco_instr_has_mod(instr, mod))
      return ~0u;

   /* Clear bits above and including the mod and bitcount to get the index. */
   uint64_t mods = pco_op_info[instr->op].mods;
   uint64_t mask = BITFIELD64_BIT(mod) - UINT64_C(1);

   return util_bitcount64(mods & mask);
}

static inline
void pco_instr_set_mod(pco_instr *instr, enum pco_op_mod mod, uint32_t val)
{
   unsigned mod_index = pco_instr_mod_index(instr, mod);
   assert(mod_index != ~0u);
   instr->mod[mod_index] = val;
}

static inline
uint32_t pco_instr_get_mod(const pco_instr *instr, enum pco_op_mod mod)
{
   unsigned mod_index = pco_instr_mod_index(instr, mod);
   assert(mod_index != ~0u);
   return instr->mod[mod_index];
}

static inline
bool pco_instr_mod_is_set(const pco_instr *instr, enum pco_op_mod mod)
{
   const struct pco_op_mod_info *info = &pco_op_mod_info[mod];
   return pco_instr_get_mod(instr, mod) != (info->nzdefault ? info->nzdefault : 0);
}

% for op_mod in op_mods.values():
static inline
bool pco_instr_has_${op_mod.t.tname}(const pco_instr *instr)
{
   return pco_instr_has_mod(instr, ${op_mod.cname});
}

static inline
void pco_instr_set_${op_mod.t.tname}(pco_instr *instr, ${op_mod.t.name} val)
{
   return pco_instr_set_mod(instr, ${op_mod.cname}, val);
}

static inline
${op_mod.t.name} pco_instr_get_${op_mod.t.tname}(const pco_instr *instr)
{
   return pco_instr_get_mod(instr, ${op_mod.cname});
}

% endfor
% for op in ops.values():
   % if bool(op.op_mods):
struct ${op.bname}_mods {
      % for op_mod in op.op_mods:
  ${op_mod.t.name} ${op_mod.t.tname};
      % endfor
};

   % endif
#define ${op.bname}_(${op.builder_params[2]}${op.builder_params[4]}) _${op.bname}_(${op.builder_params[2]}${op.builder_params[5]})
static
pco_instr *_${op.bname}_(${op.builder_params[0]})
{
   pco_instr *instr = pco_instr_create(func,
                                       ${'num_dests' if op.num_dests == VARIABLE else op.num_dests},
                                       ${'num_srcs' if op.num_srcs == VARIABLE else op.num_srcs},
                                       pco_op_num_mods(${op.cname.upper()}));

   instr->op = ${op.cname.upper()};

   % if op.has_target_cf_node:
   instr->target_cf_node = target_cf_node;
   % endif
   % if op.num_dests == VARIABLE:
   for (unsigned d = 0; d < num_dests; ++d)
      instr->dest[d] = dest[d];
   % else:
      % for d in range(op.num_dests):
   instr->dest[${d}] = dest${d};
      % endfor
   % endif
   % if op.num_srcs == VARIABLE:
   for (unsigned s = 0; s < num_srcs; ++s)
      instr->src[s] = src[s];
   % else:
      % for s in range(op.num_srcs):
   instr->src[${s}] = src${s};
      % endfor
   % endif

   % for op_mod in op.op_mods:
      % if op_mod.t.nzdefault is None:
   pco_instr_set_${op_mod.t.tname}(instr, mods.${op_mod.t.tname});
      % else:
   pco_instr_set_${op_mod.t.tname}(instr, !mods.${op_mod.t.tname} ? ${op_mod.t.nzdefault} : mods.${op_mod.t.tname});
      % endif
   % endfor

   return instr;
}

   % if op.op_type != 'hw_direct':
#define ${op.bname}(${op.builder_params[3]}${op.builder_params[4]}) _${op.bname}(${op.builder_params[3]}${op.builder_params[5]})
static inline
pco_instr *_${op.bname}(${op.builder_params[1]})
{
   pco_func *func = pco_cursor_func(b->cursor);
   pco_instr *instr = _${op.bname}_(${op.builder_params[2]}${op.builder_params[6]});
   pco_builder_insert_instr(b, instr);
   return instr;
}

   % endif
% endfor

#define pco_movi(b, dest0, src0, ...)                                        \
      ((pco_ref_get_imm((src0)) > UINT16_MAX) ?                              \
         pco_movi32((b), (dest0), pco_ref_bits((src0), 32), ##__VA_ARGS__) : \
         pco_movi16((b), (dest0), pco_ref_bits((src0), 16), ##__VA_ARGS__))

/* Modifier helpers. */

#define pco_fsat(b, dest0, src0, ...) pco_fmov((b), (dest0), (src0), ##__VA_ARGS__, .fsat = true)

#define pco_fneg(b, dest0, src0, ...) pco_fmov((b), (dest0), pco_ref_fneg((src0)), ##__VA_ARGS__)
#define pco_fabs(b, dest0, src0, ...) pco_fmov((b), (dest0), pco_ref_fabs((src0)), ##__VA_ARGS__)
#define pco_fflr(b, dest0, src0, ...) pco_fmov((b), (dest0), pco_ref_fflr((src0)), ##__VA_ARGS__)

#define pco_ineg(b, dest0, src0, ...) pco_imov((b), (dest0), pco_ref_ineg((src0)), ##__VA_ARGS__)
#define pco_iabs(b, dest0, src0, ...) pco_imov((b), (dest0), pco_ref_iabs((src0)), ##__VA_ARGS__)

static inline bool
pco_instrs_are_equal(const pco_instr *instr0, const pco_instr *instr1)
{
   if (instr0->op != instr1->op)
      return false;

   const struct pco_op_info *info = &pco_op_info[instr0->op];

   if (instr0->num_dests != instr1->num_dests)
      return false;

   if (instr0->num_srcs != instr1->num_srcs)
      return false;

   if (info->has_target_cf_node) {
      if (instr0->target_cf_node != instr1->target_cf_node)
         return false;
   } else {
      assert(list_is_empty(&instr0->phi_srcs));
      assert(list_is_empty(&instr1->phi_srcs));
   }

   for (unsigned u = 0; u < instr0->num_srcs; ++u)
      if (!pco_refs_are_equal(instr0->src[u], instr1->src[u]))
         return false;

   u_foreach_bit64 (op_mod, info->mods) {
      if (pco_instr_get_mod(instr0, op_mod) !=
          pco_instr_get_mod(instr1, op_mod)) {
         return false;
      }
   }

   return true;
}
#endif /* PCO_BUILDER_OPS_H */"""

def main():
   try:
      print(Template(template).render(ops=ops, op_mods=op_mods, ref_mods=ref_mods, VARIABLE=VARIABLE))
   except:
       raise Exception(exceptions.text_error_template().render())

if __name__ == '__main__':
   main()
