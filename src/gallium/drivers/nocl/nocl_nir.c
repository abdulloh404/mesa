/*
 * Copyright © 2022 Collabora, Ltd.
 * Copyright © 2025 Karol Herbst
 *
 * SPDX-License-Identifier: MIT
 */

#include "nocl_private.h"

#include "nir.h"
#include "nir_builder.h"

static void
push_block(nir_builder *b, nir_block *block)
{
   assert(nir_cursors_equal(b->cursor, nir_after_impl(b->impl)));
   block->cf_node.parent = &b->impl->cf_node;
   exec_list_push_tail(&b->impl->body, &block->cf_node.node);
   b->cursor = nir_after_block(block);
}

enum scope_type {
   SCOPE_TYPE_SHADER,
   SCOPE_TYPE_IF_MERGE,
   SCOPE_TYPE_LOOP_BREAK,
   SCOPE_TYPE_LOOP_CONT,
};

struct scope {
   enum scope_type type;

   struct scope *parent;
   uint32_t depth;

   nir_block *merge;
   nir_def *bar;

   uint32_t escapes;
};

static struct scope
push_scope(nir_builder *b,
           enum scope_type scope_type,
           struct scope *parent,
           nir_block *merge_block)
{
   struct scope scope = {
      .type = scope_type,
      .parent = parent,
      .depth = parent->depth + 1,
      .merge = merge_block,
   };

   return scope;
}

static void
pop_scope(nir_builder *b, nir_def *esc_reg, struct scope scope)
{
   if (scope.bar == NULL)
      return;

   if (scope.escapes > 0) {
      /* Find the nearest scope with a sync. */
      nir_block *parent_merge = b->impl->end_block;
      for (struct scope *p = scope.parent; p != NULL; p = p->parent) {
         if (p->bar != NULL) {
            parent_merge = p->merge;
            break;
         }
      }

      /* No escape is ~0, halt is 0, and we choose outer scope indices such
       * that outer scopes always have lower indices than inner scopes.
       */
      nir_def *esc = nir_ult_imm(b, nir_load_reg(b, esc_reg), scope.depth);

      /* We have to put the escape in its own block to avoid critical edges.
       * If we just did goto_if, we would end up with multiple successors,
       * including a jump to the parent's merge block which has multiple
       * predecessors.
       */
      nir_block *esc_block = nir_block_create(b->impl);
      nir_block *next_block = nir_block_create(b->impl);
      nir_goto_if(b, esc_block, esc, next_block);
      push_block(b, esc_block);
      nir_goto(b, parent_merge);
      push_block(b, next_block);
   }
}

static enum scope_type
jump_target_scope_type(nir_jump_type jump_type)
{
   switch (jump_type) {
   case nir_jump_break:    return SCOPE_TYPE_LOOP_BREAK;
   case nir_jump_continue: return SCOPE_TYPE_LOOP_CONT;
   default:
      UNREACHABLE("Unknown jump type");
   }
}

static void
break_scopes(nir_builder *b, nir_def *esc_reg,
             struct scope *current_scope,
             nir_jump_type jump_type)
{
   nir_block *first_sync = NULL;
   uint32_t target_depth = UINT32_MAX;
   enum scope_type target_scope_type = jump_target_scope_type(jump_type);
   for (struct scope *scope = current_scope; scope; scope = scope->parent) {
      if (first_sync == NULL && scope->bar != NULL)
         first_sync = scope->merge;

      if (scope->type == target_scope_type) {
         if (first_sync == NULL) {
            first_sync = scope->merge;
         } else {
            /* In order for our cascade to work, we need to have the invariant
             * that anything which escapes any scope with a warp sync needs to
             * target a scope with a warp sync.
             */
            assert(scope->bar != NULL);
         }
         target_depth = scope->depth;
         break;
      } else {
         scope->escapes++;
      }
   }
   assert(target_depth < UINT32_MAX);

   nir_store_reg(b, nir_imm_int(b, target_depth), esc_reg);
   nir_goto(b, first_sync);
}

static void
normal_exit(nir_builder *b, nir_def *esc_reg, nir_block *merge_block)
{
   assert(nir_cursors_equal(b->cursor, nir_after_impl(b->impl)));
   nir_block *block = nir_cursor_current_block(b->cursor);

   if (!nir_block_ends_in_jump(block)) {
      nir_store_reg(b, nir_imm_int(b, ~0), esc_reg);
      nir_goto(b, merge_block);
   }
}

