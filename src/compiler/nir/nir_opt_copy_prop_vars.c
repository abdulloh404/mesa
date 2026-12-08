/*
 * Copyright © 2016 Intel Corporation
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
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#include "nir.h"
#include "nir_builder.h"
#include "nir_deref.h"

#include "util/bitscan.h"
#include "util/list.h"
#include "util/u_dynarray.h"

static const bool debug = false;

/**
 * Variable-based copy propagation
 *
 * Normally, NIR trusts in SSA form for most of its copy-propagation needs.
 * However, there are cases, especially when dealing with indirects, where SSA
 * won't help you.  This pass is for those times.  Specifically, it handles
 * the following things that the rest of NIR can't:
 *
 *  1) Copy-propagation on variables that have indirect access.  This includes
 *     propagating from indirect stores into indirect loads.
 *
 *  2) Removal of redundant load_deref intrinsics.  We can't trust regular CSE
 *     to do this because it isn't aware of variable writes that may alias the
 *     value and make the former load invalid.
 *
 * The first walk records memory operations in block order. It places a barrier
 * for the writes in an if at its merge, and for the writes in a loop at its
 * preheader, since those writes can reach the next iteration. The second walk
 * propagates copies in each block. Each if arm or loop body inherits the
 * available copies and discards its local changes on exit.
 *
 * Removal of dead writes to variables is handled by another pass.
 */

/* Unresolved pointers and mutually aliasing variables share these buckets.
 * Distinct roots can alias, but neither can contain the other.
 */
#define NUM_ALIAS_BUCKETS 64

struct bucket {
   struct list_head entries, sources;
};

/* At scope exit, discard its live entries and restore the inherited
 * entries invalidated by its writes.
 */
struct copy_scope {
   struct list_head owned;
   struct copy_entry *expired;
   uint64_t alias_buckets_used;
   bool may_have_copies; /* May stay set after the last copy is removed. */
};

struct var_info {
   /* These remain valid throughout the pass. */
   nir_variable *var;
   int first_access; /* First event that accesses this variable. */

   /* assign_buckets() replaces gather with buckets for each variable. */
   union {
      struct {
         unsigned element_accesses;
         bool has_unindexed_copy;
      } gather;

      struct {
         /* Zero selects the shared alias buckets. A dedicated range starts with
          * the indirect bucket and continues with the element buckets.
          */
         unsigned first;
         unsigned num_elements;
      } buckets;
   };
};

/* A barrier invalidates its modes and the writes in [begin, last_write].
 * A write link of -1 ends the chain.
 */
struct write_range {
   int begin, last_write;
   nir_variable_mode modes;
};

enum event_type {
   event_load,
   event_store,
   event_copy,
   event_kill,
   event_barrier,
};

struct event {
   enum event_type type;
   unsigned block;
   union {
      struct {
         nir_intrinsic_instr *intrin;
         unsigned var_index;
         int previous_write;
      };
      struct write_range writes;
   };
};

/* Every live copy is linked from its destination's bucket. A deref-valued
 * copy is also linked from its source, so a write at either end removes it.
 */
struct copy_entry {
   nir_deref_instr *dst;
   struct bucket *dst_bucket;
   struct copy_scope *owner;
   struct list_head owned_link;
   union {
      struct list_head dst_link;
      struct copy_entry *next; /* Used while expired or on the free list. */
   };
   nir_deref_instr *src_deref; /* NULL for SSA values. */
   union {
      nir_scalar ssa[NIR_MAX_VEC_COMPONENTS];
      struct {
         enum gl_access_qualifier src_access;
         struct bucket *src_bucket;
         struct list_head src_link;
      };
   };
};

struct copy_prop_var_state {
   linear_ctx *lin_ctx;
   struct copy_scope *scope;
   nir_builder b;

   /* Memory operations and barriers in program order. */
   struct util_dynarray events;
   const struct event *next_event;

   struct util_dynarray vars;
   nir_variable_mode cast_modes;
   nir_variable_mode indirect_copy_modes;
   /* Shared alias buckets and cast-reachable variables precede this index. */
   unsigned end_cast_buckets;
   unsigned end_barrier_bucket;
   struct bucket *buckets;
   struct copy_entry *free_entries;
   unsigned num_buckets;

   bool progress;
};

static void
set_ssa_components(struct copy_entry *entry, nir_def *def, unsigned first, unsigned write_mask)
{
   assert(!entry->src_deref);
   u_foreach_bit(i, write_mask)
      entry->ssa[first + i] = nir_get_scalar(def, i);
}

static nir_component_mask_t
redundant_store_mask(const struct copy_entry *entry, nir_intrinsic_instr *intrin)
{
   assert(intrin->intrinsic == nir_intrinsic_store_deref);
   nir_component_mask_t write_mask = nir_intrinsic_write_mask(intrin);
   nir_component_mask_t equals_mask = 0;

   if (!entry || entry->src_deref)
      return 0;

   u_foreach_bit(i, write_mask) {
      nir_scalar src = nir_scalar_resolved(intrin->src[1].ssa, i);
      if (nir_scalar_equal(entry->ssa[i], src))
         equals_mask |= 1 << i;
   }

   return equals_mask;
}

/* Split the first level of a struct or array into independently addressable
 * elements. A vector and its components must stay together. Pointer
 * arithmetic and casts can reach outside the selected element.
 */
