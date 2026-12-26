/*
 * Copyright © Microsoft Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "nir.h"
#include "nir_builder.h"
#include "nir_control_flow.h"

#include "dxil_nir.h"

static bool
is_memory_barrier_tcs_patch(const nir_intrinsic_instr *intr)
{
   if (intr->intrinsic == nir_intrinsic_barrier &&
       nir_intrinsic_memory_modes(intr) & nir_var_shader_out) {
      assert(nir_intrinsic_memory_modes(intr) == nir_var_shader_out);
      assert(nir_intrinsic_memory_scope(intr) == SCOPE_WORKGROUP || nir_intrinsic_memory_scope(intr) == SCOPE_INVOCATION);
      return true;
   } else {
      return false;
   }
}

static void
remove_hs_intrinsics(nir_function_impl *impl)
{
   nir_foreach_block(block, impl) {
      nir_foreach_instr_safe(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
         if (intr->intrinsic == nir_intrinsic_load_output ||
             intr->intrinsic == nir_intrinsic_load_per_vertex_output) {
            nir_builder b = nir_builder_at(nir_before_instr(&intr->instr));
            nir_def_rewrite_uses(&intr->def, nir_undef(&b, intr->def.num_components, intr->def.bit_size));
         } else if (intr->intrinsic != nir_intrinsic_store_output &&
             !is_memory_barrier_tcs_patch(intr)) {
            continue;
         }
         nir_instr_remove(instr);
      }
   }
   nir_progress(true, impl, nir_metadata_control_flow);
}

static void
add_instr_and_srcs_to_set(struct set *instr_set, nir_instr *instr);

static bool
add_srcs_to_set(nir_src *src, void *state)
{
   add_instr_and_srcs_to_set(state, nir_def_instr(src->ssa));
   return true;
}

static void
add_instr_and_srcs_to_set(struct set *instr_set, nir_instr *instr)
{
   bool was_already_found = false;
   _mesa_set_search_or_add(instr_set, instr, &was_already_found);
   if (!was_already_found)
      nir_foreach_src(instr, add_srcs_to_set, instr_set);
}

static bool
is_side_effect_with_dest(const nir_intrinsic_instr *intr)
{
   const nir_intrinsic_info *info = &nir_intrinsic_infos[intr->intrinsic];
   return info->has_dest && !(info->flags & NIR_INTRINSIC_CAN_ELIMINATE);
}

static struct set *
collect_patch_function_instrs(nir_function_impl *impl)
{
   struct set *instr_set = _mesa_pointer_set_create(NULL);

   nir_foreach_block(block, impl) {
      nir_if *following_if = nir_block_get_following_if(block);
      if (following_if) {
         add_instr_and_srcs_to_set(instr_set, nir_def_instr(following_if->condition.ssa));
      }
      nir_foreach_instr_safe(instr, block) {
         if (instr->type == nir_instr_type_intrinsic) {
            nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
            if (intr->intrinsic != nir_intrinsic_store_output &&
                !is_memory_barrier_tcs_patch(intr))
               continue;
         } else if (instr->type != nir_instr_type_jump)
            continue;
         add_instr_and_srcs_to_set(instr_set, instr);
      }
   }

   return instr_set;
}

static void
prune_patch_function_to_intrinsic_and_srcs(nir_function_impl *impl)
{
   /* Do this in two phases:
    * 1. Find all instructions that contribute to a store_output and add them to
    *    the set. Also, add instructions that contribute to control flow.
    * 2. Erase every instruction that isn't in the set
    */
   struct set *instr_set = collect_patch_function_instrs(impl);

   nir_foreach_block_reverse(block, impl) {
      nir_foreach_instr_reverse_safe(instr, block) {
         struct set_entry *entry = _mesa_set_search(instr_set, instr);
         if (!entry)
            nir_instr_remove(instr);
      }
   }

   _mesa_set_destroy(instr_set, NULL);
}

static bool
remove_duplicate_patch_side_effects(nir_function_impl *impl, const struct set *patch_instrs)
{
   bool progress = false;
   nir_foreach_block(block, impl) {
      nir_foreach_instr_safe(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
         if (!is_side_effect_with_dest(intr))
            continue;
         if (list_is_empty(&intr->def.uses) && _mesa_set_search(patch_instrs, instr)) {
            nir_instr_remove(instr);
            progress = true;
         }
      }
   }
   return nir_progress(progress, impl, nir_metadata_control_flow);
}

static nir_def *
encode_to_u32(nir_builder *b, nir_def *val)
{
   if (val->bit_size == 1)
      return nir_b2i32(b, val);
   return val->bit_size < 32 ? nir_u2u32(b, val) : val;
}