/* This is a heuristic for what instructions are allowed before we sync.
 * Annoyingly, we've gotten rid of phis so it's not as simple as "is it a
 * phi?".
 */
static bool
instr_is_allowed_before_sync(nir_instr *instr)
{
   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      /* We could probably allow more ALU as long as it doesn't contain
       * derivatives but let's be conservative and only allow mov for now.
       */
      return alu->op == nir_op_mov;
   }

   case nir_instr_type_intrinsic: {
      nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
      return intrin->intrinsic == nir_intrinsic_load_reg ||
             intrin->intrinsic == nir_intrinsic_store_reg;
   }

   default:
      return false;
   }
}

/** Returns true if our successor will sync for us
 *
 * This is a bit of a heuristic
 */
static bool
parent_scope_will_sync(nir_cf_node *node, struct scope *parent_scope)
{
   /* First search forward to see if there's anything non-trivial after this
    * node within the parent scope.
    */
   nir_block *block = nir_cf_node_as_block(nir_cf_node_next(node));
   nir_foreach_instr(instr, block) {
      if (!instr_is_allowed_before_sync(instr))
         return false;
   }

   /* There's another loop or if following and we didn't find a sync */
   if (nir_cf_node_next(&block->cf_node))
      return false;

   /* See if the parent scope will sync for us. */
   if (parent_scope->bar != NULL)
      return true;

   switch (parent_scope->type) {
   case SCOPE_TYPE_SHADER:
      return true;

   case SCOPE_TYPE_IF_MERGE:
      return parent_scope_will_sync(block->cf_node.parent,
                                    parent_scope->parent);

   case SCOPE_TYPE_LOOP_CONT:
      /* In this case, the loop doesn't have a sync of its own so we're
       * expected to be uniform before we hit the continue.
       */
      return false;

   case SCOPE_TYPE_LOOP_BREAK:
      UNREACHABLE("Loops must have a continue scope");

   default:
      UNREACHABLE("Unknown scope type");
   }
}

static bool
block_is_merge(const nir_block *block)
{
   /* If it's unreachable, there is no merge */
   if (block->imm_dom == NULL)
      return false;

   unsigned num_preds = 0;
   nir_foreach_pred(pred, block) {
      /* We don't care about unreachable blocks */
      if (pred->imm_dom == NULL)
         continue;

      num_preds++;
   }

   return num_preds > 1;
}

static void
lower_cf_list(nir_builder *b, nir_def *esc_reg, struct scope *parent_scope,
              struct exec_list *cf_list)
{
   foreach_list_typed_safe(nir_cf_node, node, node, cf_list) {
      switch (node->type) {
      case nir_cf_node_block: {
         nir_block *block = nir_cf_node_as_block(node);
         if (exec_list_is_empty(&block->instr_list))
            break;

         nir_cursor start = nir_before_block(block);
         nir_cursor end = nir_after_block(block);

         nir_jump_instr *jump = NULL;
         nir_instr *last_instr = nir_block_last_instr(block);
         if (last_instr->type == nir_instr_type_jump) {
            jump = nir_instr_as_jump(last_instr);
            end = nir_before_instr(&jump->instr);
         }

         nir_cf_list instrs;
         nir_cf_extract(&instrs, start, end);
         b->cursor = nir_cf_reinsert(&instrs, b->cursor);

         if (jump != NULL) {
            if (jump->type == nir_jump_halt) {
               /* Halt instructions map to OpExit on NVIDIA hardware and
                * exited lanes never block a bsync.
                */
               nir_instr_remove(&jump->instr);
               nir_builder_instr_insert(b, &jump->instr);
            } else {
               /* Everything else needs a break cascade */
               break_scopes(b, esc_reg, parent_scope, jump->type);
            }
         }
         break;
      }

      case nir_cf_node_if: {
         nir_if *nif = nir_cf_node_as_if(node);

         nir_def *cond = nif->condition.ssa;
         nir_instr_clear_src(NULL, &nif->condition);

         nir_block *then_block = nir_block_create(b->impl);
         nir_block *else_block = nir_block_create(b->impl);
         nir_block *merge_block = nir_block_create(b->impl);

         struct scope scope = push_scope(b, SCOPE_TYPE_IF_MERGE,
                                         parent_scope, merge_block);

         nir_goto_if(b, then_block, cond, else_block);

         push_block(b, then_block);
         lower_cf_list(b, esc_reg, &scope, &nif->then_list);
         normal_exit(b, esc_reg, merge_block);

         push_block(b, else_block);
         lower_cf_list(b, esc_reg, &scope, &nif->else_list);
         normal_exit(b, esc_reg, merge_block);

         push_block(b, merge_block);
         pop_scope(b, esc_reg, scope);

         break;
      }

      case nir_cf_node_loop: {
         nir_loop *loop = nir_cf_node_as_loop(node);

         nir_block *head_block = nir_block_create(b->impl);
         nir_block *break_block = nir_block_create(b->impl);
         nir_block *cont_block = nir_block_create(b->impl);

         /* TODO: We can potentially avoid the break sync for loops when the
          * parent scope syncs for us.  However, we still need to handle the
          * continue clause cascading to the break.  If there is a
          * nir_jump_halt involved, then we have a real cascade where it needs
          * to then jump to the next scope.  Getting all these cases right
          * while avoiding an extra sync for the loop break is tricky at best.
          */
         struct scope break_scope = push_scope(b, SCOPE_TYPE_LOOP_BREAK,
                                               parent_scope,
                                               break_block);

         nir_goto(b, head_block);
         push_block(b, head_block);

         struct scope cont_scope = push_scope(b, SCOPE_TYPE_LOOP_CONT,
                                              &break_scope,
                                              cont_block);

         lower_cf_list(b, esc_reg, &cont_scope, &loop->body);
         normal_exit(b, esc_reg, cont_block);

         push_block(b, cont_block);

         pop_scope(b, esc_reg, cont_scope);

         lower_cf_list(b, esc_reg, &break_scope, &loop->continue_list);

         nir_goto(b, head_block);
         push_block(b, break_block);

         pop_scope(b, esc_reg, break_scope);

         break;
      }

      default:
         UNREACHABLE("Unknown CF node type");
      }
   }
}