static nir_deref_instr *
deref_root(nir_deref_instr *deref, unsigned *element)
{
   nir_deref_instr *child = NULL;
   bool may_cross_elements = false;
   for (nir_deref_instr *parent; (parent = nir_deref_instr_parent(deref)); deref = parent) {
      if (deref->deref_type == nir_deref_type_cast && nir_deref_cast_is_trivial(deref))
         continue;
      may_cross_elements |= deref->deref_type == nir_deref_type_cast ||
                            deref->deref_type == nir_deref_type_ptr_as_array;
      child = deref;
   }

   *element = UINT_MAX;
   if (!may_cross_elements && child) {
      if (child->deref_type == nir_deref_type_struct)
         *element = child->strct.index;
      else if (child->deref_type == nir_deref_type_array &&
               !glsl_type_is_vector(deref->type) && nir_src_is_const(child->arr.index))
         *element = nir_src_as_uint(child->arr.index);
   }
   return deref;
}

/* The scratch index can be left over from another function or pass. */
static struct var_info *
find_var_info(struct copy_prop_var_state *state, nir_variable *var)
{
   struct var_info *vars = state->vars.data;
   if (var->index < util_dynarray_num_elements(&state->vars, struct var_info) &&
       vars[var->index].var == var)
      return &vars[var->index];
   return NULL;
}

static int
event_count(const struct copy_prop_var_state *state)
{
   return util_dynarray_num_elements(&state->events, struct event);
}

static unsigned
gather_deref(struct copy_prop_var_state *state, nir_deref_instr *deref, bool copied)
{
   unsigned element;
   nir_deref_instr *root = deref_root(deref, &element);
   if (root->deref_type != nir_deref_type_var)
      return UINT_MAX;

   struct var_info *var = find_var_info(state, root->var);
   if (!var) {
      root->var->index = util_dynarray_num_elements(&state->vars, struct var_info);
      var = util_dynarray_grow(&state->vars, struct var_info, 1);
      *var = (struct var_info){
         .var = root->var,
         .first_access = event_count(state),
         .gather = {0},
      };
   }
   var->gather.element_accesses += element != UINT_MAX;
   var->gather.has_unindexed_copy |= copied && element == UINT_MAX;
   return root->var->index;
}

static nir_deref_instr *
write_target(nir_intrinsic_instr *intrin)
{
   switch (intrin->intrinsic) {
   case nir_intrinsic_trace_ray:
   case nir_intrinsic_execute_callable:
   case nir_intrinsic_rt_trace_ray:
   case nir_intrinsic_rt_execute_callable:
      return nir_src_as_deref(*nir_get_shader_call_payload_src(intrin));
   case nir_intrinsic_store_deref_block_intel: {
      /* A block store may write beyond the dereferenced element. Chase the
       * root at the point of invalidation: forwarding a pointer can expose
       * more of the chain than was visible during gathering.
       */
      nir_deref_instr *dst = nir_src_as_deref(intrin->src[0]);
      while (nir_deref_instr_parent(dst))
         dst = nir_deref_instr_parent(dst);
      return dst;
   }
   default:
      return nir_src_as_deref(intrin->src[0]);
   }
}

/* Link the write events so an enclosing scope can invalidate its writes. */
static void
gather_instr(struct copy_prop_var_state *state, struct write_range *writes, nir_instr *instr)
{
   struct event event = {0};

   if (instr->type == nir_instr_type_deref) {
      nir_deref_instr *deref = nir_instr_as_deref(instr);
      if (deref->deref_type == nir_deref_type_cast) {
         nir_deref_instr *parent = nir_deref_instr_parent(deref);
         /* A pointer may alias a variable in its mode. Account for casts
          * between modes as well: propagation can expose the underlying
          * pointer in a chain of generic or resource heap casts.
          */
         if (!parent)
            state->cast_modes |= deref->modes;
         else if (parent->modes != deref->modes)
            state->cast_modes |= parent->modes | deref->modes;
      }
      return;
   }

   if (instr->type == nir_instr_type_call || instr->type == nir_instr_type_cmat_call) {
      event.type = event_barrier;
      event.writes.modes = nir_var_all & ~nir_var_read_only_modes;
   } else if (instr->type == nir_instr_type_intrinsic) {
      nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
      switch (intrin->intrinsic) {
      case nir_intrinsic_load_deref: {
         /* CSE handles loads from read-only modes. */
         nir_variable_mode ignore = nir_var_read_only_modes & ~nir_var_vec_indexable_modes;
         if ((nir_intrinsic_access(intrin) & ACCESS_VOLATILE) ||
             nir_deref_mode_must_be(nir_src_as_deref(intrin->src[0]), ignore))
            return;
         event.intrin = intrin;
         event.type = event_load;
         gather_deref(state, nir_src_as_deref(intrin->src[0]), false);
         break;
      }

      case nir_intrinsic_store_deref:
      case nir_intrinsic_copy_deref:
      case nir_intrinsic_deref_atomic:
      case nir_intrinsic_deref_atomic_swap:
      case nir_intrinsic_store_deref_block_intel:
      case nir_intrinsic_trace_ray:
      case nir_intrinsic_execute_callable:
      case nir_intrinsic_rt_trace_ray:
      case nir_intrinsic_rt_execute_callable: {
         event.intrin = intrin;
         bool copied = intrin->intrinsic == nir_intrinsic_copy_deref;
         nir_deref_instr *dst = write_target(intrin);
         event.var_index = gather_deref(state, dst, copied);
         if (copied) {
            /* Propagating a pointer can turn this into a whole-variable copy. */
            if (event.var_index == UINT_MAX)
               state->indirect_copy_modes |= dst->modes;
            gather_deref(state, nir_src_as_deref(intrin->src[1]), true);
            event.type = event_copy;
         } else {
            event.type = intrin->intrinsic == nir_intrinsic_store_deref ? event_store : event_kill;
         }
         event.previous_write = writes->last_write;
         writes->last_write = event_count(state);
         break;
      }

      case nir_intrinsic_barrier:
         if (!(nir_intrinsic_memory_semantics(intrin) & (NIR_MEMORY_ACQUIRE | NIR_MEMORY_MAKE_VISIBLE)))
            return;
         event.type = event_barrier;
         event.writes.modes = nir_intrinsic_memory_modes(intrin);
         break;

      case nir_intrinsic_cmat_store:
      case nir_intrinsic_memcpy_deref:
         /* A sized write may extend beyond the element named by its destination. */
         event.type = event_barrier;
         event.writes.modes = nir_src_as_deref(intrin->src[0])->modes;
         if (event.writes.modes & (nir_var_mem_global | nir_var_mem_ssbo))
            event.writes.modes |= nir_var_mem_global | nir_var_mem_ssbo;
         break;

      case nir_intrinsic_emit_vertex:
      case nir_intrinsic_emit_vertex_with_counter:
         event.type = event_barrier;
         event.writes.modes = nir_var_shader_out;
         break;

      case nir_intrinsic_report_ray_intersection:
         event.type = event_barrier;
         event.writes.modes = nir_var_mem_ssbo | nir_var_mem_global |
                             nir_var_shader_call_data_in | nir_var_ray_hit_attrib;
         break;

      case nir_intrinsic_ignore_ray_intersection:
      case nir_intrinsic_terminate_ray:
         event.type = event_barrier;
         event.writes.modes = nir_var_mem_ssbo | nir_var_mem_global | nir_var_shader_call_data_in;
         break;

      default:
         return;
      }

   } else {
      return;
   }

   if (event.type == event_barrier) {
      event.writes.last_write = -1;
      writes->modes |= event.writes.modes;
   }
   event.block = instr->block->index;
   util_dynarray_append(&state->events, event);
}

