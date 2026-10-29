/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "compiler/glsl_types.h"
#include "util/log.h"
#include "util/ralloc.h"

#include "ptx_private.h"

struct local_reg {
   nir_variable *var;
   enum ptx_type type;
};

struct reg_key {
   const char *name;
   unsigned index;
};

struct address {
   nir_def *addr;
   int64_t base;
};

bool
ptx_fail(struct ptx_builder *pb, const struct ptx_instr *instr, const char *fmt, ...)
{
   if (!pb->failed) {
      char msg[256];
      va_list ap;
      va_start(ap, fmt);
      vsnprintf(msg, sizeof(msg), fmt, ap);
      va_end(ap);
      if (!instr)
         instr = pb->cur_instr;
      if (instr)
         mesa_loge("ptx: %u:%u: %s: %s", instr->line, instr->col, instr->opcode, msg);
      else
         mesa_loge("ptx: %s", msg);
   }
   pb->failed = true;
   return false;
}

enum ptx_type
ptx_instr_type(const struct ptx_instr *instr, unsigned nth)
{
   for (unsigned i = 0; i < instr->num_mods; i++) {
      enum ptx_type t = ptx_type_from_name(instr->mods[i]);
      if (t == PTX_TYPE_NONE)
         continue;
      if (nth == 0)
         return t;
      nth--;
   }
   return PTX_TYPE_NONE;
}

bool
ptx_instr_has_mod(const struct ptx_instr *instr, const char *mod)
{
   for (unsigned i = 0; i < instr->num_mods; i++)
      if (strcmp(instr->mods[i], mod) == 0)
         return true;
   return false;
}

static uint32_t
reg_key_hash(const void *data)
{
   const struct reg_key *key = data;
   return _mesa_hash_data_with_seed(key->name, strlen(key->name), key->index);
}

static bool
reg_key_equal(const void *a, const void *b)
{
   const struct reg_key *ka = a, *kb = b;
   return ka->index == kb->index && strcmp(ka->name, kb->name) == 0;
}

struct hash_table *
ptx_reg_table_create(void *mem_ctx)
{
   return _mesa_hash_table_create(mem_ctx, reg_key_hash, reg_key_equal);
}

void *
ptx_reg_table_search(struct hash_table *ht, const struct ptx_operand *reg)
{
   struct reg_key key = {reg->name, reg->index};
   struct hash_entry *he = _mesa_hash_table_search(ht, &key);
   return he ? he->data : NULL;
}

void
ptx_reg_table_insert(struct hash_table *ht, const struct ptx_operand *reg, void *data)
{
   struct reg_key *key = ralloc(ht, struct reg_key);
   key->name = reg->name;
   key->index = reg->index;
   _mesa_hash_table_insert(ht, key, data);
}

static const struct ptx_reg_decl *
find_reg_decl(struct ptx_builder *pb, const struct ptx_operand *reg)
{
   for (unsigned i = 0; i < pb->entry->num_regs; i++) {
      const struct ptx_reg_decl *d = &pb->entry->regs[i];
      if (strcmp(d->prefix, reg->name) != 0)
         continue;
      if (d->count == 0 || reg->index < d->count)
         return d;
   }
   return NULL;
}

static const glsl_type *
reg_glsl_type(enum ptx_type type)
{
   if (type == PTX_TYPE_PRED)
      return glsl_bool_type();
   return glsl_uintN_t_type(ptx_type_bits(type));
}

static struct local_reg *
get_reg(struct ptx_builder *pb, const struct ptx_operand *op)
{
   struct local_reg *reg = ptx_reg_table_search(pb->regs, op);
   if (reg)
      return reg;

   const struct ptx_reg_decl *decl = find_reg_decl(pb, op);
   if (!decl) {
      ptx_fail(pb, NULL, "undeclared register %s%u", op->name, op->index);
      return NULL;
   }

   char name[64];
   snprintf(name, sizeof(name), "%s%u", op->name, op->index);
   reg = rzalloc(pb->mem_ctx, struct local_reg);
   reg->type = decl->type;
   reg->var = nir_local_variable_create(pb->b.impl, reg_glsl_type(decl->type), name);
   ptx_reg_table_insert(pb->regs, op, reg);
   return reg;
}

nir_def *
ptx_warp_lane(struct ptx_builder *pb)
{
   return nir_iand_imm(&pb->b, nir_load_subgroup_invocation(&pb->b), PTX_WARP_SIZE - 1);
}

nir_def *
ptx_warp_base(struct ptx_builder *pb)
{
   return nir_iand_imm(&pb->b, nir_load_subgroup_invocation(&pb->b), ~(PTX_WARP_SIZE - 1));
}

static nir_def *
load_special(struct ptx_builder *pb, const char *name)
{
   nir_builder *b = &pb->b;
   const char *dot = strrchr(name, '.');
   int comp = -1;
   size_t base_len = strlen(name);
   if (dot && dot[1] >= 'x' && dot[1] <= 'z' && dot[2] == '\0') {
      comp = dot[1] - 'x';
      base_len = dot - name;
   }

   nir_def *vec = NULL;
   if (strncmp(name, "%tid", base_len) == 0 && base_len == 4)
      vec = nir_load_local_invocation_id(b);
   else if (strncmp(name, "%ntid", base_len) == 0 && base_len == 5)
      vec = nir_load_workgroup_size(b);
   else if (strncmp(name, "%ctaid", base_len) == 0 && base_len == 6)
      vec = nir_load_workgroup_id(b);
   else if (strncmp(name, "%nctaid", base_len) == 0 && base_len == 7)
      vec = nir_load_num_workgroups(b);
   else if (strcmp(name, "%laneid") == 0)
      return ptx_warp_lane(pb);
   else if (strcmp(name, "%warpsize") == 0)
      return nir_imm_int(b, PTX_WARP_SIZE);

   if (!vec) {
      ptx_fail(pb, NULL, "unsupported special register %s", name);
      return NULL;
   }
   if (comp < 0) {
      ptx_fail(pb, NULL, "special register %s needs a component", name);
      return NULL;
   }
   return nir_channel(b, vec, comp);
}

static nir_def *
module_var_address(struct ptx_builder *pb, const struct ptx_var_decl *var, int64_t offset)
{
   nir_builder *b = &pb->b;
   return nir_iadd_imm(b, nir_ptx_module_data_base(b), (int64_t)var->offset + offset);
}

/* Unsized shared arrays are the dynamic shared memory, placed after the static allocation. */
static uint32_t
var_offset(struct ptx_builder *pb, const struct ptx_var_decl *var)
{
   if (var->space == PTX_SPACE_SHARED && var->array_len == 0)
      return ALIGN_POT(pb->entry->shared_size, MAX2(var->align, 1));
   return var->offset;
}

static const struct ptx_var_decl *
find_var(struct ptx_builder *pb, const char *name)
{
   for (unsigned i = 0; i < pb->entry->num_vars; i++)
      if (strcmp(pb->entry->vars[i].name, name) == 0)
         return &pb->entry->vars[i];
   for (unsigned i = 0; i < pb->mod->num_globals; i++)
      if (strcmp(pb->mod->globals[i].name, name) == 0)
         return &pb->mod->globals[i];
   return NULL;
}

static int
find_param(struct ptx_builder *pb, const char *name)
{
   for (unsigned i = 0; i < pb->entry->num_params; i++)
      if (strcmp(pb->entry->params[i].info.name, name) == 0)
         return (int)i;
   return -1;
}