static bool
lower_cf_func(nir_function *func)
{
   if (func->impl == NULL)
      return false;

   if (exec_list_is_singular(&func->impl->body)) {
      return nir_no_progress(func->impl);
   }

   nir_function_impl *old_impl = func->impl;

   /* We use this in block_is_merge() */
   nir_metadata_require(old_impl, nir_metadata_dominance | nir_metadata_divergence);

   /* First, we temporarily get rid of SSA.  This will make all our block
    * motion way easier.  Ask the pass to place reg writes directly in the
    * immediate predecessors of the phis instead of trying to be clever.
    * This will ensure that we never get a write to a uniform register from
    * non-uniform control flow and makes our divergence reconstruction for
    * phis more reliable.
    */
   nir_foreach_block(block, old_impl)
      nir_lower_phis_to_regs_block(block, true);

   /* We create a whole new nir_function_impl and copy the contents over */
   func->impl = NULL;
   nir_function_impl *new_impl = nir_function_impl_create(func);
   new_impl->structured = false;

   /* We copy defs from the old impl */
   new_impl->ssa_alloc = old_impl->ssa_alloc;

   nir_builder b = nir_builder_at(nir_before_impl(new_impl));
   nir_def *esc_reg = nir_decl_reg(&b, 1, 32, 0);

   /* Having a function scope makes everything easier */
   struct scope scope = {
      .type = SCOPE_TYPE_SHADER,
      .merge = new_impl->end_block,
   };
   lower_cf_list(&b, esc_reg, &scope, &old_impl->body);
   normal_exit(&b, esc_reg, new_impl->end_block);

   /* Now sort by reverse PDFS and restore SSA
    *
    * Note: Since we created a new nir_function_impl, there is no metadata,
    * dirty or otherwise, so we have no need to call nir_progress().
    */
   nir_sort_unstructured_blocks(new_impl);

   return true;
}

/* Copied from nak_nir_lower_cf.c but without divergency or barriers */
bool
nocl_nir_lower_cf(struct nir_shader *nir)
{
   bool progress = false;

   nir_foreach_function(func, nir) {
      if (lower_cf_func(func))
         progress = true;
   }

   return progress;
}