static void
gather_events(struct copy_prop_var_state *state, struct exec_list *list,
              struct write_range *writes)
{
   foreach_list_typed(nir_cf_node, node, node, list) {
      if (node->type == nir_cf_node_block) {
         nir_foreach_instr(instr, nir_cf_node_as_block(node))
            gather_instr(state, writes, instr);
         continue;
      }

      int begin = event_count(state);
      struct event barrier = {
         .type = event_barrier,
         .writes = { .begin = begin, .last_write = writes->last_write },
      };
      if (node->type == nir_cf_node_if) {
         nir_if *nif = nir_cf_node_as_if(node);
         gather_events(state, &nif->then_list, &barrier.writes);
         gather_events(state, &nif->else_list, &barrier.writes);
         /* Invalidate both arms together at the merge. */
         if (barrier.writes.last_write >= begin || barrier.writes.modes) {
            barrier.block = nir_cf_node_as_block(nir_cf_node_next(node))->index;
            util_dynarray_append(&state->events, barrier);
         }
      } else {
         nir_loop *loop = nir_cf_node_as_loop(node);
         assert(!nir_loop_has_continue_construct(loop));
         /* Writes in the body can already reach the header on a back edge. */
         barrier.block = nir_cf_node_as_block(nir_cf_node_prev(node))->index;
         util_dynarray_append(&state->events, barrier);
         gather_events(state, &loop->body, &barrier.writes);
         if (event_count(state) == begin + 1)
            (void)util_dynarray_pop_ptr(&state->events, struct event);
         else
            *util_dynarray_element(&state->events, struct event, begin) = barrier;
      }
      writes->modes |= barrier.writes.modes;
      writes->last_write = barrier.writes.last_write;
   }
}

/* Lookups use index. Writes also search [first_alias, end_alias) and
 * any shared buckets that can alias the root.
 */
struct location {
   unsigned index;
   unsigned first_alias, end_alias;
};

static struct location
locate_deref(struct copy_prop_var_state *state, nir_deref_instr *deref)
{
   unsigned element;
   nir_deref_instr *root = deref_root(deref, &element);
   if (root->deref_type != nir_deref_type_var) {
      /* A pointer write may reach named variables in its address space. */
      return (struct location){ root->def.index % NUM_ALIAS_BUCKETS,
                                NUM_ALIAS_BUCKETS, state->end_cast_buckets };
   }

   /* Propagating a pointer may expose a variable we didn't see while gathering. */
   struct var_info *var = find_var_info(state, root->var);
   if (!var || !var->buckets.first)
      return (struct location){ .index = root->var->index % NUM_ALIAS_BUCKETS };

   unsigned base = var->buckets.first;
   if (var->buckets.num_elements && element != UINT_MAX) {
      unsigned index = base + 1 + (element & (var->buckets.num_elements - 1));
      /* A direct write also aliases indirect accesses to the variable. */
      return (struct location){ index, base, base + 1 };
   }

   /* An indirect or whole-variable write may reach any element. */
   return (struct location){ base, base + 1, base + 1 + var->buckets.num_elements };
}