static nir_def *
decode_from_u32(nir_builder *b, nir_def *val, unsigned bit_size)
{
   if (bit_size == 1)
      return nir_i2b(b, val);
   return bit_size < 32 ? nir_u2uN(b, val, bit_size) : val;
}

static nir_deref_instr *
build_spill_deref(nir_builder *b, nir_variable *var, nir_def *invoc,
                  unsigned vertices_out)
{
   nir_deref_instr *deref = nir_build_deref_var(b, var);
   return vertices_out > 1 ? nir_build_deref_array(b, deref, invoc) : deref;
}

static unsigned
src_region(const nir_src *src)
{
   if (nir_src_is_if(src))
      return nir_cf_node_as_block(nir_cf_node_prev(&nir_src_use_if(src)->cf_node))->index;
   return nir_src_use_instr(src)->index;
}

/* Assign a region ID to every instruction and block end, incrementing at each
 * top-level TCS barrier(). Returns the number of barriers found. */
static unsigned
assign_barrier_regions(nir_function_impl *impl)
{
   unsigned region = 0;
   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_intrinsic &&
             is_memory_barrier_tcs_patch(nir_instr_as_intrinsic(instr))) {
            /* GL tessellation requires barrier() at top-level control flow. */
            assert(block->cf_node.parent->type == nir_cf_node_function);
            region++;
         }
         instr->index = region;
      }
      block->index = region;
   }
   return region;
}

static nir_deref_instr *
clone_deref_to_region(nir_builder *b, nir_deref_instr *deref, unsigned region)
{
   if (deref->instr.index == region)
      return deref;

   nir_instr *clone = nir_instr_clone(b->shader, &deref->instr);
   nir_deref_instr *new_deref = nir_instr_as_deref(clone);
   if (deref->deref_type != nir_deref_type_var) {
      nir_deref_instr *parent = nir_src_as_deref(deref->parent);
      if (parent) {
         parent = clone_deref_to_region(b, parent, region);
         new_deref->parent = nir_src_for_ssa(&parent->def);
      }
   }
   clone->index = region;
   nir_builder_instr_insert(b, clone);
   return new_deref;
}

/* Before modifying control flow, partition PatchConstantFunc at barriers,
 * rematerialize cross-region derefs, and localize cross-region
 * load_invocation_id uses in reverse order. Returns the barrier count. */
static unsigned
prepare_barrier_regions(nir_function_impl *impl)
{
   nir_rematerialize_derefs_in_use_blocks_impl(impl);
   unsigned num_barriers = assign_barrier_regions(impl);
   if (num_barriers == 0)
      return 0;

   nir_builder b = nir_builder_create(impl);
   nir_foreach_block_reverse(block, impl) {
      nir_foreach_instr_reverse_safe(instr, block) {
         nir_def *def = nir_instr_def(instr);
         if (!def)
            continue;
         unsigned def_region = instr->index;

         if (instr->type == nir_instr_type_deref) {
            nir_deref_instr *deref = nir_instr_as_deref(instr);
            nir_foreach_use_including_if_safe(src, def) {
               unsigned use_region = src_region(src);
               if (use_region == def_region)
                  continue;
               b.cursor = nir_before_src(src);
               nir_deref_instr *cloned = clone_deref_to_region(&b, deref, use_region);
               nir_src_rewrite(src, &cloned->def);
            }
         } else if (instr->type == nir_instr_type_intrinsic &&
                    nir_instr_as_intrinsic(instr)->intrinsic == nir_intrinsic_load_invocation_id) {
            nir_foreach_use_including_if_safe(src, def) {
               unsigned use_region = src_region(src);
               if (use_region == def_region)
                  continue;
               b.cursor = nir_before_src(src);
               nir_def *local_id = nir_load_invocation_id(&b);
               nir_def_instr(local_id)->index = use_region;
               nir_src_rewrite(src, local_id);
            }
            if (list_is_empty(&def->uses))
               nir_instr_remove(instr);
         }
      }
   }
   return num_barriers;
}

