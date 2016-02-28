/*
 * Copyright © 2016 Broadcom
 *
 * SPDX-License-Identifier: MIT
 */

/** @file nir_exec.
 *
 * Implements interpreting of execution of a nir_shader.
 */

#include "util/ralloc.h"

#include "nir_constant_expressions.h"
#include "nir_exec.h"

static uint32_t *
nir_exec_def_storage(struct nir_exec_state *exec, nir_def *def, uint32_t chan)
{
   /* We've already baked in the multiply by NIR_EXEC_WAVESIZE to the def->index map. */
   return &exec->storage[exec->ssa[def->index]] + chan * NIR_EXEC_WAVESIZE;
}

static void
nir_exec_def_fetch(struct nir_exec_state *exec,
                   nir_const_value *val, nir_def *def,
                   int chan)
{
   assert(def->bit_size == 32);
   uint32_t *ssa = nir_exec_def_storage(exec, def, chan);
   for (int i = 0; i < NIR_EXEC_WAVESIZE; i++) {
      val[i].u32 = ssa[i];
   }
}

static void
nir_exec_fetch_alu_src(struct nir_exec_state *exec,
                       nir_alu_src *src,
                       nir_const_value *val, uint32_t num_components)
{
   for (int c = 0; c < num_components; c++) {
      nir_exec_def_fetch(exec, val + c * NIR_EXEC_WAVESIZE, src->src.ssa, src->swizzle[c]);
   }
}

static void
nir_exec_def_store(struct nir_exec_state *exec,
                   nir_def *def,
                   nir_const_value *val)
{
   assert(def->bit_size == 32);
   for (int c = 0; c < def->num_components; c++) {
      uint32_t *ssa = nir_exec_def_storage(exec, def, c);
      for (int i = 0; i < NIR_EXEC_WAVESIZE; i++) {
         val[i].u32 = ssa[i]; // XXX: Do exec masking.
      }
   }
}

static void
nir_exec_alu(struct nir_exec_state *exec,
             nir_alu_instr *instr)
{
   nir_def *def = &instr->def;
   assert(def->num_components == 1);
   assert(def->bit_size == 32);

   int num_inputs = nir_op_infos[instr->op].num_inputs;
   nir_const_value src[NIR_EXEC_WAVESIZE * NIR_MAX_VEC_COMPONENTS][NIR_ALU_MAX_INPUTS];

   assert(num_inputs < ARRAY_SIZE(src));
   for (int i = 0; i < num_inputs; i++) {
      uint32_t num_components = nir_ssa_alu_instr_src_components(instr, i);
      nir_exec_fetch_alu_src(exec, &instr->src[i], src[i], num_components);
   }

   nir_const_value out[NIR_EXEC_WAVESIZE * NIR_MAX_VEC_COMPONENTS];
   for (int i = 0; i < NIR_EXEC_WAVESIZE; i++) {
      nir_const_value *srcp[NIR_ALU_MAX_INPUTS];
      for (int input = 0; i < num_inputs; i++) {
         srcp[input] = src[input] + i * NIR_MAX_VEC_COMPONENTS;
      }
      nir_const_value result[NIR_MAX_VEC_COMPONENTS];
      nir_eval_const_opcode(instr->op, result, NULL,
                            def->num_components, def->bit_size,
                            srcp, 0);
      for (int c = 0; c < def->num_components; c++)
         out[c * NIR_MAX_VEC_COMPONENTS + i] = result[c];
   }

   for (int i = 0; i < instr->def.num_components; i++) {
      nir_exec_def_store(exec, def, &out[i * NIR_EXEC_WAVESIZE]);
   }
}

static void
nir_exec_intrinsic(struct nir_exec_state *exec,
                   nir_intrinsic_instr *instr)
{
   switch (instr->intrinsic) {
   case nir_intrinsic_unit_test_uniform_input:
      exec->callbacks->unit_test_uniform_input(instr, nir_exec_def_storage(exec, &instr->def, 0), exec->private_data);
      break;
   default:
      mesa_loge("Unhandled intrinsic: %s", nir_intrinsic_infos[instr->intrinsic].name);
      UNREACHABLE("bad intrinsic");
   }
}

static void
nir_exec_block(struct nir_exec_state *exec,
               nir_block *block)
{
   nir_foreach_instr(instr, block) {
      switch (instr->type) {
      case nir_instr_type_alu:
         nir_exec_alu(exec, nir_instr_as_alu(instr));
         break;
      case nir_instr_type_intrinsic:
         nir_exec_intrinsic(exec, nir_instr_as_intrinsic(instr));
         break;
      default:
         UNREACHABLE("bad instr type");
         break;
      }
   }
}

static void
nir_exec_cf_list(struct nir_exec_state *exec,
                 struct exec_list *list)
{
   foreach_list_typed(nir_cf_node, node, node, list) {
      switch (node->type) {
      case nir_cf_node_block:
         nir_exec_block(exec, nir_cf_node_as_block(node));
         break;

         /* case nir_cf_node_loop: */
         /* case nir_cf_node_if: */

      default:
         assert(0);
      }
   }
}

static void
nir_exec_impl(struct nir_exec_state *exec,
              nir_function_impl *impl)
{
   nir_exec_cf_list(exec, &impl->body);
}

void
nir_exec_shader(struct nir_exec_state *exec)
{
   nir_exec_impl(exec, exec->impl);
}

struct storage_mapping_state {
   nir_exec_state *exec;
   uint32_t next;
};

static bool
storage_count_cb(nir_def *def, void *data)
{
   struct storage_mapping_state *state = data;
   nir_exec_state *exec = state->exec;

   exec->ssa[def->index] = state->next;
   state->next += NIR_EXEC_WAVESIZE * def->num_components;

   return true;
}

static void
nir_exec_create_storage(nir_exec_state *exec)
{
   exec->ssa = rzalloc_array(exec, uint32_t, exec->impl->ssa_alloc);

   struct storage_mapping_state state = {
      .exec = exec,
      .next = 0,
   };

   nir_foreach_block(block, exec->impl) {
      nir_foreach_instr(instr, block) {
         nir_foreach_def(instr, storage_count_cb, &state);
      }
   }

   /* XXX: index regs too. */

   exec->storage = rzalloc_array(exec, uint32_t, state.next);
}

nir_exec_state *
nir_exec_create(nir_shader *s, nir_exec_callbacks *callbacks, void *private_data)
{
   nir_exec_state *exec = rzalloc(NULL, nir_exec_state);

   nir_index_ssa_defs(nir_shader_get_entrypoint(s));

   exec->s = s;
   exec->impl = nir_shader_get_entrypoint(s);
   exec->callbacks = callbacks;
   exec->private_data = private_data;

   nir_exec_create_storage(exec);

   return exec;
}