static struct bucket *
entry_bucket(struct copy_prop_var_state *state, unsigned index)
{
   if (index < NUM_ALIAS_BUCKETS)
      state->scope->alias_buckets_used |= BITFIELD64_BIT(index);
   return &state->buckets[index];
}

static void
restore_entry(struct copy_entry *entry)
{
   list_addtail(&entry->dst_link, &entry->dst_bucket->entries);
   if (entry->src_deref)
      list_add(&entry->src_link, &entry->src_bucket->sources);
}

/* An entry in this scope can be recycled immediately. An entry inherited
 * from a parent scope is restored once the branch has finished.
 */
static void
remove_entry(struct copy_prop_var_state *state, struct copy_entry *entry)
{
   list_del(&entry->dst_link);
   if (entry->src_deref)
      list_del(&entry->src_link);
   if (entry->owner == state->scope) {
      list_del(&entry->owned_link);
      entry->next = state->free_entries;
      state->free_entries = entry;
   } else {
      entry->next = state->scope->expired;
      state->scope->expired = entry;
   }
}

/* A branch can update its own entries in place. Keep a parent's entry for
 * rollback and inherit its unaffected SSA components in the new entry.
 */
static struct copy_entry *
writable_entry(struct copy_prop_var_state *state, unsigned index,
               nir_deref_instr *deref, struct copy_entry *old)
{
   if (old && old->owner == state->scope) {
      if (old->src_deref) {
         list_del(&old->src_link);
         old->src_deref = NULL;
         memset(old->ssa, 0, sizeof(old->ssa));
      }
      return old;
   }

   struct copy_entry *entry = state->free_entries;
   if (entry)
      state->free_entries = entry->next;
   else
      entry = linear_alloc(state->lin_ctx, struct copy_entry);
   entry->dst = deref;
   entry->owner = state->scope;
   entry->dst_bucket = entry_bucket(state, index);
   entry->src_deref = NULL;
   if (old && !old->src_deref)
      memcpy(entry->ssa, old->ssa, sizeof(entry->ssa));
   else
      memset(entry->ssa, 0, sizeof(entry->ssa));
   if (old)
      remove_entry(state, old);
   state->scope->may_have_copies = true;
   list_add(&entry->owned_link, &state->scope->owned);
   list_addtail(&entry->dst_link, &entry->dst_bucket->entries);
   return entry;
}

/* Deref paths omit trivial casts.  Skip them on the instruction too so that
 * a cast can't hide a vector component from is_array_deref_of_vector().
 */
static nir_deref_instr *
deref_from_src(nir_src src)
{
   nir_deref_instr *deref = nir_src_as_deref(src);
   while (deref->deref_type == nir_deref_type_cast && nir_deref_cast_is_trivial(deref))
      deref = nir_deref_instr_parent(deref);

   return deref;
}

static bool
is_array_deref_of_vector(const nir_deref_instr *deref)
{
   return deref->deref_type == nir_deref_type_array &&
          glsl_type_is_vector(nir_deref_instr_parent(deref)->type);
}

static bool
is_direct_vector_component(const nir_deref_instr *deref)
{
   return is_array_deref_of_vector(deref) && nir_src_is_const(deref->arr.index);
}

/* Track a constant component on its vector. Return NULL for an invalid index. */
static nir_deref_instr *
vector_deref(nir_deref_instr *deref, unsigned *component)
{
   *component = 0;
   if (!is_direct_vector_component(deref))
      return deref;

   nir_deref_instr *vector = nir_deref_instr_parent(deref);
   uint64_t index = nir_src_as_uint(deref->arr.index);
   if (index >= glsl_get_vector_elements(vector->type))
      return NULL;

   *component = index;
   return vector;
}

/* A containing copy can supply a read. Only an exact match can be updated. */
struct copy_match {
   struct copy_entry *read;
   struct copy_entry *exact;
};

static struct copy_match
lookup_entry(struct copy_prop_var_state *state, unsigned index, nir_deref_instr *deref)
{
   struct copy_entry *read = NULL;
   list_for_each_entry(struct copy_entry, entry, &state->buckets[index].entries, dst_link) {
      nir_deref_compare_result result = nir_compare_derefs(entry->dst, deref);
      if (!(result & nir_derefs_a_contains_b_bit))
         continue;
      if (result & nir_derefs_equal_bit)
         return (struct copy_match){ .read = entry, .exact = entry };
      /* Prefer known SSA channels when several containing entries match. */
      if (!read || !entry->src_deref)
         read = entry;
   }
   return (struct copy_match){ .read = read };
}

/* A barrier invalidates all addresses in its modes. A deref write can be
 * compared more precisely and can retain an exact destination.
 */
static nir_deref_compare_result
compare_write(nir_deref_instr *address, nir_deref_instr *deref, nir_variable_mode modes)
{
   if (deref)
      return nir_compare_derefs(address, deref);
   return nir_deref_mode_may_be(address, modes) ? nir_derefs_may_alias_bit : nir_derefs_do_not_alias;
}