static nir_def *
load_imm(struct ptx_builder *pb, const struct ptx_operand *op, enum ptx_type type)
{
   nir_builder *b = &pb->b;
   unsigned bits = ptx_type_bits(type);
   if (!bits)
      bits = op->imm.is_f64 ? 64 : 32;
   uint64_t imm = op->imm.bits;
   if (op->imm.is_f64 && bits == 32) {
      double d;
      memcpy(&d, &imm, sizeof(d));
      float f = (float)d;
      uint32_t u;
      memcpy(&u, &f, sizeof(u));
      imm = u;
   } else if (op->imm.is_f32 && bits == 64) {
      uint32_t u = (uint32_t)imm;
      float f;
      memcpy(&f, &u, sizeof(f));
      double d = f;
      memcpy(&imm, &d, sizeof(imm));
   }
   if (type == PTX_TYPE_PRED)
      return nir_imm_bool(b, imm != 0);
   return nir_imm_intN_t(b, imm, bits);
}

static nir_def *
load_ident(struct ptx_builder *pb, const struct ptx_operand *op, enum ptx_type type)
{
   nir_builder *b = &pb->b;
   unsigned bits = ptx_type_bits(type);
   if (strcmp(op->name, "WARP_SZ") == 0)
      return nir_imm_intN_t(b, PTX_WARP_SIZE, bits ? bits : 32);
   int param = find_param(pb, op->name);
   if (param >= 0)
      return nir_imm_intN_t(b, pb->entry->params[param].info.offset, bits ? bits : 64);
   const struct ptx_var_decl *var = find_var(pb, op->name);
   if (!var) {
      ptx_fail(pb, NULL, "unknown identifier %s", op->name);
      return NULL;
   }
   if (var->space == PTX_SPACE_GLOBAL) {
      nir_def *def = module_var_address(pb, var, 0);
      return bits && bits != 64 ? nir_u2uN(b, def, bits) : def;
   }
   return nir_imm_intN_t(b, var_offset(pb, var), bits ? bits : 32);
}

nir_def *
ptx_load_operand(struct ptx_builder *pb, const struct ptx_operand *op, enum ptx_type type)
{
   nir_builder *b = &pb->b;
   nir_def *def = NULL;

   switch (op->kind) {
   case PTX_OPERAND_REG: {
      struct local_reg *reg = get_reg(pb, op);
      if (!reg)
         return NULL;
      def = nir_load_var(b, reg->var);
      break;
   }
   case PTX_OPERAND_IMM:
      def = load_imm(pb, op, type);
      break;
   case PTX_OPERAND_SPECIAL:
      def = load_special(pb, op->name);
      break;
   case PTX_OPERAND_IDENT:
      def = load_ident(pb, op, type);
      break;
   case PTX_OPERAND_VEC: {
      nir_def *elems[NIR_MAX_VEC_COMPONENTS];
      if (op->vec.num > NIR_MAX_VEC_COMPONENTS) {
         ptx_fail(pb, NULL, "vector operand too wide");
         return NULL;
      }
      for (unsigned i = 0; i < op->vec.num; i++) {
         elems[i] = ptx_load_operand(pb, &op->vec.elems[i], type);
         if (!elems[i])
            return NULL;
      }
      def = nir_vec(b, elems, op->vec.num);
      break;
   }
   default:
      ptx_fail(pb, NULL, "unsupported operand kind");
      return NULL;
   }

   if (def && op->negate) {
      if (type == PTX_TYPE_PRED || def->bit_size == 1)
         def = nir_inot(b, def);
      else
         def = ptx_type_is_float(type) ? nir_fneg(b, def) : nir_ineg(b, def);
   }
   return def;
}

static nir_def *
load_base_reg(struct ptx_builder *pb, const struct ptx_operand *addr)
{
   struct ptx_operand reg = ptx_addr_base_reg(addr);
   return ptx_load_operand(pb, &reg, PTX_TYPE_NONE);
}

void
ptx_store_reg(struct ptx_builder *pb, const struct ptx_operand *dst, nir_def *val)
{
   nir_builder *b = &pb->b;

   if (dst->kind == PTX_OPERAND_VEC) {
      if (val->num_components != dst->vec.num) {
         ptx_fail(pb, NULL, "vector destination width mismatch");
         return;
      }
      for (unsigned i = 0; i < dst->vec.num; i++)
         ptx_store_reg(pb, &dst->vec.elems[i], nir_channel(b, val, i));
      return;
   }

   if (dst->kind != PTX_OPERAND_REG) {
      ptx_fail(pb, NULL, "destination is not a register");
      return;
   }

   struct local_reg *reg = get_reg(pb, dst);
   if (!reg)
      return;

   unsigned want = reg->type == PTX_TYPE_PRED ? 1 : ptx_type_bits(reg->type);
   if (val->num_components != 1) {
      ptx_fail(pb, NULL, "scalar register written with a vector");
      return;
   }
   if (val->bit_size != want) {
      if (want == 1)
         val = nir_i2b(b, val);
      else if (val->bit_size == 1)
         val = nir_b2iN(b, val, want);
      else
         val = nir_u2uN(b, val, want);
   }
   nir_store_var(b, reg->var, val, 0x1);
}

static unsigned
dst_reg_bits(struct ptx_builder *pb, const struct ptx_operand *dst)
{
   const struct ptx_operand *op = dst->kind == PTX_OPERAND_VEC && dst->vec.num ? &dst->vec.elems[0] : dst;
   if (op->kind != PTX_OPERAND_REG)
      return 0;
   struct local_reg *reg = get_reg(pb, op);
   return reg ? ptx_type_bits(reg->type) : 0;
}

static enum ptx_space
ld_st_space(const struct ptx_instr *instr)
{
   if (ptx_instr_has_mod(instr, ".global"))
      return PTX_SPACE_GLOBAL;
   if (ptx_instr_has_mod(instr, ".shared"))
      return PTX_SPACE_SHARED;
   if (ptx_instr_has_mod(instr, ".local"))
      return PTX_SPACE_LOCAL;
   if (ptx_instr_has_mod(instr, ".const"))
      return PTX_SPACE_CONST;
   if (ptx_instr_has_mod(instr, ".param"))
      return PTX_SPACE_PARAM;
   return PTX_SPACE_GENERIC;
}

static unsigned
ld_st_vec(const struct ptx_instr *instr)
{
   if (ptx_instr_has_mod(instr, ".v2"))
      return 2;
   if (ptx_instr_has_mod(instr, ".v4"))
      return 4;
   return 1;
}

static const glsl_type *
param_glsl_type(const struct ptx_param *param)
{
   if (param->array_len > 1 || param->type == PTX_TYPE_B8)
      return glsl_array_type(glsl_uint8_t_type(), param->info.size, 1);
   unsigned bits = ptx_type_bits(param->type);
   if (param->vec > 1)
      return glsl_vector_type(glsl_get_base_type(glsl_uintN_t_type(bits)), param->vec);
   return glsl_uintN_t_type(bits);
}

static nir_variable *
get_param_var(struct ptx_builder *pb, unsigned idx)
{
   if (!pb->params[idx]) {
      const struct ptx_param *param = &pb->entry->params[idx];
      nir_variable *var =
         nir_variable_create(pb->b.shader, nir_var_uniform, param_glsl_type(param), param->info.name);
      var->data.driver_location = param->info.offset;
      pb->params[idx] = var;
   }
   return pb->params[idx];
}