static void
spill_def_to_temp(nir_builder *b, nir_function_impl *impl, nir_instr *instr,
                  nir_def *def, unsigned def_region,
                  const struct glsl_type *var_type, unsigned vertices_out)
{
   unsigned slots = def->bit_size == 64 ? 2 : 1;
   nir_variable *vars[NIR_MAX_VEC_COMPONENTS * 2];
   for (unsigned i = 0; i < def->num_components * slots; ++i)
      vars[i] = nir_local_variable_create(impl, var_type, "tcs_spill");

   /* Reload cross-region uses first so the spill store is never rewritten. */
   nir_foreach_use_including_if_safe(src, def) {
      if (src_region(src) == def_region)
         continue;

      b->cursor = nir_before_src(src);
      nir_def *invoc = vertices_out > 1 ? nir_load_invocation_id(b) : NULL;
      nir_def *comps[NIR_MAX_VEC_COMPONENTS];
      for (unsigned c = 0; c < def->num_components; ++c) {
         if (def->bit_size == 64) {
            nir_def *lo = nir_load_deref(b, build_spill_deref(b, vars[c * 2], invoc, vertices_out));
            nir_def *hi = nir_load_deref(b, build_spill_deref(b, vars[c * 2 + 1], invoc, vertices_out));
            comps[c] = nir_pack_64_2x32_split(b, lo, hi);
         } else {
            nir_def *v = nir_load_deref(b, build_spill_deref(b, vars[c], invoc, vertices_out));
            comps[c] = decode_from_u32(b, v, def->bit_size);
         }
      }
      nir_src_rewrite(src, nir_vec(b, comps, def->num_components));
   }

   b->cursor = nir_after_instr_and_phis(instr);
   nir_def *invoc = vertices_out > 1 ? nir_load_invocation_id(b) : NULL;
   for (unsigned c = 0; c < def->num_components; ++c) {
      nir_def *elem = nir_channel(b, def, c);
      if (def->bit_size == 64) {
         nir_def *u = nir_unpack_64_2x32(b, elem);
         for (unsigned k = 0; k < 2; ++k)
            nir_store_deref(b, build_spill_deref(b, vars[c * 2 + k], invoc, vertices_out),
                            nir_channel(b, u, k), 1);
      } else {
         nir_store_deref(b, build_spill_deref(b, vars[c], invoc, vertices_out),
                         encode_to_u32(b, elem), 1);
      }
   }
}

/* Lower cross-region SSA live-outs to per-invocation temporaries before
 * modifying control flow. */
static void
lower_cross_barrier_ssa(nir_function_impl *impl, unsigned vertices_out)
{
   if (prepare_barrier_regions(impl) == 0)
      return;

   const struct glsl_type *var_type = vertices_out > 1 ?
      glsl_array_type(glsl_uint_type(), vertices_out, 0) : glsl_uint_type();

   nir_builder b = nir_builder_create(impl);
   nir_foreach_block_reverse(block, impl) {
      nir_foreach_instr_reverse_safe(instr, block) {
         nir_def *def = nir_instr_def(instr);
         if (!def || instr->type == nir_instr_type_load_const ||
             instr->type == nir_instr_type_undef ||
             instr->type == nir_instr_type_deref)
            continue;

         unsigned def_region = instr->index;
         bool has_cross_region_use = false;
         nir_foreach_use_including_if(src, def) {
            if (src_region(src) != def_region) {
               has_cross_region_use = true;
               break;
            }
         }
         if (has_cross_region_use)
            spill_def_to_temp(&b, impl, instr, def, def_region, var_type, vertices_out);
      }
   }
}

static bool
impl_needs_invocation_loop(nir_function_impl *impl)
{
   nir_foreach_block(block, impl) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
         if (intr->intrinsic == nir_intrinsic_load_invocation_id ||
             is_side_effect_with_dest(intr))
            return true;
      }
   }
   return false;
}

static nir_instr *
find_next_barrier(nir_block *start_block, nir_instr *start_instr)
{
   for (nir_cf_node *node = &start_block->cf_node; node;
        node = nir_cf_node_next(node)) {
      if (node->type != nir_cf_node_block)
         continue;
      nir_block *block = nir_cf_node_as_block(node);
      nir_instr *instr = block == start_block ?
         start_instr : nir_block_first_instr(block);
      for (; instr; instr = nir_instr_next(instr)) {
         if (instr->type == nir_instr_type_intrinsic &&
             is_memory_barrier_tcs_patch(nir_instr_as_intrinsic(instr)))
            return instr;
      }
   }
   return NULL;
}

static void
wrap_region_in_loop(nir_builder *b, nir_variable *loop_var,
                    nir_cursor begin, nir_cursor end)
{
   if (nir_cursors_equal(begin, end))
      return;

   nir_cf_list extracted;
   b->cursor = nir_cf_extract(&extracted, begin, end);

   nir_store_deref(b, nir_build_deref_var(b, loop_var), nir_imm_int(b, 0), 1);
   nir_loop *loop = nir_push_loop(b);
   nir_def *count = nir_load_deref(b, nir_build_deref_var(b, loop_var));
   nir_break_if(b, nir_ige_imm(b, count, b->impl->function->shader->info.tess.tcs_vertices_out));
   nir_cursor body = b->cursor;
   nir_store_deref(b, nir_build_deref_var(b, loop_var), nir_iadd_imm(b, count, 1), 1);
   nir_pop_loop(b, loop);

   nir_cf_reinsert(&extracted, body);

   nir_foreach_block_in_cf_node(block, &loop->cf_node) {
      nir_foreach_instr_safe(instr, block) {
         if (instr->type == nir_instr_type_intrinsic) {
            nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
            if (intr->intrinsic == nir_intrinsic_load_invocation_id) {
               nir_def_rewrite_uses(&intr->def, count);
               nir_instr_remove(instr);
            }
         }
      }
   }
}