static struct copy_entry *
invalidate_bucket(struct copy_prop_var_state *state, unsigned index,
                  nir_deref_instr *deref, nir_variable_mode modes, bool keep_equal)
{
   struct bucket *bucket = &state->buckets[index];
   list_for_each_entry_safe(struct copy_entry, entry, &bucket->sources, src_link) {
      if (compare_write(entry->src_deref, deref, modes) & nir_derefs_may_alias_bit)
         remove_entry(state, entry);
   }

   struct copy_entry *equal = NULL;
   list_for_each_entry_safe(struct copy_entry, entry, &bucket->entries, dst_link) {
      nir_deref_compare_result result = compare_write(entry->dst, deref, modes);
      if (keep_equal && (result & nir_derefs_equal_bit)) {
         assert(!equal);
         equal = entry;
      } else if (result & nir_derefs_may_alias_bit) {
         remove_entry(state, entry);
      }
   }
   return equal;
}

static struct copy_entry *
invalidate_deref(struct copy_prop_var_state *state,
                 struct location loc, nir_deref_instr *deref, bool keep_equal)
{
   if (loc.index < state->end_cast_buckets) {
      uint64_t shared = state->scope->alias_buckets_used;
      if (loc.index < NUM_ALIAS_BUCKETS)
         shared &= ~BITFIELD64_BIT(loc.index);
      u_foreach_bit64(i, shared)
         invalidate_bucket(state, i, deref, 0, false);
   }
   for (unsigned i = loc.first_alias; i < loc.end_alias; i++)
      invalidate_bucket(state, i, deref, 0, false);
   return invalidate_bucket(state, loc.index, deref, 0, keep_equal);
}

static void
kill_aliases(struct copy_prop_var_state *state, nir_deref_instr *deref)
{
   struct location loc = locate_deref(state, deref);
   invalidate_deref(state, loc, deref, false);
}

static struct copy_entry *
get_entry_and_kill_aliases(struct copy_prop_var_state *state,
                           struct location loc, nir_deref_instr *deref)
{
   struct copy_entry *entry = invalidate_deref(state, loc, deref, true);
   return writable_entry(state, loc.index, deref, entry);
}

/* Return the SSA value of a read and replace a load with it. A partial
 * replacement still reads the original load for the missing channels.
 */
static nir_def *
propagate_ssa(struct copy_entry *entry, nir_builder *b,
              nir_intrinsic_instr *intrin, nir_deref_instr *src)
{
   assert(!entry->src_deref);
   unsigned n = glsl_get_vector_elements(entry->dst->type);
   bool is_load = intrin->intrinsic == nir_intrinsic_load_deref;
   unsigned bit_size = is_load ? intrin->def.bit_size : glsl_get_bit_size(src->type);
   b->cursor = nir_before_instr(&intrin->instr);
   nir_scalar *channels = entry->ssa;
   if (n > 1 && is_array_deref_of_vector(src)) {
      if (!nir_src_is_const(src->arr.index))
         return NULL;
      unsigned i = nir_src_as_uint(src->arr.index);
      assert(i < n);
      channels += i;
      n = 1;
   }

   unsigned available = 0;
   nir_def *first = channels[0].def;
   bool identity = true;
   for (unsigned i = 0; i < n; i++) {
      nir_scalar scalar = channels[i];
      if (scalar.def && scalar.def->bit_size == bit_size)
         available |= BITFIELD_BIT(i);
      identity &= scalar.def == first && scalar.comp == i;
   }
   if (!available)
      return NULL;
   if (available == BITFIELD_MASK(n)) {
      nir_def *value = (identity && first->num_components == n) ?
                       first : nir_vec_scalars(b, channels, n);
      if (is_load)
         nir_def_replace(&intrin->def, value);
      return value;
   }

   nir_def *fallback;
   if (is_load) {
      if (!(available & nir_def_components_read(&intrin->def)))
         return NULL;
      fallback = &intrin->def;
      b->cursor = nir_after_instr(&intrin->instr);
   } else {
      fallback = nir_load_deref_with_access(b, src, nir_intrinsic_src_access(intrin));
   }

   nir_scalar comps[NIR_MAX_VEC_COMPONENTS];
   for (unsigned i = 0; i < n; i++)
      comps[i] = (available & BITFIELD_BIT(i)) ? channels[i] : nir_get_scalar(fallback, i);
   nir_def *value = nir_vec_scalars(b, comps, n);
   if (is_load)
      nir_def_rewrite_uses_after(&intrin->def, value);
   return value;
}

/* Translate a read of dst into the corresponding read of copy_src. The two
 * sides of a copy have matching wildcards, possibly at different depths.
 */
static nir_deref_instr *
load_from_deref_entry(nir_builder *b, nir_intrinsic_instr *intrin,
                      struct copy_match match, nir_deref_instr *read)
{
   nir_deref_instr *copy_src = match.read->src_deref;
   if (match.exact)
      return copy_src;

   /* Forwarding a component would index the vector at the copy source. */
   if (is_array_deref_of_vector(read)) {
      nir_variable_mode modes = nir_var_vec_indexable_modes & ~nir_var_system_value;
      if (b->shader->info.stage != MESA_SHADER_MESH)
         modes &= ~nir_var_shader_out;
      if (!nir_deref_mode_must_be(copy_src, modes))
         return NULL;
   }

   nir_deref_path src_path, dst_path, read_path;
   nir_deref_path_init(&src_path, copy_src, NULL);
   nir_deref_path_init(&dst_path, match.read->dst, NULL);
   nir_deref_path_init(&read_path, read, NULL);
   b->cursor = nir_before_instr(&intrin->instr);