static bool
emit_ld_param(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   if (instr->num_ops != 2 || instr->ops[1].kind != PTX_OPERAND_ADDR || instr->ops[1].addr.num_coords)
      return ptx_fail(pb, instr, "unsupported ld.param form");

   const struct ptx_operand *addr = &instr->ops[1];
   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   if (!bits || type == PTX_TYPE_PRED)
      return ptx_fail(pb, instr, "unsupported ld.param type");
   unsigned vec = ld_st_vec(instr);

   if (!addr->addr.base_name) {
      nir_def *base = load_base_reg(pb, addr);
      if (!base)
         return false;
      nir_def *offset = nir_iadd_imm(b, nir_u2u32(b, base), addr->addr.offset);
      nir_def *val = nir_load_kernel_input(b, vec, bits, offset, .align_mul = bits / 8);
      ptx_store_reg(pb, &instr->ops[0], val);
      return !pb->failed;
   }

   int idx = find_param(pb, addr->addr.base_name);
   if (idx < 0)
      return ptx_fail(pb, instr, "unknown parameter %s", addr->addr.base_name);

   const struct ptx_param *param = &pb->entry->params[idx];
   nir_variable *var = get_param_var(pb, idx);
   nir_deref_instr *deref = nir_build_deref_var(b, var);
   nir_def *val;
   const glsl_type *load_type =
      vec > 1 ? glsl_vector_type(glsl_get_base_type(glsl_uintN_t_type(bits)), vec) : glsl_uintN_t_type(bits);

   if (glsl_type_is_array(var->type)) {
      if (addr->addr.offset < 0 || addr->addr.offset + bits / 8 * vec > param->info.size)
         return ptx_fail(pb, instr, "ld.param offset out of range");
      deref = nir_build_deref_array_imm(b, deref, addr->addr.offset);
      deref = nir_build_deref_cast(b, &deref->def, nir_var_uniform, load_type, 0);
      val = nir_load_deref(b, deref);
   } else {
      if (addr->addr.offset != 0)
         return ptx_fail(pb, instr, "ld.param offset on scalar parameter");
      if (glsl_get_bit_size(var->type) != bits || glsl_get_vector_elements(var->type) != vec)
         return ptx_fail(pb, instr, "ld.param type does not match the parameter");
      val = nir_load_deref(b, deref);
   }

   ptx_store_reg(pb, &instr->ops[0], val);
   return !pb->failed;
}

static bool
emit_mov(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");

   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   const struct ptx_operand *dst = &instr->ops[0];
   const struct ptx_operand *src = &instr->ops[1];

   if (src->kind == PTX_OPERAND_VEC) {
      unsigned n = src->vec.num;
      if (!bits || bits % n != 0)
         return ptx_fail(pb, instr, "cannot pack %u registers into %u bits", n, bits);
      unsigned elem_bits = bits / n;
      nir_def *elems[4];
      if (n > ARRAY_SIZE(elems))
         return ptx_fail(pb, instr, "unsupported pack width");
      for (unsigned i = 0; i < n; i++) {
         elems[i] = ptx_load_operand(pb, &src->vec.elems[i], PTX_TYPE_NONE);
         if (!elems[i])
            return false;
         elems[i] = nir_u2uN(b, elems[i], elem_bits);
      }
      nir_def *packed;
      if (bits == 64 && n == 2)
         packed = nir_pack_64_2x32_split(b, elems[0], elems[1]);
      else if (bits == 64 && n == 4)
         packed = nir_pack_64_4x16(b, nir_vec(b, elems, 4));
      else if (bits == 32 && n == 2)
         packed = nir_pack_32_2x16_split(b, elems[0], elems[1]);
      else
         return ptx_fail(pb, instr, "unsupported pack shape");
      ptx_store_reg(pb, dst, packed);
      return !pb->failed;
   }

   if (dst->kind == PTX_OPERAND_VEC) {
      unsigned n = dst->vec.num;
      if (!bits || bits % n != 0)
         return ptx_fail(pb, instr, "cannot unpack %u bits into %u registers", bits, n);
      nir_def *val = ptx_load_operand(pb, src, type);
      if (!val)
         return false;
      nir_def *parts[4];
      if (bits == 64 && n == 2) {
         parts[0] = nir_unpack_64_2x32_split_x(b, val);
         parts[1] = nir_unpack_64_2x32_split_y(b, val);
      } else if (bits == 64 && n == 4) {
         nir_def *v = nir_unpack_64_4x16(b, val);
         for (unsigned i = 0; i < 4; i++)
            parts[i] = nir_channel(b, v, i);
      } else if (bits == 32 && n == 2) {
         parts[0] = nir_unpack_32_2x16_split_x(b, val);
         parts[1] = nir_unpack_32_2x16_split_y(b, val);
      } else {
         return ptx_fail(pb, instr, "unsupported unpack shape");
      }
      for (unsigned i = 0; i < n; i++)
         ptx_store_reg(pb, &dst->vec.elems[i], parts[i]);
      return !pb->failed;
   }

   nir_def *val = ptx_load_operand(pb, src, type);
   if (!val)
      return false;
   ptx_store_reg(pb, dst, val);
   return !pb->failed;
}

static bool
compute_address(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_operand *op,
                enum ptx_space space, struct address *out)
{
   nir_builder *b = &pb->b;
   if (op->kind != PTX_OPERAND_ADDR || op->addr.num_coords)
      return ptx_fail(pb, instr, "expected a memory address operand");

   bool is_global = space == PTX_SPACE_GLOBAL || space == PTX_SPACE_GENERIC;
   unsigned addr_bits = is_global ? 64 : 32;

   if (op->addr.base_name) {
      const struct ptx_var_decl *var = find_var(pb, op->addr.base_name);
      if (!var)
         return ptx_fail(pb, instr, "unknown variable %s", op->addr.base_name);
      if (var->space == PTX_SPACE_GLOBAL && is_global) {
         out->addr = module_var_address(pb, var, op->addr.offset);
         out->base = 0;
         return true;
      }
      if (is_global || var->space != space)
         return ptx_fail(pb, instr, "unsupported: addressing variable %s in this state space", op->addr.base_name);
      out->addr = nir_imm_intN_t(b, 0, addr_bits);
      out->base = (int64_t)var_offset(pb, var) + op->addr.offset;
      return true;
   }

   nir_def *base = load_base_reg(pb, op);
   if (!base)
      return false;
   base = nir_u2uN(b, base, addr_bits);

   if (is_global) {
      out->addr = nir_iadd_imm(b, base, op->addr.offset);
      out->base = 0;
   } else {
      out->addr = base;
      out->base = op->addr.offset;
   }
   return true;
}

static bool
emit_ld_const(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_var_decl *var)
{
   nir_builder *b = &pb->b;
   const struct ptx_operand *op = &instr->ops[1];
   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   unsigned vec = ld_st_vec(instr);
   nir_def *addr;
   if (var) {
      addr = module_var_address(pb, var, op->addr.offset);
   } else {
      nir_def *base = load_base_reg(pb, op);
      if (!base)
         return false;
      addr = nir_iadd(b, nir_ptx_module_data_base(b), nir_iadd_imm(b, nir_u2u64(b, base), op->addr.offset));
   }
   nir_def *val = nir_build_load_global_constant(b, vec, bits, addr, .align_mul = MIN2(bits / 8, 4));
   ptx_store_reg(pb, &instr->ops[0], val);
   return !pb->failed;
}

/* Cache qualifiers: streaming, last-use and no-allocate hints become non-temporal
 * accesses, ld.volatile and .cv stay volatile. */
static enum gl_access_qualifier
cache_access(const struct ptx_instr *instr)
{
   static const char *const non_temporal[] = {".cs", ".lu", ".L1::no_allocate", ".L2::evict_first", ".L1::evict_first"};
   enum gl_access_qualifier access = 0;
   for (unsigned i = 0; i < ARRAY_SIZE(non_temporal); i++)
      if (ptx_instr_has_mod(instr, non_temporal[i]))
         access |= ACCESS_NON_TEMPORAL;
   if (ptx_instr_has_mod(instr, ".volatile") || ptx_instr_has_mod(instr, ".cv"))
      access |= ACCESS_VOLATILE;
   return access;
}

static const struct ptx_var_decl *
const_var_for_address(struct ptx_builder *pb, const struct ptx_operand *op)
{
   if (op->kind != PTX_OPERAND_ADDR || !op->addr.base_name)
      return NULL;
   const struct ptx_var_decl *var = find_var(pb, op->addr.base_name);
   if (var && (var->space == PTX_SPACE_CONST || var->space == PTX_SPACE_GLOBAL))
      return var;
   return NULL;
}