nir_shader_compiler_options *
nocl_get_nir_options(struct nocl_screen *nocl)
{
   nir_shader_compiler_options *nir_options = ralloc(nocl, nir_shader_compiler_options);
   *nir_options = (nir_shader_compiler_options) {
      // TODO:
      // .has_bit_test = nocl->ptx >= 60,
      // .has_bitfield_select = nocl->ptx >= 43,
      // .has_f2i32_rtne = true,
      // .has_uclz = true,
      // .has_dot_2x16 = true,
      // .has_fneo_fcmpu = true,
      // .has_fused_comp_and_csel = true,
      // .has_pack_32_4x8 = true,
      // .has_shfr32 = true,
      // .has_ldexp = false,

      .float_mul_add32 = nir_float_muladd_support_has_ffma | nir_float_muladd_support_fuse,
      .has_fsub = true,
      .has_imul24 = true,
      .has_imad32 = true,
      .has_isub = true,
      .has_rotate32 = nocl->sm >= 32,
      .has_sdot_4x8 = nocl->sm >= 61,
      .has_sudot_4x8 = nocl->sm >= 61,
      .has_udot_4x8 = nocl->sm >= 61,
      .has_umul24 = true,
      .has_umad24 = true,
      .lower_hadd = true,
      .lower_find_lsb = true,
      .lower_flrp16 = true,
      .lower_flrp32 = true,
      .lower_flrp64 = true,
      .lower_fisnormal = true,
      .lower_fsat = true,
      .lower_fsign = true,
      .lower_int64_options =
         /* _technically PTX supports it, but it fails to compile with vector sources...
          * The hardware doesn't have an idiv anyway. */
         nir_lower_divmod64 |
         nir_lower_iadd_sat64 |
         nir_lower_imul64 |
         nir_lower_scan_reduce_bitwise64 |
         nir_lower_scan_reduce_iadd64 |
         nir_lower_subgroup_shuffle64 |
         (nocl->sm < 70 ? nir_lower_vote_ieq64 : 0),
      .lower_insert_byte = true,
      .lower_insert_word = true,
      .lower_isign = true,
      .lower_uadd_sat = true,
      .lower_usub_sat = true,
      .max_unroll_iterations = 32,
      .support_16bit_alu = true,
   };

   return nir_options;
}

static uint8_t
alu_width_cb(const nir_instr *instr, const void *)
{
   return 1;
}

static unsigned
lower_bit_size_callback(const nir_instr *instr, void *data)
{
   const struct nocl_screen *nocl = data;

   switch (instr->type) {
   case nir_instr_type_alu: {
      nir_alu_instr *alu = nir_instr_as_alu(instr);
      unsigned dest_bit_size = alu->def.bit_size;
      unsigned src0_bit_size = alu->src[0].src.ssa->bit_size;
      switch (alu->op) {
      case nir_op_extract_i8:
      case nir_op_extract_i16:
      case nir_op_extract_u8:
      case nir_op_extract_u16:
      case nir_op_bitfield_reverse:
         if (dest_bit_size < 32)
            return 32;
         return 0;
      case nir_op_bcsel:
         if (dest_bit_size < 16)
            return 16;
         return 0;

      case nir_op_bit_count:
      case nir_op_bitfield_insert:
      case nir_op_fdiv:
      case nir_op_frsq:
      case nir_op_fsqrt:
      case nir_op_iadd_sat:
      case nir_op_ibitfield_extract:
      case nir_op_isub_sat:
      case nir_op_ubitfield_extract:
      case nir_op_ufind_msb:
         if (src0_bit_size < 32)
            return 32;
         return 0;

      case nir_op_iabs:
      case nir_op_iadd:
      case nir_op_iand:
      case nir_op_idiv:
      case nir_op_ieq:
      case nir_op_ige:
      case nir_op_ilt:
      case nir_op_imad:
      case nir_op_imax:
      case nir_op_imin:
      case nir_op_imul:
      case nir_op_imul_high:
      case nir_op_ine:
      case nir_op_ineg:
      case nir_op_inot:
      case nir_op_ior:
      case nir_op_irem:
      case nir_op_ishl:
      case nir_op_ishr:
      case nir_op_isub:
      case nir_op_ixor:
      case nir_op_udiv:
      case nir_op_uge:
      case nir_op_ult:
      case nir_op_umax:
      case nir_op_umin:
      case nir_op_umod:
      case nir_op_umul_high:
      case nir_op_ushr:
         if (src0_bit_size == 8)
            return 16;
         return 0;

      case nir_op_fmax:
      case nir_op_fmin:
         if (src0_bit_size == 16 && nocl->sm < 80)
            return 32;
         return 0;

      case nir_op_feq:
      case nir_op_fequ:
      case nir_op_fge:
      case nir_op_fgeu:
      case nir_op_flt:
      case nir_op_fltu:
      case nir_op_fneo:
      case nir_op_fneu:
         if (src0_bit_size == 16 && nocl->sm < 53)
            return 32;
         return 0;
      default:
         return 0;
      }
   }

   case nir_instr_type_intrinsic: {
      nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
      switch (intrin->intrinsic) {
      case nir_intrinsic_read_invocation:
      case nir_intrinsic_reduce:
      case nir_intrinsic_shuffle:
      case nir_intrinsic_shuffle_down:
      case nir_intrinsic_shuffle_up:
      case nir_intrinsic_shuffle_xor:
         if (intrin->def.bit_size < 32)
            return 32;
         return 0;
      default:
         return 0;
      }
   }

   default:
      return 0;
   }
}