   nir_deref_instr *rebuilt = NULL;
   unsigned dst_index = 1;
   for (unsigned src_index = 1; src_path.path[src_index]; src_index++) {
      nir_deref_instr *step = src_path.path[src_index];
      if (step->deref_type == nir_deref_type_array_wildcard) {
         while (dst_path.path[dst_index]->deref_type != nir_deref_type_array_wildcard)
            dst_index++;
         step = read_path.path[dst_index++];
         /* Reuse the original prefix until the first specialized wildcard. */
         if (!rebuilt && step->deref_type == nir_deref_type_array)
            rebuilt = src_path.path[src_index - 1];
      }
      if (rebuilt)
         rebuilt = nir_build_deref_follower(b, rebuilt, step);
   }

   /* A read can select a member or element of the copied aggregate. */
   while (dst_path.path[dst_index])
      dst_index++;
   nir_deref_instr *result = rebuilt ? rebuilt : copy_src;
   for (unsigned read_index = dst_index; read_path.path[read_index]; read_index++)
      result = nir_build_deref_follower(b, result, read_path.path[read_index]);

   nir_deref_path_finish(&read_path);
   nir_deref_path_finish(&dst_path);
   nir_deref_path_finish(&src_path);
   return result;
}

static void
apply_barrier(struct copy_prop_var_state *state, const struct write_range *writes)
{
   if (!state->scope->may_have_copies)
      return;

   if (writes->modes) {
      u_foreach_bit64(i, state->scope->alias_buckets_used)
         invalidate_bucket(state, i, NULL, writes->modes, false);
      unsigned first = (writes->modes & state->cast_modes) ?
                       NUM_ALIAS_BUCKETS : state->end_cast_buckets;
      for (unsigned i = first; i < state->end_barrier_bucket; i++)
         invalidate_bucket(state, i, NULL, writes->modes, false);
   }

   for (int i = writes->last_write; i >= writes->begin;) {
      const struct event *write = util_dynarray_element(&state->events, struct event, i);
      i = write->previous_write;
      if (write->var_index != UINT_MAX) {
         const struct var_info *var =
            util_dynarray_element(&state->vars, struct var_info, write->var_index);
         /* A variable beyond the cast-alias range cannot occur on either
          * side of an inherited copy if it was first seen within this scope.
          */
         if (var->buckets.first >= state->end_cast_buckets &&
             var->first_access >= writes->begin)
            continue;
      }
      nir_deref_instr *dst = write_target(write->intrin);
      kill_aliases(state, dst);
   }
}

static void
print_copy_entry(const struct copy_entry *entry)
{
   printf("    %s ", glsl_get_type_name(entry->dst->type));
   nir_print_deref(entry->dst, stdout);
   printf(":\t");
   if (entry->src_deref) {
      printf(" %s ", glsl_get_type_name(entry->src_deref->type));
      nir_print_deref(entry->src_deref, stdout);
   } else {
      unsigned n = glsl_get_vector_elements(entry->dst->type);
      for (unsigned i = 0; i < n; i++) {
         nir_scalar scalar = entry->ssa[i];
         if (scalar.def)
            printf(" ssa_%d[%u]", scalar.def->index, scalar.comp);
         else
            printf(" _");
      }
   }
   printf("\n");
}

static void
dump_copy_entries(struct copy_prop_var_state *state)
{
   for (unsigned i = 0; i < state->num_buckets; i++) {
      struct list_head *entries = &state->buckets[i].entries;
      list_for_each_entry(struct copy_entry, entry, entries, dst_link)
         print_copy_entry(entry);
   }

   printf("\n");
}

static void
propagate_load(struct copy_prop_var_state *state, nir_intrinsic_instr *intrin)
{
   nir_builder *b = &state->b;
   nir_instr *instr = &intrin->instr;
   nir_deref_instr *src = deref_from_src(intrin->src[0]);

   unsigned vec_index;
   nir_deref_instr *vec_src = vector_deref(src, &vec_index);
   if (!vec_src) {
      /* Loading from an invalid index yields an undef. */
      b->cursor = nir_instr_remove(instr);
      nir_def_rewrite_uses(&intrin->def, nir_undef(b, 1, intrin->def.bit_size));
      state->progress = true;
      return;
   }

   /* A vector and its constant component have the same bucket. */
   unsigned index = locate_deref(state, vec_src).index;
   struct copy_match match = lookup_entry(state, index, src);
   nir_def *value = &intrin->def;
   if (match.read && match.read->src_deref) {
      nir_deref_instr *deref = load_from_deref_entry(b, intrin, match, src);
      if (deref) {
         nir_src_rewrite(&intrin->src[0], &deref->def);
         nir_intrinsic_set_access(intrin, match.read->src_access);
         state->progress = true;
      }
   } else if (match.read) {
      nir_def *replacement = propagate_ssa(match.read, b, intrin, src);
      if (replacement) {
         state->progress = true;
         value = replacement;
      }
   }

   /* Record the load on its exact destination. A containing entry
    * supplied the value but must retain its other elements.
    */
   if (src != vec_src)
      match = lookup_entry(state, index, vec_src);
   struct copy_entry *entry = writable_entry(state, index, vec_src, match.exact);
   set_ssa_components(entry, value, vec_index, BITFIELD_MASK(intrin->num_components));
}