static bool
emit_ld(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_space space = ld_st_space(instr);
   if (space == PTX_SPACE_PARAM)
      return emit_ld_param(pb, instr);

   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   if (!bits || type == PTX_TYPE_PRED)
      return ptx_fail(pb, instr, "unsupported load type");
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");

   const struct ptx_var_decl *cvar = const_var_for_address(pb, &instr->ops[1]);
   if (space == PTX_SPACE_CONST || cvar) {
      if (space != PTX_SPACE_CONST && space != PTX_SPACE_GLOBAL && space != PTX_SPACE_GENERIC)
         return ptx_fail(pb, instr, "variable %s is not in this state space", cvar->name);
      if (instr->ops[1].kind != PTX_OPERAND_ADDR || instr->ops[1].addr.num_coords)
         return ptx_fail(pb, instr, "expected a memory address operand");
      return emit_ld_const(pb, instr, cvar);
   }

   unsigned vec = ld_st_vec(instr);
   struct address a;
   if (!compute_address(pb, instr, &instr->ops[1], space, &a))
      return false;

   unsigned align = bits / 8 * vec;
   enum gl_access_qualifier access = cache_access(instr);
   nir_def *val;
   switch (space) {
   case PTX_SPACE_GLOBAL:
   case PTX_SPACE_GENERIC:
      if (ptx_instr_has_mod(instr, ".nc"))
         val = nir_build_load_global_constant(b, vec, bits, a.addr, .align_mul = align, .access = access);
      else
         val = nir_build_load_global(b, vec, bits, a.addr, .align_mul = align, .access = access);
      break;
   case PTX_SPACE_SHARED:
      val = nir_load_shared(b, vec, bits, nir_iadd_imm(b, a.addr, a.base), .align_mul = align);
      break;
   case PTX_SPACE_LOCAL:
      val = nir_load_scratch(b, vec, bits, nir_iadd_imm(b, a.addr, a.base), .align_mul = align);
      break;
   default:
      return ptx_fail(pb, instr, "unsupported state space");
   }

   if (ptx_type_is_signed(type)) {
      unsigned reg_bits = dst_reg_bits(pb, &instr->ops[0]);
      if (reg_bits > bits)
         val = nir_i2iN(b, val, reg_bits);
   }
   ptx_store_reg(pb, &instr->ops[0], val);
   return !pb->failed;
}

static bool
emit_st(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum ptx_space space = ld_st_space(instr);
   if (space == PTX_SPACE_CONST || space == PTX_SPACE_PARAM)
      return ptx_fail(pb, instr, "unsupported store state space");
   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   if (!bits || type == PTX_TYPE_PRED)
      return ptx_fail(pb, instr, "unsupported store type");
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");

   unsigned vec = ld_st_vec(instr);
   struct address a;
   if (!compute_address(pb, instr, &instr->ops[0], space, &a))
      return false;

   nir_def *val = ptx_load_operand(pb, &instr->ops[1], type);
   if (!val)
      return false;
   if (val->num_components != vec)
      return ptx_fail(pb, instr, "store width mismatch");
   if (val->bit_size != bits)
      val = nir_u2uN(b, val, bits);

   unsigned align = bits / 8 * vec;
   unsigned mask = BITFIELD_MASK(vec);
   enum gl_access_qualifier access = cache_access(instr);
   switch (space) {
   case PTX_SPACE_GLOBAL:
   case PTX_SPACE_GENERIC:
      nir_build_store_global(b, val, a.addr, .write_mask = mask, .align_mul = align, .access = access);
      break;
   case PTX_SPACE_SHARED:
      nir_store_shared(b, val, nir_iadd_imm(b, a.addr, a.base), .write_mask = mask, .align_mul = align);
      break;
   case PTX_SPACE_LOCAL:
      nir_store_scratch(b, val, nir_iadd_imm(b, a.addr, a.base), .write_mask = mask, .align_mul = align);
      break;
   default:
      return ptx_fail(pb, instr, "unsupported state space");
   }
   return !pb->failed;
}

nir_block *
ptx_new_block(struct ptx_builder *pb)
{
   nir_function_impl *impl = pb->b.impl;
   nir_block *block = nir_block_create(impl);
   exec_list_push_tail(&impl->body, &block->cf_node.node);
   block->cf_node.parent = &impl->cf_node;
   return block;
}

/* Continues emission in a new block of the PTX program; staged mma operands do not carry over. */
static void
switch_block(struct ptx_builder *pb, nir_block *block)
{
   pb->b.cursor = nir_after_block(block);
   ptx_mma_run_reset(pb);
}

static bool
atom_op(const struct ptx_instr *instr, enum ptx_type type, nir_atomic_op *out)
{
   bool is_float = ptx_type_is_float(type);
   bool is_signed = ptx_type_is_signed(type);
   if (ptx_instr_has_mod(instr, ".add"))
      *out = is_float ? nir_atomic_op_fadd : nir_atomic_op_iadd;
   else if (ptx_instr_has_mod(instr, ".min"))
      *out = is_float ? nir_atomic_op_fmin : is_signed ? nir_atomic_op_imin : nir_atomic_op_umin;
   else if (ptx_instr_has_mod(instr, ".max"))
      *out = is_float ? nir_atomic_op_fmax : is_signed ? nir_atomic_op_imax : nir_atomic_op_umax;
   else if (ptx_instr_has_mod(instr, ".and"))
      *out = nir_atomic_op_iand;
   else if (ptx_instr_has_mod(instr, ".or"))
      *out = nir_atomic_op_ior;
   else if (ptx_instr_has_mod(instr, ".xor"))
      *out = nir_atomic_op_ixor;
   else if (ptx_instr_has_mod(instr, ".exch"))
      *out = nir_atomic_op_xchg;
   else if (ptx_instr_has_mod(instr, ".cas"))
      *out = nir_atomic_op_cmpxchg;
   else if (ptx_instr_has_mod(instr, ".inc"))
      *out = nir_atomic_op_inc_wrap;
   else if (ptx_instr_has_mod(instr, ".dec"))
      *out = nir_atomic_op_dec_wrap;
   else
      return false;
   return true;
}

static nir_def *
build_atomic(struct ptx_builder *pb, enum ptx_space space, const struct address *a, unsigned bits, nir_atomic_op op,
             nir_def *data, nir_def *cmp)
{
   nir_builder *b = &pb->b;
   bool shared = space == PTX_SPACE_SHARED;
   if (op == nir_atomic_op_cmpxchg) {
      return shared ? nir_shared_atomic_swap(b, bits, a->addr, cmp, data, .base = a->base, .atomic_op = op)
                    : nir_global_atomic_swap(b, bits, a->addr, cmp, data, .atomic_op = op);
   }
   return shared ? nir_shared_atomic(b, bits, a->addr, data, .base = a->base, .atomic_op = op)
                 : nir_global_atomic(b, bits, a->addr, data, .atomic_op = op);
}