static bool
lower_subgroups_filter(const nir_intrinsic_instr *intrin, const void *data)
{
   const struct nocl_screen *nocl = data;
   if (intrin->def.num_components > 1)
      return true;

   switch (intrin->intrinsic) {
   case nir_intrinsic_ballot_bit_count_reduce:
   case nir_intrinsic_ballot_bit_count_exclusive:
   case nir_intrinsic_ballot_bit_count_inclusive:
   case nir_intrinsic_ballot_bitfield_extract:
   case nir_intrinsic_ballot_find_lsb:
   case nir_intrinsic_ballot_find_msb:
   case nir_intrinsic_exclusive_scan:
   case nir_intrinsic_first_invocation:
   case nir_intrinsic_inclusive_scan:
   case nir_intrinsic_inverse_ballot:
   case nir_intrinsic_load_subgroup_size:
   case nir_intrinsic_quad_vote_all:
   case nir_intrinsic_quad_vote_any:
   case nir_intrinsic_read_first_invocation:
   case nir_intrinsic_rotate:
   case nir_intrinsic_vote_feq:
   /* TODO: exists on SM90+ */
   case nir_intrinsic_elect:
      return true;
   case nir_intrinsic_vote_ieq:
      return nocl->sm < 70;
   case nir_intrinsic_reduce: {
      if (nocl->sm < 80)
         return true;
      unsigned cluster_size = nir_intrinsic_cluster_size(intrin);
      if (cluster_size != 0 && cluster_size != 32)
         return true;

      switch (nir_intrinsic_reduction_op(intrin)) {
      case nir_op_fadd:
      case nir_op_fmax:
      case nir_op_fmin:
      case nir_op_fmul:
      case nir_op_imul:
         return true;
      case nir_op_imax:
      case nir_op_imin:
      case nir_op_umax:
      case nir_op_umin:
         return intrin->def.bit_size == 64;
      default:
         /* nir_lower_int64 will handle some of it for us */
         return false;
      }
   }
   case nir_intrinsic_read_invocation:
   case nir_intrinsic_shuffle:
   case nir_intrinsic_shuffle_down:
   case nir_intrinsic_shuffle_up:
   case nir_intrinsic_shuffle_xor:
      return intrin->def.bit_size > 32;
   default:
      return false;
   }
}

static nir_mem_access_size_align
lower_mem_access_bit_sizes_cb(nir_intrinsic_op intrin,
                              uint8_t bytes,
                              uint8_t bit_size,
                              uint32_t align,
                              uint32_t align_offset,
                              bool offset_is_const,
                              enum gl_access_qualifier,
                              const void *cb_data)
{
   align = nir_combined_align(align, align_offset);
   bytes = MIN2(MIN2(bytes, align), 16);
   bit_size = MIN2(bit_size, bytes * 8);

   unsigned num_components = MIN2(bytes / (bit_size / 8), 4);
   if (num_components == 3)
      num_components = 2;

   return (nir_mem_access_size_align) {
      .bit_size = bit_size,
      .num_components = num_components,
      .align = align,
      .shift = nir_mem_access_shift_method_scalar,
   };
}

static bool
lower_alu_vec_srcs(nir_builder *b, nir_alu_instr *alu, void *_data)
{
   const nir_op_info *info = &nir_op_infos[alu->op];

   bool changed = false;
   b->cursor = nir_before_instr(&alu->instr);
   for (int i = 0; i < info->num_inputs; i++) {
      if (info->input_sizes[i])
         continue;

      /* We lower everything that is bigger than vec4 _and_ 128 bits */
      nir_def *src_ssa = alu->src[i].src.ssa;
      if (src_ssa->bit_size * src_ssa->num_components <= 128 && src_ssa->num_components <= 4)
         continue;

      changed = true;
      nir_def *comps[NIR_MAX_VEC_COMPONENTS];
      for (int c = 0; c < alu->def.num_components; c++) {
         unsigned swizzle = alu->src[i].swizzle[c];
         alu->src[i].swizzle[c] = c;

         nir_const_value *const_val = nir_src_as_const_value(alu->src[i].src);
         if (const_val) {
            comps[c] = nir_build_imm(b, 1, alu->src[i].src.ssa->bit_size, &const_val[swizzle]);
         } else {
            comps[c] = nir_swizzle(b, alu->src[i].src.ssa, &swizzle, 1);
         }
      }
      nir_def *src = nir_vec(b, comps, alu->def.num_components);
      nir_src_rewrite(&alu->src[i].src, src);
   }

   return changed;
}