static void
propagate_store(struct copy_prop_var_state *state, nir_intrinsic_instr *intrin)
{
   nir_builder *b = &state->b;
   nir_instr *instr = &intrin->instr;
   nir_deref_instr *dst = deref_from_src(intrin->src[0]);
   assert(glsl_type_is_vector_or_scalar(dst->type));

   unsigned vec_index;
   nir_deref_instr *vec_dst = vector_deref(dst, &vec_index);
   if (!vec_dst) {
      /* Storing to an invalid index is a no-op. */
      nir_instr_remove(instr);
      state->progress = true;
      return;
   }

   if (nir_intrinsic_access(intrin) & ACCESS_VOLATILE) {
      kill_aliases(state, dst);
      return;
   }

   unsigned write_mask = nir_intrinsic_write_mask(intrin);
   struct location loc = locate_deref(state, vec_dst);
   struct copy_entry *entry = lookup_entry(state, loc.index, dst).exact;
   nir_component_mask_t equals_mask = redundant_store_mask(entry, intrin);
   if (equals_mask == write_mask) {
      /* Every written channel already holds this value. */
      nir_instr_remove(instr);
      state->progress = true;
      return;
   }

   /* Fragment outputs may carry framebuffer-fetched channels which some
    * drivers require in the write mask.
    */
   if (equals_mask && !(b->shader->info.stage == MESA_SHADER_FRAGMENT &&
                        nir_deref_mode_may_be(dst, nir_var_shader_out))) {
      nir_intrinsic_set_write_mask(intrin, write_mask & ~equals_mask);
      b->cursor = nir_before_instr(instr);
      nir_def *channels[NIR_MAX_VEC_COMPONENTS];
      nir_def *undef = nir_undef(b, 1, intrin->src[1].ssa->bit_size);
      for (unsigned i = 0; i < intrin->num_components; i++)
         channels[i] = (equals_mask & BITFIELD_BIT(i)) ? undef : nir_channel(b, intrin->src[1].ssa, i);
      nir_src_rewrite(&intrin->src[1], nir_vec(b, channels, intrin->num_components));
      state->progress = true;
   }

   entry = get_entry_and_kill_aliases(state, loc, vec_dst);
   set_ssa_components(entry, intrin->src[1].ssa, vec_index, nir_intrinsic_write_mask(intrin));
}

static void
propagate_copy(struct copy_prop_var_state *state, nir_intrinsic_instr *intrin)
{
   nir_builder *b = &state->b;
   nir_instr *instr = &intrin->instr;
   nir_deref_instr *dst = deref_from_src(intrin->src[0]);
   nir_deref_instr *src = deref_from_src(intrin->src[1]);

   if ((nir_intrinsic_src_access(intrin) | nir_intrinsic_dst_access(intrin)) & ACCESS_VOLATILE) {
      kill_aliases(state, dst);
      return;
   }

   nir_deref_compare_result src_alias = nir_compare_derefs(src, dst);
   if (src_alias & nir_derefs_equal_bit) {
      /* This is a no-op self-copy.  Get rid of it */
      nir_instr_remove(instr);
      state->progress = true;
      return;
   }

   /* Component copies would need a source swizzle or a destination write mask. */
   if (is_direct_vector_component(src) || is_direct_vector_component(dst)) {
      kill_aliases(state, dst);
      return;
   }

   unsigned src_index = locate_deref(state, src).index;
   struct copy_match match = lookup_entry(state, src_index, src);
   nir_def *value = NULL;
   unsigned full_mask = BITFIELD_MASK(glsl_get_vector_elements(dst->type));
   nir_deref_instr *copy_src = src;
   if (match.read && match.read->src_deref) {
      nir_deref_instr *deref = load_from_deref_entry(b, intrin, match, src);
      if (deref) {
         nir_deref_compare_result alias = nir_compare_derefs(deref, dst);
         if (alias == nir_derefs_do_not_alias) {
            src_alias = alias;
            copy_src = deref;
            nir_src_rewrite(&intrin->src[1], &copy_src->def);
            nir_intrinsic_set_src_access(intrin, match.read->src_access);
            state->progress = true;
         } else {
            /* Discard any derefs built to specialize the source. */
            if (deref != match.read->src_deref)
               nir_instr_free_and_dce(&deref->instr);
            if (alias & nir_derefs_equal_bit) {
               nir_instr_remove(instr);
               state->progress = true;
               return;
            }
         }
      }
   } else if (match.read) {
      value = propagate_ssa(match.read, b, intrin, src);
      if (value) {
         nir_store_deref_with_access(b, dst, value, full_mask, nir_intrinsic_dst_access(intrin));
         nir_instr_remove(instr);
         state->progress = true;
      }
   }

   nir_variable *src_var = nir_deref_instr_get_variable(src);
   /* Only record a deref source if writing dst leaves its value intact. */
   if ((!value && src_alias != nir_derefs_do_not_alias) ||
       (src_var && src_var->data.cannot_coalesce)) {
      kill_aliases(state, dst);
      return;
   }

   struct location loc = locate_deref(state, dst);
   struct copy_entry *dst_entry = get_entry_and_kill_aliases(state, loc, dst);
   if (value) {
      set_ssa_components(dst_entry, value, 0, full_mask);
   } else {
      dst_entry->src_deref = copy_src;
      dst_entry->src_access = nir_intrinsic_src_access(intrin);
      if (copy_src != src)
         src_index = locate_deref(state, copy_src).index;
      dst_entry->src_bucket = entry_bucket(state, src_index);
      list_add(&dst_entry->src_link, &dst_entry->src_bucket->sources);
   }
}