static nir_def *
build_float_atomic_cas_loop(struct ptx_builder *pb, enum ptx_space space, const struct address *a, nir_atomic_op op,
                            nir_def *data)
{
   nir_builder *b = &pb->b;
   unsigned bits = data->bit_size;
   nir_def *addr = a->addr;
   if (space == PTX_SPACE_SHARED)
      addr = nir_iadd_imm(b, addr, a->base);
   struct address at = {.addr = addr, .base = 0};

   nir_def *initial = space == PTX_SPACE_SHARED ? nir_load_shared(b, 1, bits, addr, .align_mul = bits / 8)
                                                : nir_build_load_global(b, 1, bits, addr, .align_mul = bits / 8);

   nir_block *loop = ptx_new_block(pb);
   nir_block *after = ptx_new_block(pb);
   nir_block *pre = nir_cursor_current_block(b->cursor);
   nir_goto(b, loop);
   switch_block(pb, loop);

   nir_phi_instr *phi = nir_phi_instr_create(b->shader);
   nir_def_init(&phi->instr, &phi->def, 1, bits);
   nir_def *old = &phi->def;

   nir_def *updated;
   switch (op) {
   case nir_atomic_op_fadd:
      updated = nir_fadd(b, old, data);
      break;
   case nir_atomic_op_fmin:
      updated = nir_fmin(b, old, data);
      break;
   default:
      updated = nir_fmax(b, old, data);
      break;
   }
   nir_def *seen = build_atomic(pb, space, &at, bits, nir_atomic_op_cmpxchg, updated, old);
   nir_block *tail = nir_cursor_current_block(b->cursor);
   nir_goto_if(b, after, nir_ine(b, seen, old), loop);
   nir_phi_instr_add_src(phi, pre, initial);
   nir_phi_instr_add_src(phi, tail, seen);
   nir_instr_insert(nir_before_block(loop), &phi->instr);
   switch_block(pb, after);
   return old;
}

static bool
emit_atomic(struct ptx_builder *pb, const struct ptx_instr *instr, bool has_dst)
{
   enum ptx_space space = ld_st_space(instr);
   if (space != PTX_SPACE_GLOBAL && space != PTX_SPACE_GENERIC && space != PTX_SPACE_SHARED)
      return ptx_fail(pb, instr, "unsupported atomic state space");
   enum ptx_type type = ptx_instr_type(instr, 0);
   unsigned bits = ptx_type_bits(type);
   if (bits != 32 && bits != 64)
      return ptx_fail(pb, instr, "unsupported atomic type");

   nir_atomic_op op;
   if (!atom_op(instr, type, &op))
      return ptx_fail(pb, instr, "unsupported atomic operation");

   unsigned first = has_dst ? 1 : 0;
   bool is_cas = op == nir_atomic_op_cmpxchg;
   if (instr->num_ops != first + (is_cas ? 3u : 2u))
      return ptx_fail(pb, instr, "unexpected operand count");

   struct address a;
   if (!compute_address(pb, instr, &instr->ops[first], space, &a))
      return false;
   nir_def *data = ptx_load_operand(pb, &instr->ops[first + 1], type);
   if (!data)
      return false;
   nir_def *cmp = NULL;
   if (is_cas) {
      cmp = data;
      data = ptx_load_operand(pb, &instr->ops[first + 2], type);
      if (!data)
         return false;
   }

   nir_def *old;
   bool float_op = op == nir_atomic_op_fadd || op == nir_atomic_op_fmin || op == nir_atomic_op_fmax;
   if (float_op && !(pb->opts->hw_features & PTX_HW_FLOAT_ATOMICS))
      old = build_float_atomic_cas_loop(pb, space, &a, op, data);
   else
      old = build_atomic(pb, space, &a, bits, op, data, cmp);

   if (has_dst)
      ptx_store_reg(pb, &instr->ops[0], old);
   return !pb->failed;
}

static bool
emit_atom(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_atomic(pb, instr, true);
}

static bool
emit_red(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_atomic(pb, instr, false);
}

static bool
emit_bar(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   if (ptx_instr_has_mod(instr, ".warp"))
      return true;
   if (!ptx_instr_has_mod(instr, ".sync") || instr->num_ops != 1 || instr->ops[0].kind != PTX_OPERAND_IMM ||
       instr->ops[0].imm.bits != 0)
      return ptx_fail(pb, instr, "unsupported barrier form");
   nir_barrier(&pb->b, .execution_scope = SCOPE_WORKGROUP, .memory_scope = SCOPE_WORKGROUP,
               .memory_semantics = NIR_MEMORY_ACQ_REL, .memory_modes = nir_var_mem_shared | nir_var_mem_global);
   return true;
}

static bool
emit_membar(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   mesa_scope scope = ptx_instr_has_mod(instr, ".cta") ? SCOPE_WORKGROUP : SCOPE_DEVICE;
   nir_barrier(&pb->b, .execution_scope = SCOPE_NONE, .memory_scope = scope, .memory_semantics = NIR_MEMORY_ACQ_REL,
               .memory_modes = nir_var_mem_shared | nir_var_mem_global);
   return true;
}

static bool
geom_from_mods(const struct ptx_instr *instr, enum glsl_sampler_dim *dim, bool *is_array, unsigned *ncoords)
{
   static const struct {
      const char *mod;
      enum glsl_sampler_dim dim;
      bool is_array;
      unsigned ncoords;
   } table[] = {
      {".1d", GLSL_SAMPLER_DIM_1D, false, 1},  {".2d", GLSL_SAMPLER_DIM_2D, false, 2},
      {".3d", GLSL_SAMPLER_DIM_3D, false, 3},  {".a1d", GLSL_SAMPLER_DIM_1D, true, 2},
      {".a2d", GLSL_SAMPLER_DIM_2D, true, 3},
   };
   for (unsigned i = 0; i < ARRAY_SIZE(table); i++) {
      if (ptx_instr_has_mod(instr, table[i].mod)) {
         *dim = table[i].dim;
         *is_array = table[i].is_array;
         *ncoords = table[i].ncoords;
         return true;
      }
   }
   return false;
}

static nir_def *
load_handle(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_operand *op)
{
   if (op->kind != PTX_OPERAND_ADDR || !op->addr.base_reg || op->addr.offset) {
      ptx_fail(pb, instr, "expected [handle, {coords}]");
      return NULL;
   }
   nir_def *h = load_base_reg(pb, op);
   if (h && h->bit_size != 64) {
      ptx_fail(pb, instr, "texture handle must be a 64-bit register");
      return NULL;
   }
   return h;
}

static nir_def *
load_coords(struct ptx_builder *pb, const struct ptx_instr *instr, const struct ptx_operand *op, unsigned expected,
            enum ptx_type type)
{
   if (op->addr.num_coords < expected) {
      ptx_fail(pb, instr, "expected %u coordinates", expected);
      return NULL;
   }
   nir_def *c[4];
   for (unsigned i = 0; i < expected; i++) {
      c[i] = ptx_load_operand(pb, &op->addr.coords[i], type);
      if (!c[i])
         return NULL;
   }
   return nir_vec(&pb->b, c, expected);
}

static int
gather_component(const struct ptx_instr *instr)
{
   static const char *names[] = {".r", ".g", ".b", ".a"};
   for (unsigned i = 0; i < ARRAY_SIZE(names); i++)
      if (ptx_instr_has_mod(instr, names[i]))
         return i;
   return -1;
}