static void
wrap_tcs_invocation_loops(nir_shader *nir, nir_function_impl *impl)
{
   /* Uniform PatchConstantFunc: drop barriers and run once without loops. */
   if (!impl_needs_invocation_loop(impl)) {
      nir_foreach_block(block, impl) {
         nir_foreach_instr_safe(instr, block) {
            if (instr->type == nir_instr_type_intrinsic &&
                is_memory_barrier_tcs_patch(nir_instr_as_intrinsic(instr))) {
               assert(block->cf_node.parent->type == nir_cf_node_function);
               nir_instr_remove(instr);
            }
         }
      }
      return;
   }

   unsigned vertices_out = MAX2(nir->info.tess.tcs_vertices_out, 1);
   lower_cross_barrier_ssa(impl, vertices_out);

   nir_builder b = nir_builder_create(impl);
   nir_variable *loop_var =
      nir_local_variable_create(impl, glsl_int_type(), "PatchConstInvocId");
   nir_cursor region_begin = nir_before_impl(impl);
   nir_block *scan_block = nir_start_block(impl);
   nir_instr *scan_instr = nir_block_first_instr(scan_block);

   nir_instr *barrier;
   while ((barrier = find_next_barrier(scan_block, scan_instr))) {
      wrap_region_in_loop(&b, loop_var, region_begin, nir_before_instr(barrier));
      scan_block = barrier->block;
      scan_instr = nir_instr_next(barrier);
      nir_instr_remove(barrier);
      region_begin = scan_instr ? nir_before_instr(scan_instr) :
                                  nir_after_block_before_jump(scan_block);
   }
   wrap_region_in_loop(&b, loop_var, region_begin,
                       nir_after_block_before_jump(nir_impl_last_block(impl)));

   /* Keep constants and undefs in the prologue block outside all loops. */
   nir_foreach_block(block, impl) {
      if (block == nir_start_block(impl))
         continue;
      nir_foreach_instr_safe(instr, block) {
         if (instr->type == nir_instr_type_load_const ||
             instr->type == nir_instr_type_undef)
            nir_instr_move(nir_before_impl(impl), instr);
      }
   }
}

/* In HLSL/DXIL, the hull (tesselation control) shader is split into two:
 * 1. The main hull shader, which runs once per output control point.
 * 2. A patch constant function, which runs once overall.
 * In GLSL/NIR, these are combined. Each invocation must write to the output
 * array with a constant gl_InvocationID, which is (apparently) lowered to an
 * if/else ladder in nir. Each invocation must write the same value to patch
 * constants - or else undefined behavior strikes. NIR uses store_output to
 * write the patch constants, and store_per_vertex_output to write the control
 * point values.
 * 
 * We clone the NIR function to produce 2: one with the store_output intrinsics
 * removed, which becomes the main shader (only writes control points), and one
 * with everything that doesn't contribute to store_output removed, which becomes
 * the patch constant function.
 * 
 * For the patch constant function, if the expressions rely on gl_InvocationID,
 * then we need to run the resulting logic in a loop, using the loop counter to
 * replace gl_InvocationID. This loop can be terminated when a barrier is hit. If
 * gl_InvocationID is used again after the barrier, then another loop needs to begin.
 */