static void
process_block(struct copy_prop_var_state *state, unsigned block)
{
   const struct event *event = state->next_event;
   for (; event->block == block; event++) {
      if (debug && event->type != event_barrier) {
         nir_print_instr(&event->intrin->instr, stdout);
         printf("\n");
      }
      switch (event->type) {
      case event_load:
         propagate_load(state, event->intrin);
         break;
      case event_store:
         propagate_store(state, event->intrin);
         break;
      case event_copy:
         propagate_copy(state, event->intrin);
         break;
      case event_kill:
         kill_aliases(state, write_target(event->intrin));
         break;
      case event_barrier:
         apply_barrier(state, &event->writes);
         break;
      }
      if (debug)
         dump_copy_entries(state);
   }
   state->next_event = event;
}

static void
process_blocks(struct copy_prop_var_state *state, struct exec_list *list)
{
   nir_block *last = exec_node_data(nir_block, exec_list_get_tail(list), cf_node.node);
   if (state->next_event->block > last->index)
      return;

   struct copy_scope *parent = state->scope;
   struct copy_scope branch = {
      .alias_buckets_used = parent ? parent->alias_buckets_used : 0,
      .may_have_copies = parent && parent->may_have_copies,
   };
   list_inithead(&branch.owned);
   state->scope = &branch;

   foreach_list_typed(nir_cf_node, node, node, list) {
      if (node->type == nir_cf_node_block) {
         process_block(state, nir_cf_node_as_block(node)->index);
      } else if (node->type == nir_cf_node_if) {
         nir_if *nif = nir_cf_node_as_if(node);
         process_blocks(state, &nif->then_list);
         process_blocks(state, &nif->else_list);
      } else {
         process_blocks(state, &nir_cf_node_as_loop(node)->body);
      }
   }

   if (parent) {
      list_for_each_entry_safe(struct copy_entry, entry, &branch.owned, owned_link)
         remove_entry(state, entry);
      while (branch.expired) {
         struct copy_entry *entry = branch.expired;
         branch.expired = entry->next;
         restore_entry(entry);
      }
   }
   state->scope = parent;
}

static void
assign_buckets(struct copy_prop_var_state *state, nir_variable_mode modes)
{
   if (!modes)
      return;
   util_dynarray_foreach(&state->vars, struct var_info, info) {
      const nir_variable *var = info->var;
      nir_variable_mode mode = var->data.mode;
      if (!(mode & modes))
         continue;

      unsigned first_bucket = 0;
      unsigned num_elements = 0;
      if (mode != nir_var_mem_ssbo &&
          !(mode == nir_var_mem_shared && glsl_type_is_interface(var->type))) {
         /* Keep unindexed copies in the same bucket as their element loads.
          * Otherwise, bound the table by the accesses and the declared size.
          */
         if (info->gather.element_accesses && !info->gather.has_unindexed_copy &&
             !(mode & state->indirect_copy_modes)) {
            unsigned count = info->gather.element_accesses;
            unsigned length = glsl_get_length(var->type);
            if (length)
               count = MIN2(count, length);
            num_elements = util_next_power_of_two(count);
         }
         first_bucket = state->num_buckets;
         state->num_buckets += 1 + num_elements;
      }
      info->buckets.first = first_bucket;
      info->buckets.num_elements = num_elements;
   }
}

static bool
nir_copy_prop_vars_impl(nir_function_impl *impl)
{
   nir_metadata_require(impl, nir_metadata_block_index);
   if (debug)
      printf("## nir_copy_prop_vars_impl for %s\n", impl->function->name);

   struct copy_prop_var_state state = {0};
   struct write_range root = { .last_write = -1 };
   gather_events(&state, &impl->body, &root);

   if (state.events.size) {
      util_dynarray_append(&state.events, (struct event){ .block = impl->end_block->index });

      /* Global pointers can address SSBO memory. */
      if (state.cast_modes & (nir_var_mem_ssbo | nir_var_mem_global))
         state.cast_modes |= nir_var_mem_ssbo | nir_var_mem_global;
      state.num_buckets = NUM_ALIAS_BUCKETS;
      /* Named variables have their own buckets, including variables which
       * may be reached by a cast. Keep them contiguous for pointer writes.
       * A chain of casts can also expose any of its modes to a barrier.
       */
      assign_buckets(&state, state.cast_modes);
      state.end_cast_buckets = state.num_buckets;
      assign_buckets(&state, root.modes & ~state.cast_modes);
      state.end_barrier_bucket = state.num_buckets;
      assign_buckets(&state, nir_var_all & ~(root.modes | state.cast_modes));
      state.lin_ctx = linear_context(impl);
      state.buckets = ralloc_array(state.lin_ctx, struct bucket, state.num_buckets);
      for (unsigned i = 0; i < state.num_buckets; i++) {
         list_inithead(&state.buckets[i].entries);
         list_inithead(&state.buckets[i].sources);
      }
      state.b = nir_builder_create(impl);
      state.next_event = state.events.data;
      process_blocks(&state, &impl->body);
   }

   util_dynarray_fini(&state.events);
   util_dynarray_fini(&state.vars);
   linear_free_context(state.lin_ctx);
   return nir_progress(state.progress, impl, nir_metadata_control_flow);
}

bool
nir_opt_copy_prop_vars(nir_shader *shader)
{
   bool progress = false;

   nir_foreach_function_impl(impl, shader) {
      progress |= nir_copy_prop_vars_impl(impl);
   }

   return progress;
}