static bool
emit_tex(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   enum glsl_sampler_dim dim;
   bool is_array;
   unsigned ncoords;
   bool gather = strcmp(instr->opcode, "tld4") == 0;
   int component = gather ? gather_component(instr) : -1;
   if (gather && (component < 0 || ptx_instr_has_mod(instr, ".level")))
      return ptx_fail(pb, instr, "unsupported tld4 form");
   if (!geom_from_mods(instr, &dim, &is_array, &ncoords))
      return ptx_fail(pb, instr, "unsupported texture geometry");
   if (!ptx_instr_has_mod(instr, ".v4"))
      return ptx_fail(pb, instr, "only .v4 texture fetches are supported");

   enum ptx_type dtype = ptx_instr_type(instr, 0);
   enum ptx_type ctype = ptx_instr_type(instr, 1);
   if (ctype != PTX_TYPE_F32 && ctype != PTX_TYPE_S32)
      return ptx_fail(pb, instr, "only .f32 and .s32 texture coordinates are supported");
   bool fetch = ctype == PTX_TYPE_S32;
   bool has_level = ptx_instr_has_mod(instr, ".level");
   if (ptx_instr_has_mod(instr, ".grad"))
      return ptx_fail(pb, instr, "unsupported: tex.grad");
   if (instr->num_ops != (has_level ? 3u : 2u) || instr->ops[0].kind != PTX_OPERAND_VEC || instr->ops[0].vec.num != 4)
      return ptx_fail(pb, instr, "unsupported tex operand form");

   nir_def *handle = load_handle(pb, instr, &instr->ops[1]);
   if (!handle)
      return false;

   nir_def *coord;
   if (is_array) {
      nir_def *c[4];
      const struct ptx_operand *addr = &instr->ops[1];
      if (addr->addr.num_coords < ncoords)
         return ptx_fail(pb, instr, "expected %u coordinates", ncoords);
      nir_def *layer = ptx_load_operand(pb, &addr->addr.coords[0], PTX_TYPE_U32);
      if (!layer)
         return false;
      for (unsigned i = 1; i < ncoords; i++) {
         c[i - 1] = ptx_load_operand(pb, &addr->addr.coords[i], ctype);
         if (!c[i - 1])
            return false;
      }
      c[ncoords - 1] = fetch ? layer : nir_u2f32(b, layer);
      coord = nir_vec(b, c, ncoords);
   } else {
      coord = load_coords(pb, instr, &instr->ops[1], ncoords, ctype);
      if (!coord)
         return false;
   }

   nir_def *lod;
   if (has_level) {
      lod = ptx_load_operand(pb, &instr->ops[2], ctype);
      if (!lod)
         return false;
   } else {
      lod = fetch ? nir_imm_int(b, 0) : nir_imm_float(b, 0.0f);
   }

   nir_tex_instr *tex = nir_tex_instr_create(b->shader, fetch || gather ? 3 : 4);
   tex->op = gather ? nir_texop_tg4 : fetch ? nir_texop_txf : nir_texop_txl;
   if (gather)
      tex->component = component;
   tex->sampler_dim = dim;
   tex->is_array = is_array;
   tex->coord_components = ncoords;
   tex->dest_type = dtype == PTX_TYPE_S32 ? nir_type_int32 : dtype == PTX_TYPE_U32 ? nir_type_uint32 : nir_type_float32;
   tex->texture_non_uniform = true;
   tex->sampler_non_uniform = true;
   unsigned s = 0;
   tex->src[s++] = nir_tex_src_for_ssa(nir_tex_src_coord, coord);
   if (!gather)
      tex->src[s++] = nir_tex_src_for_ssa(nir_tex_src_lod, lod);
   tex->src[s++] = nir_tex_src_for_ssa(nir_tex_src_texture_handle, handle);
   if (!fetch)
      tex->src[s++] = nir_tex_src_for_ssa(nir_tex_src_sampler_handle, handle);
   nir_def_init(&tex->instr, &tex->def, 4, 32);
   nir_builder_instr_insert(b, &tex->instr);

   nir_def *result = &tex->def;
   if (dtype == PTX_TYPE_F16)
      result = nir_f2f16_rtne(b, result);
   ptx_store_reg(pb, &instr->ops[0], result);
   return !pb->failed;
}

/* Writes the bytes of val across texels of the surface's raw (single-channel) view, which the
 * driver provides for every texel size from 1 to 16 bytes. */
static void
emit_raw_surface_store(struct ptx_builder *pb, nir_def *handle, nir_def *log2_bpp, nir_def *c[4],
                       enum glsl_sampler_dim dim, bool is_array, nir_def *val, unsigned elem_bits)
{
   nir_builder *b = &pb->b;
   unsigned nbytes = val->num_components * elem_bits / 8;
   nir_def *words[4];
   unsigned nwords;
   if (elem_bits == 16) {
      nwords = DIV_ROUND_UP(val->num_components, 2);
      for (unsigned i = 0; i < nwords; i++) {
         nir_def *lo = nir_u2u32(b, nir_channel(b, val, 2 * i));
         nir_def *hi = 2 * i + 1 < val->num_components ? nir_u2u32(b, nir_channel(b, val, 2 * i + 1)) : nir_imm_int(b, 0);
         words[i] = nir_ior(b, lo, nir_ishl_imm(b, hi, 16));
      }
   } else {
      nwords = val->num_components;
      for (unsigned i = 0; i < nwords; i++)
         words[i] = nir_channel(b, val, i);
   }

   nir_def *raw_handle = nir_ptx_surface_raw_handle(b, handle);
   for (unsigned bpp = 1; bpp <= 16 && bpp <= nbytes; bpp *= 2) {
      nir_block *then_block = ptx_new_block(pb);
      nir_block *after = ptx_new_block(pb);
      nir_goto_if(b, then_block, nir_ieq_imm(b, log2_bpp, util_logbase2(bpp)), after);
      switch_block(pb, then_block);
      for (unsigned t = 0; t < nbytes / bpp; t++) {
         nir_def *texel[4] = {NULL, NULL, NULL, NULL};
         if (bpp <= 4) {
            unsigned byte = t * bpp;
            nir_def *w = words[byte / 4];
            texel[0] = bpp == 4 ? w : nir_iand_imm(b, nir_ushr_imm(b, w, (byte % 4) * 8), BITFIELD_MASK(bpp * 8));
         } else {
            for (unsigned k = 0; k < bpp / 4; k++)
               texel[k] = words[t * (bpp / 4) + k];
         }
         for (unsigned k = 0; k < 4; k++)
            if (!texel[k])
               texel[k] = nir_imm_int(b, 0);
         nir_def *coord = nir_vec4(b, nir_iadd_imm(b, c[0], t), c[1], c[2], c[3]);
         nir_bindless_image_store(b, raw_handle, coord, nir_imm_int(b, 0), nir_vec(b, texel, 4), nir_imm_int(b, 0),
                                  .image_dim = dim, .image_array = is_array, .format = PIPE_FORMAT_NONE,
                                  .access = ACCESS_NON_UNIFORM, .src_type = nir_type_uint32);
      }
      nir_goto(b, after);
      switch_block(pb, after);
      ptx_mma_flow_reset(pb);
   }
}