/* copied from nir_lower_alu_vec8_16_srcs */
static bool
nir_lower_alu_vec_srcs(nir_shader *shader)
{
   return nir_shader_alu_pass(shader, lower_alu_vec_srcs,
                              nir_metadata_control_flow,
                              NULL);
}

void
nocl_finalize_nir(struct pipe_screen *pscreen, struct nir_shader *nir, bool optimize)
{
   struct nocl_screen *nocl = nocl_screen(pscreen);
   nir->info.max_subgroup_size = nocl->base.caps.shader_subgroup_size;
   nir->info.min_subgroup_size = nocl->base.caps.shader_subgroup_size;
   nir->info.api_subgroup_size = nocl->base.caps.shader_subgroup_size;

   struct nir_lower_compute_system_values_options sysval_options = {
      .lower_local_invocation_index = true,
      .lower_num_subgroups = true,
      .lower_subgroup_id = true,
   };

   struct nir_lower_mem_access_bit_sizes_options mem_access_bit_sizes_options = {
      .callback = lower_mem_access_bit_sizes_cb,
      .cb_data = nocl,
      .modes = nir_var_all,
   };

   struct nir_lower_subgroups_options subgroup_options = {
      .ballot_bit_size = 32,
      .ballot_components = 1,
      .subgroup_size = 32,
      .lower_elect = true,
      .lower_first_invocation_to_ballot = true,
      .lower_inverse_ballot = true,
      .lower_quad_vote = true,
      .lower_read_first_invocation = true,
      .lower_reduce = true,
      .lower_rotate_to_shuffle = true,
      .lower_shuffle_to_32bit = true,
      .lower_to_scalar = true,
      .lower_vote_feq = true,
      .lower_vote_ieq = nocl->sm < 70,
      .filter = lower_subgroups_filter,
      .filter_data = nocl,
   };

   NIR_PASS(_, nir, nir_lower_compute_system_values, &sysval_options);

   /* TODO: keeping 8 bit vectors would help a bit... */
   NIR_PASS(_, nir, nir_lower_all_phis_to_scalar);
   NIR_PASS(_, nir, nir_lower_subgroups, &subgroup_options);

   bool progress;
   do {
      progress = false;
      NIR_PASS(progress, nir, nir_opt_shrink_vectors, true);
      NIR_PASS(progress, nir, nir_lower_mem_access_bit_sizes, &mem_access_bit_sizes_options);
      NIR_PASS(progress, nir, nir_lower_alu_width, alu_width_cb, nocl);
      NIR_PASS(progress, nir, nir_lower_alu_vec_srcs);
      NIR_PASS(progress, nir, nir_lower_flrp, 16 | 32 | 64, false);
      NIR_PASS(progress, nir, nir_opt_algebraic);
      NIR_PASS(progress, nir, nir_opt_constant_folding);
      NIR_PASS(progress, nir, nir_opt_copy_prop);
      NIR_PASS(progress, nir, nir_opt_dce);
      NIR_PASS(progress, nir, nir_opt_cse);
   } while (progress);

   do {
      progress = false;
      NIR_PASS(progress, nir, nir_lower_bit_size, lower_bit_size_callback, nocl);
      NIR_PASS(progress, nir, nir_opt_algebraic_late);
      NIR_PASS(progress, nir, nocl_nir_opt_algebraic_late, nocl);
      if (progress) {
         NIR_PASS(_, nir, nir_opt_constant_folding);
         NIR_PASS(_, nir, nir_opt_copy_prop);
         NIR_PASS(_, nir, nir_opt_dce);
         NIR_PASS(_, nir, nir_opt_cse);
      }
   } while (progress);

   /* Run only once */
   NIR_PASS(progress, nir, nocl_nir_lower_algebraic_late, nocl);
   if (progress) {
      NIR_PASS(_, nir, nir_opt_constant_folding);
   }

   /* After nir_opt_constant_folding */
   NIR_PASS(_, nir, nir_lower_load_const_to_scalar);
   NIR_PASS(_, nir, nir_opt_dce);
}