bool
dxil_nir_split_tess_ctrl(nir_shader *nir, nir_function **patch_const_func)
{
   assert(nir->info.stage == MESA_SHADER_TESS_CTRL);
   assert(exec_list_length(&nir->functions) == 1);
   nir_function_impl *entrypoint = nir_shader_get_entrypoint(nir);

   struct set *patch_instrs = collect_patch_function_instrs(entrypoint);

   *patch_const_func = nir_function_create(nir, "PatchConstantFunc");
   nir_function_impl *patch_const_func_impl = nir_function_impl_clone(nir, entrypoint);
   nir_function_set_impl(*patch_const_func, patch_const_func_impl);

   remove_hs_intrinsics(entrypoint);
   prune_patch_function_to_intrinsic_and_srcs(patch_const_func_impl);

   /* Kill dead references to the invocation ID from the patch const func so we don't
    * insert unnecessarily loops, and drop side-effecting intrinsics (e.g. atomics)
    * from main once their results only fed patch constants now computed in PCF.
    */
   bool progress;
   do {
      progress = false;
      progress |= nir_opt_dead_cf(nir);
      progress |= nir_opt_dce(nir);
      progress |= remove_duplicate_patch_side_effects(entrypoint, patch_instrs);
   } while (progress);

   _mesa_set_destroy(patch_instrs, NULL);

   wrap_tcs_invocation_loops(nir, patch_const_func_impl);

   nir_progress(true, patch_const_func_impl, nir_metadata_none);
   nir_progress(true, entrypoint, nir_metadata_none);
   return true;
}

struct remove_tess_level_accesses_data {
   unsigned location;
   unsigned size;
};

static bool
remove_tess_level_accesses(nir_builder *b, nir_instr *instr, void *_data)
{
   struct remove_tess_level_accesses_data *data = _data;
   if (instr->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
   if (intr->intrinsic != nir_intrinsic_store_output &&
       intr->intrinsic != nir_intrinsic_load_input)
      return false;

   nir_io_semantics io = nir_intrinsic_io_semantics(intr);
   if (io.location != data->location)
      return false;

   if (nir_intrinsic_component(intr) < data->size)
      return false;

   if (intr->intrinsic == nir_intrinsic_store_output) {
      assert(nir_src_num_components(intr->src[0]) == 1);
      nir_instr_remove(instr);
   } else {
      b->cursor = nir_after_instr(instr);
      assert(intr->def.num_components == 1);
      nir_def_rewrite_uses(&intr->def, nir_undef(b, 1, intr->def.bit_size));
   }
   return true;
}

/* Update the types of the tess level variables and remove writes to removed components.
 * GL always has a 4-component outer tess level and 2-component inner, while D3D requires
 * the number of components to vary based on the primitive mode.
 * The 4 and 2 is for quads, while triangles are 3 and 1, and lines are 2 and 0.
 */
bool
dxil_nir_fixup_tess_level_for_domain(nir_shader *nir)
{
   bool progress = false;
   if (nir->info.tess._primitive_mode != TESS_PRIMITIVE_QUADS) {
      nir_foreach_variable_with_modes_safe(var, nir, nir_var_shader_out | nir_var_shader_in) {
         unsigned new_array_size = 4;
         unsigned old_array_size = glsl_array_size(var->type);
         if (var->data.location == VARYING_SLOT_TESS_LEVEL_OUTER) {
            new_array_size = nir->info.tess._primitive_mode == TESS_PRIMITIVE_TRIANGLES ? 3 : 2;
            assert(var->data.compact && (old_array_size == 4 || old_array_size == new_array_size));
         } else if (var->data.location == VARYING_SLOT_TESS_LEVEL_INNER) {
            new_array_size = nir->info.tess._primitive_mode == TESS_PRIMITIVE_TRIANGLES ? 1 : 0;
            assert(var->data.compact && (old_array_size == 2 || old_array_size == new_array_size));
         } else
            continue;

         if (new_array_size == old_array_size)
            continue;

         progress = true;
         if (new_array_size)
            var->type = glsl_array_type(glsl_float_type(), new_array_size, 0);
         else
            exec_node_remove(&var->node);

         struct remove_tess_level_accesses_data pass_data = {
            .location = var->data.location,
            .size = new_array_size
         };

         nir_shader_instructions_pass(nir, remove_tess_level_accesses,
            nir_metadata_control_flow, &pass_data);
      }
   }
   return progress;
}

static bool
tcs_update_deref_input_types(nir_builder *b, nir_instr *instr, void *data)
{
   if (instr->type != nir_instr_type_deref)
      return false;

   nir_deref_instr *deref = nir_instr_as_deref(instr);
   if (deref->deref_type != nir_deref_type_var)
      return false;

   nir_variable *var = deref->var;
   deref->type = var->type;
   return true;
}

bool
dxil_nir_set_tcs_patches_in(nir_shader *nir, unsigned num_control_points)
{
   bool progress = false;
   nir_foreach_variable_with_modes(var, nir, nir_var_shader_in) {
      if (nir_is_arrayed_io(var, MESA_SHADER_TESS_CTRL)) {
         var->type = glsl_array_type(glsl_get_array_element(var->type), num_control_points, 0);
         progress = true;
      }
   }

   if (progress)
      nir_shader_instructions_pass(nir, tcs_update_deref_input_types, nir_metadata_all, NULL);

   return progress;
}