static bool
emit_surface(struct ptx_builder *pb, const struct ptx_instr *instr, bool is_store)
{
   nir_builder *b = &pb->b;
   enum glsl_sampler_dim dim;
   bool is_array;
   unsigned ncoords;
   bool formatted = ptx_instr_has_mod(instr, ".p");
   if (!formatted && !ptx_instr_has_mod(instr, ".b"))
      return ptx_fail(pb, instr, "unsupported surface access mode");
   if (!geom_from_mods(instr, &dim, &is_array, &ncoords))
      return ptx_fail(pb, instr, "unsupported surface geometry");
   unsigned elem_bits = ptx_instr_has_mod(instr, ".b32")   ? 32
                        : ptx_instr_has_mod(instr, ".b16") ? 16
                        : ptx_instr_has_mod(instr, ".b8")  ? 8
                                                           : 0;
   if (!elem_bits || (formatted && elem_bits != 32) || (elem_bits == 8 && !is_store))
      return ptx_fail(pb, instr, "unsupported surface element type");
   unsigned n = ptx_instr_has_mod(instr, ".v4") ? 4 : ptx_instr_has_mod(instr, ".v2") ? 2 : 1;
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");

   const struct ptx_operand *addr = &instr->ops[is_store ? 0 : 1];
   const struct ptx_operand *data = &instr->ops[is_store ? 1 : 0];
   nir_def *handle = load_handle(pb, instr, addr);
   if (!handle)
      return false;

   nir_def *c[4] = {NULL, NULL, NULL, NULL};
   if (addr->addr.num_coords < ncoords)
      return ptx_fail(pb, instr, "expected %u coordinates", ncoords);
   for (unsigned i = 0; i < ncoords; i++) {
      unsigned src_idx = is_array ? (i == ncoords - 1 ? 0 : i + 1) : i;
      c[i] = ptx_load_operand(pb, &addr->addr.coords[src_idx], PTX_TYPE_S32);
      if (!c[i])
         return false;
   }
   for (unsigned i = ncoords; i < 4; i++)
      c[i] = nir_imm_int(b, 0);
   nir_def *log2_bpp = NULL;
   if (!formatted) {
      log2_bpp = nir_ptx_surface_log2_bpp(b, handle);
      c[0] = nir_ishr(b, c[0], log2_bpp);
   }
   nir_def *coord = nir_vec(b, c, 4);

   if (is_store) {
      nir_def *val = ptx_load_operand(pb, data, elem_bits == 32 ? PTX_TYPE_B32 : PTX_TYPE_B16);
      if (!val)
         return false;
      if (val->num_components != n)
         return ptx_fail(pb, instr, "expected %u data registers", n);
      if (!formatted) {
         if (elem_bits == 8) {
            nir_def *bytes[4];
            for (unsigned i = 0; i < n; i++)
               bytes[i] = nir_iand_imm(b, nir_u2u32(b, nir_channel(b, val, i)), 0xff);
            nir_def *word = bytes[0];
            for (unsigned i = 1; i < n; i++)
               word = nir_ior(b, word, nir_ishl_imm(b, bytes[i], 8 * i));
            val = word;
            elem_bits = 8 * n;
         }
         emit_raw_surface_store(pb, handle, log2_bpp, c, dim, is_array, val, elem_bits);
         return !pb->failed;
      }
      if (elem_bits == 16)
         val = nir_f2f32(b, nir_u2u16(b, val));
      if (n < 4)
         val = nir_pad_vector_imm_int(b, val, 0, 4);
      nir_bindless_image_store(b, handle, coord, nir_imm_int(b, 0), val, nir_imm_int(b, 0), .image_dim = dim,
                               .image_array = is_array, .format = PIPE_FORMAT_NONE, .access = ACCESS_NON_UNIFORM,
                               .src_type = nir_type_float32);
      return !pb->failed;
   }

   nir_def *val = nir_bindless_image_load(b, 4, 32, handle, coord, nir_imm_int(b, 0), nir_imm_int(b, 0),
                                          .image_dim = dim, .image_array = is_array, .format = PIPE_FORMAT_NONE,
                                          .access = ACCESS_NON_UNIFORM, .dest_type = nir_type_float32);
   if (n < 4)
      val = nir_trim_vector(b, val, n);
   if (elem_bits == 16)
      val = nir_f2f16_rtne(b, val);
   ptx_store_reg(pb, data, val);
   return !pb->failed;
}

static bool
emit_sust(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_surface(pb, instr, true);
}

static bool
emit_suld(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   return emit_surface(pb, instr, false);
}

static nir_def *
warp_ballot(struct ptx_builder *pb, nir_def *pred)
{
   nir_builder *b = &pb->b;
   unsigned bits = pb->opts->subgroup_size == 32 ? 32 : 64;
   nir_def *ballot = nir_ballot(b, 1, bits, pred);
   if (bits == 32)
      return ballot;
   return nir_u2u32(b, nir_ushr(b, ballot, ptx_warp_base(pb)));
}

static bool
emit_shfl(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   bool has_pred = instr->num_ops >= 2 && instr->ops[1].second_dst;
   unsigned first = has_pred ? 2 : 1;
   if (instr->num_ops < first + 3)
      return ptx_fail(pb, instr, "expected a, b and c operands");

   nir_def *a = ptx_load_operand(pb, &instr->ops[first], PTX_TYPE_B32);
   nir_def *bv = ptx_load_operand(pb, &instr->ops[first + 1], PTX_TYPE_U32);
   nir_def *c = ptx_load_operand(pb, &instr->ops[first + 2], PTX_TYPE_U32);
   if (!a || !bv || !c)
      return false;

   nir_def *lane = ptx_warp_lane(pb);
   nir_def *bval = nir_iand_imm(b, bv, PTX_WARP_SIZE - 1);
   nir_def *clamp = nir_iand_imm(b, c, PTX_WARP_SIZE - 1);
   nir_def *segmask = nir_iand_imm(b, nir_ushr_imm(b, c, 8), PTX_WARP_SIZE - 1);
   nir_def *min_lane = nir_iand(b, lane, segmask);
   nir_def *max_lane = nir_ior(b, min_lane, nir_iand(b, clamp, nir_inot(b, segmask)));
   nir_def *j, *valid;

   if (ptx_instr_has_mod(instr, ".up")) {
      j = nir_isub(b, lane, bval);
      valid = nir_ige(b, j, max_lane);
   } else if (ptx_instr_has_mod(instr, ".down")) {
      j = nir_iadd(b, lane, bval);
      valid = nir_ige(b, max_lane, j);
   } else if (ptx_instr_has_mod(instr, ".bfly")) {
      j = nir_ixor(b, lane, bval);
      valid = nir_ige(b, max_lane, j);
   } else if (ptx_instr_has_mod(instr, ".idx")) {
      j = nir_ior(b, min_lane, nir_iand(b, bval, nir_inot(b, segmask)));
      valid = nir_ige(b, max_lane, j);
   } else {
      return ptx_fail(pb, instr, "unknown shuffle mode");
   }

   nir_def *src_lane = nir_iadd(b, ptx_warp_base(pb), nir_bcsel(b, valid, j, lane));
   ptx_store_reg(pb, &instr->ops[0], nir_shuffle(b, a, src_lane));
   if (has_pred)
      ptx_store_reg(pb, &instr->ops[1], valid);
   return !pb->failed;
}

static bool
emit_vote(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   nir_builder *b = &pb->b;
   if (instr->num_ops < 2)
      return ptx_fail(pb, instr, "expected a destination and a predicate");

   nir_def *pred = ptx_load_operand(pb, &instr->ops[1], PTX_TYPE_PRED);
   if (!pred)
      return false;

   nir_def *r;
   if (ptx_instr_has_mod(instr, ".ballot")) {
      r = warp_ballot(pb, pred);
   } else {
      nir_def *set = warp_ballot(pb, pred);
      nir_def *active = warp_ballot(pb, nir_imm_true(b));
      nir_def *any = nir_ine_imm(b, set, 0);
      nir_def *all = nir_ieq(b, set, active);
      if (ptx_instr_has_mod(instr, ".any"))
         r = any;
      else if (ptx_instr_has_mod(instr, ".all"))
         r = all;
      else if (ptx_instr_has_mod(instr, ".uni"))
         r = nir_ior(b, all, nir_inot(b, any));
      else
         return ptx_fail(pb, instr, "unknown vote mode");
   }
   ptx_store_reg(pb, &instr->ops[0], r);
   return !pb->failed;
}

static bool
emit_activemask(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   if (instr->num_ops != 1)
      return ptx_fail(pb, instr, "expected a destination");
   ptx_store_reg(pb, &instr->ops[0], warp_ballot(pb, nir_imm_true(&pb->b)));
   return !pb->failed;
}

/* Generic addresses are global addresses, so the conversion is a register copy. */
static bool
emit_cvta(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   if (instr->num_ops != 2)
      return ptx_fail(pb, instr, "expected two operands");
   if (!ptx_instr_has_mod(instr, ".global"))
      return ptx_fail(pb, instr, "only global <-> generic conversions are supported");

   enum ptx_type type = ptx_instr_type(instr, 0);
   if (ptx_type_bits(type) != pb->mod->address_size)
      return ptx_fail(pb, instr, "address size mismatch");

   nir_def *val = ptx_load_operand(pb, &instr->ops[1], type);
   if (!val)
      return false;
   ptx_store_reg(pb, &instr->ops[0], val);
   return !pb->failed;
}

static const struct {
   const char *name;
   ptx_emit_fn emit;
} instr_table[] = {
   {"mov", emit_mov},
   {"cvta", emit_cvta},
   {"shfl", emit_shfl},
   {"vote", emit_vote},
   {"activemask", emit_activemask},
   {"mma", ptx_emit_mma},
   {"movmatrix", ptx_emit_movmatrix},
   {"wmma", ptx_emit_wmma},
   {"ldmatrix", ptx_emit_ldmatrix},
   {"cp", ptx_emit_cp_async},
   {"ld", emit_ld},
   {"st", emit_st},
   {"atom", emit_atom},
   {"red", emit_red},
   {"bar", emit_bar},
   {"barrier", emit_bar},
   {"membar", emit_membar},
   {"fence", emit_membar},
   {"tex", emit_tex},
   {"tld4", emit_tex},
   {"sust", emit_sust},
   {"suld", emit_suld},
};

static bool
emit_instr(struct ptx_builder *pb, const struct ptx_instr *instr)
{
   ptx_emit_fn emit = ptx_alu_emitter(instr->opcode);
   for (unsigned i = 0; !emit && i < ARRAY_SIZE(instr_table); i++)
      if (strcmp(instr_table[i].name, instr->opcode) == 0)
         emit = instr_table[i].emit;
   if (!emit)
      return ptx_fail(pb, instr, "unsupported opcode");
   return emit(pb, instr);
}

static nir_block *
label_block(struct ptx_builder *pb, const struct ptx_instr *instr, const char *name)
{
   struct hash_entry *he = _mesa_hash_table_search(pb->labels, name);
   if (!he) {
      ptx_fail(pb, instr, "undefined label %s", name);
      return NULL;
   }
   return he->data;
}

/* Jumps to target when the guard holds and returns the fallthrough block, now current. */
static nir_block *
branch_on_guard(struct ptx_builder *pb, const struct ptx_instr *instr, nir_block *target)
{
   nir_def *cond = ptx_load_operand(pb, instr->guard, PTX_TYPE_PRED);
   if (!cond)
      return NULL;
   nir_block *fallthrough = ptx_new_block(pb);
   nir_goto_if(&pb->b, target, cond, fallthrough);
   switch_block(pb, fallthrough);
   return fallthrough;
}

static bool
emit_entry(struct ptx_builder *pb)
{
   const struct ptx_entry *entry = pb->entry;
   nir_function_impl *impl = pb->b.impl;
   nir_block *exit_block = impl->end_block;

   impl->structured = false;

   for (unsigned i = 0; i < entry->num_items; i++) {
      if (!entry->items[i].is_label)
         continue;
      if (_mesa_hash_table_search(pb->labels, entry->items[i].label))
         return ptx_fail(pb, NULL, "duplicate label %s", entry->items[i].label);
      _mesa_hash_table_insert(pb->labels, entry->items[i].label, ptx_new_block(pb));
   }

   nir_block *cur = nir_start_block(impl);
   switch_block(pb, cur);
   ptx_mma_analyze(pb);
   if (pb->failed)
      return false;

   for (unsigned i = 0; i < entry->num_items; i++) {
      const struct ptx_block_item *item = &entry->items[i];

      if (item->is_label) {
         nir_block *target = label_block(pb, NULL, item->label);
         if (!nir_block_ends_in_jump(cur))
            nir_goto(&pb->b, target);
         cur = target;
         switch_block(pb, cur);
         ptx_mma_flow_reset(pb);
         continue;
      }

      if (nir_block_ends_in_jump(cur)) {
         cur = ptx_new_block(pb);
         switch_block(pb, cur);
      }

      const struct ptx_instr *instr = &item->instr;
      pb->cur_instr = instr;
      bool is_bra = strcmp(instr->opcode, "bra") == 0;
      bool is_ret = strcmp(instr->opcode, "ret") == 0 || strcmp(instr->opcode, "exit") == 0 ||
                    strcmp(instr->opcode, "trap") == 0;

      if (!is_bra && !is_ret) {
         ptx_mma_before_instr(pb, instr);
         if (pb->failed)
            return false;
         cur = nir_cursor_current_block(pb->b.cursor);
      }

      nir_block *target = NULL;
      if (is_bra) {
         if (instr->num_ops != 1 || instr->ops[0].kind != PTX_OPERAND_IDENT)
            return ptx_fail(pb, instr, "expected a label");
         target = label_block(pb, instr, instr->ops[0].name);
         if (!target)
            return false;
      } else if (is_ret) {
         target = exit_block;
      }

      if (!instr->guard) {
         if (target) {
            nir_goto(&pb->b, target);
            continue;
         }
         if (!emit_instr(pb, instr))
            return false;
         cur = nir_cursor_current_block(pb->b.cursor);
         continue;
      }

      bool guarded_instr = !target;
      if (guarded_instr)
         target = ptx_new_block(pb);
      nir_block *fallthrough = branch_on_guard(pb, instr, target);
      if (!fallthrough)
         return false;
      if (guarded_instr) {
         switch_block(pb, target);
         if (!emit_instr(pb, instr))
            return false;
         nir_goto(&pb->b, fallthrough);
         switch_block(pb, fallthrough);
      }
      cur = fallthrough;
   }

   if (!nir_block_ends_in_jump(cur))
      nir_goto(&pb->b, exit_block);

   return !pb->failed;
}

nir_shader *
ptx_to_nir(const struct ptx_module *mod, const char *entry_point_name, const struct ptx_to_nir_options *options,
           const nir_shader_compiler_options *nir_options)
{
   int idx = ptx_module_find_entry(mod, entry_point_name);
   if (idx < 0) {
      mesa_loge("ptx: entry point %s not found", entry_point_name);
      return NULL;
   }

   struct ptx_builder pb = {0};
   pb.mem_ctx = ralloc_context(NULL);
   pb.mod = mod;
   pb.entry = &mod->entries[idx];
   pb.opts = options;
   pb.b = nir_builder_init_simple_shader(MESA_SHADER_KERNEL, nir_options, "%s", entry_point_name);
   pb.b.fp_math_ctrl = nir_fp_preserve_sz_inf_nan | nir_fp_no_reassoc;
   pb.regs = ptx_reg_table_create(pb.mem_ctx);
   pb.labels = _mesa_hash_table_create(pb.mem_ctx, _mesa_hash_string, _mesa_key_string_equal);
   pb.params = rzalloc_array(pb.mem_ctx, nir_variable *, MAX2(pb.entry->num_params, 1));

   nir_shader *shader = pb.b.shader;
   shader->info.workgroup_size_variable = true;
   shader->info.cs.ptr_size = mod->address_size ? mod->address_size : 64;
   shader->info.shared_size = pb.entry->shared_size + options->dynamic_shared_bytes;
   shader->scratch_size = pb.entry->local_size;
   shader->num_uniforms = pb.entry->params_size;

   bool ok = emit_entry(&pb) && !pb.failed;
   unsigned mma_shared_end = ptx_mma_shared_end(&pb);
   ralloc_free(pb.mem_ctx);

   if (!ok) {
      ralloc_free(shader);
      return NULL;
   }

   shader->info.cs.has_cooperative_matrix = mma_shared_end != 0;
   if (mma_shared_end)
      shader->info.shared_size = mma_shared_end;
   if (options->probe)
      return shader;
   nir_lower_goto_ifs(shader);
   nir_lower_vars_to_ssa(shader);
   nir_remove_dead_variables(shader, nir_var_function_temp, NULL);
   nir_validate_shader(shader, "after ptx_to_nir");

   if (ptx_debug_flags() & PTX_DEBUG_NIR)
      nir_print_shader(shader, stderr);

   return shader;
}
