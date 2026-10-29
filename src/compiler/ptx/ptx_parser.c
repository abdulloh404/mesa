/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "util/log.h"
#include "util/macros.h"
#include "util/ralloc.h"
#include "util/u_dynarray.h"

#include "ptx_private.h"

#define PTX_PARAM_ALIGN 16

struct reg_binding {
   const char *name;
   const char *unique;
};

struct alloc_cursors {
   uint32_t shared, local, constant;
};

struct ptx_parser {
   struct ptx_lexer lex;
   struct ptx_token tok;
   struct ptx_module *mod;
   struct util_dynarray bindings;
   struct util_dynarray scope_marks;
   unsigned next_unique;
   bool failed;
   char err[256];
};

static const struct {
   const char *name;
   unsigned bits;
   bool is_float, is_signed;
} type_info[PTX_TYPE_COUNT] = {
   [PTX_TYPE_PRED] = {".pred", 1},
   [PTX_TYPE_B8] = {".b8", 8},
   [PTX_TYPE_B16] = {".b16", 16},
   [PTX_TYPE_B32] = {".b32", 32},
   [PTX_TYPE_B64] = {".b64", 64},
   [PTX_TYPE_U8] = {".u8", 8},
   [PTX_TYPE_U16] = {".u16", 16},
   [PTX_TYPE_U32] = {".u32", 32},
   [PTX_TYPE_U64] = {".u64", 64},
   [PTX_TYPE_S8] = {".s8", 8, false, true},
   [PTX_TYPE_S16] = {".s16", 16, false, true},
   [PTX_TYPE_S32] = {".s32", 32, false, true},
   [PTX_TYPE_S64] = {".s64", 64, false, true},
   [PTX_TYPE_F16] = {".f16", 16, true},
   [PTX_TYPE_F16X2] = {".f16x2", 32, true},
   [PTX_TYPE_BF16] = {".bf16", 16, true},
   [PTX_TYPE_F32] = {".f32", 32, true},
   [PTX_TYPE_F64] = {".f64", 64, true},
   [PTX_TYPE_E4M3X2] = {".e4m3x2", 16, true},
   [PTX_TYPE_E5M2X2] = {".e5m2x2", 16, true},
   [PTX_TYPE_E4M3] = {".e4m3", 8, true},
   [PTX_TYPE_E5M2] = {".e5m2", 8, true},
};

static enum ptx_type
type_from_token(const char *start, unsigned len)
{
   for (unsigned i = PTX_TYPE_NONE + 1; i < PTX_TYPE_COUNT; i++)
      if (strlen(type_info[i].name) == len && memcmp(type_info[i].name, start, len) == 0)
         return i;
   return PTX_TYPE_NONE;
}

enum ptx_type
ptx_type_from_name(const char *name)
{
   return type_from_token(name, strlen(name));
}

unsigned
ptx_type_bits(enum ptx_type t)
{
   return type_info[t].bits;
}

bool
ptx_type_is_float(enum ptx_type t)
{
   return type_info[t].is_float;
}

bool
ptx_type_is_signed(enum ptx_type t)
{
   return type_info[t].is_signed;
}

static void PRINTFLIKE(2, 3)
parse_error(struct ptx_parser *p, const char *fmt, ...)
{
   if (p->failed)
      return;
   p->failed = true;
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(p->err, sizeof(p->err), fmt, ap);
   va_end(ap);
   mesa_loge("ptx: %u:%u: %s", p->tok.line, p->tok.col, p->err);
}

static void
next(struct ptx_parser *p)
{
   if (p->failed)
      return;
   if (!ptx_lexer_next(&p->lex, &p->tok, p->err, sizeof(p->err))) {
      p->failed = true;
      mesa_loge("ptx: %s", p->err);
      p->tok.type = PTX_TOK_EOF;
   }
}

static char *
tok_str(struct ptx_parser *p)
{
   return ralloc_strndup(p->mod->mem_ctx, p->tok.start, p->tok.len);
}

static bool
tok_is_punct(struct ptx_parser *p, char c)
{
   return p->tok.type == PTX_TOK_PUNCT && p->tok.punct == c;
}

static bool
tok_is(struct ptx_parser *p, enum ptx_token_type type, const char *text)
{
   return p->tok.type == type && strlen(text) == p->tok.len && memcmp(p->tok.start, text, p->tok.len) == 0;
}

static bool
tok_is_directive(struct ptx_parser *p, const char *name)
{
   return tok_is(p, PTX_TOK_DIRECTIVE, name);
}

static bool
accept_punct(struct ptx_parser *p, char c)
{
   if (tok_is_punct(p, c)) {
      next(p);
      return true;
   }
   return false;
}

static void
expect_punct(struct ptx_parser *p, char c)
{
   if (!accept_punct(p, c))
      parse_error(p, "expected '%c'", c);
}

static uint64_t
expect_int(struct ptx_parser *p)
{
   if (p->tok.type != PTX_TOK_INT) {
      parse_error(p, "expected integer");
      return 0;
   }
   uint64_t v = p->tok.u;
   next(p);
   return v;
}

static enum ptx_type
tok_type(struct ptx_parser *p)
{
   if (p->tok.type != PTX_TOK_DIRECTIVE)
      return PTX_TYPE_NONE;
   return type_from_token(p->tok.start, p->tok.len);
}

static unsigned
tok_vec(struct ptx_parser *p)
{
   if (tok_is_directive(p, ".v2"))
      return 2;
   if (tok_is_directive(p, ".v4"))
      return 4;
   if (tok_is_directive(p, ".v8"))
      return 8;
   return 0;
}

static void
split_reg(struct ptx_parser *p, const char **prefix, unsigned *index)
{
   const struct ptx_token *tok = &p->tok;
   unsigned n = tok->len;
   while (n > 0 && isdigit((unsigned char)tok->start[n - 1]))
      n--;
   *prefix = ralloc_strndup(p->mod->mem_ctx, tok->start, n);
   *index = 0;
   for (unsigned i = n; i < tok->len; i++)
      *index = *index * 10 + (tok->start[i] - '0');
}

static void
skip_statement(struct ptx_parser *p)
{
   while (!p->failed && p->tok.type != PTX_TOK_EOF && !tok_is_punct(p, ';'))
      next(p);
   accept_punct(p, ';');
}

static void
skip_loc(struct ptx_parser *p)
{
   next(p);
   while (p->tok.type == PTX_TOK_INT || p->tok.type == PTX_TOK_IDENT)
      next(p);
}

static void
skip_section(struct ptx_parser *p)
{
   next(p);
   while (!p->failed && p->tok.type != PTX_TOK_EOF && !tok_is_punct(p, '{') && !tok_is_directive(p, ".visible") &&
          !tok_is_directive(p, ".entry") && !tok_is_directive(p, ".section"))
      next(p);
   if (!accept_punct(p, '{'))
      return;
   unsigned depth = 1;
   while (!p->failed && p->tok.type != PTX_TOK_EOF && depth) {
      if (tok_is_punct(p, '{'))
         depth++;
      else if (tok_is_punct(p, '}'))
         depth--;
      next(p);
   }
}

static void
push_scope(struct ptx_parser *p)
{
   unsigned n = util_dynarray_num_elements(&p->bindings, struct reg_binding);
   util_dynarray_append_typed(&p->scope_marks, unsigned, n);
}

static void
pop_scope(struct ptx_parser *p)
{
   if (!util_dynarray_num_elements(&p->scope_marks, unsigned))
      return;
   unsigned n = util_dynarray_pop(&p->scope_marks, unsigned);
   p->bindings.size = n * sizeof(struct reg_binding);
}

/* Block-scoped registers get a unique "name@N" so that the entry has a flat register namespace. */
static const char *
bind_scoped_reg(struct ptx_parser *p, const char *name)
{
   struct reg_binding bind;
   bind.name = name;
   bind.unique = ralloc_asprintf(p->mod->mem_ctx, "%s@%u", name, p->next_unique++);
   util_dynarray_append_typed(&p->bindings, struct reg_binding, bind);
   return bind.unique;
}

static const char *
lookup_scoped_reg(struct ptx_parser *p, const char *start, unsigned len)
{
   unsigned n = util_dynarray_num_elements(&p->bindings, struct reg_binding);
   for (unsigned i = n; i > 0; i--) {
      const struct reg_binding *bind = util_dynarray_element(&p->bindings, struct reg_binding, i - 1);
      if (strlen(bind->name) == len && memcmp(bind->name, start, len) == 0)
         return bind->unique;
   }
   return NULL;
}

/* Consumes one of ".align N", a type or ".vN"; a NULL align ignores ".align". */
static bool
parse_decl_mod(struct ptx_parser *p, enum ptx_type *type, unsigned *vec, unsigned *align)
{
   if (tok_is_directive(p, ".align")) {
      next(p);
      uint64_t a = expect_int(p);
      if (align)
         *align = a;
      return true;
   }
   enum ptx_type t = tok_type(p);
   if (t != PTX_TYPE_NONE) {
      *type = t;
      next(p);
      return true;
   }
   unsigned v = tok_vec(p);
   if (v) {
      *vec = v;
      next(p);
      return true;
   }
   return false;
}

static unsigned
elem_bytes(enum ptx_type type)
{
   return MAX2(ptx_type_bits(type) / 8, 1);
}

static void
parse_initializer(struct ptx_parser *p, struct util_dynarray *vals)
{
   if (accept_punct(p, '{')) {
      while (!p->failed && !tok_is_punct(p, '}')) {
         parse_initializer(p, vals);
         if (!accept_punct(p, ','))
            break;
      }
      expect_punct(p, '}');
      return;
   }

   bool negate = accept_punct(p, '-');
   uint64_t v;
   switch (p->tok.type) {
   case PTX_TOK_INT:
      v = negate ? -p->tok.u : p->tok.u;
      break;
   case PTX_TOK_F32: {
      float f = negate ? -p->tok.f32 : p->tok.f32;
      uint32_t bits;
      memcpy(&bits, &f, sizeof(bits));
      v = bits;
      break;
   }
   case PTX_TOK_F64: {
      double d = negate ? -p->tok.f64 : p->tok.f64;
      memcpy(&v, &d, sizeof(v));
      break;
   }
   default:
      parse_error(p, "unsupported: non-literal variable initializer");
      return;
   }
   next(p);
   util_dynarray_append_typed(vals, uint64_t, v);
}

static bool
parse_var_decl(struct ptx_parser *p, enum ptx_space space, struct ptx_var_decl *out, struct alloc_cursors *cursors)
{
   memset(out, 0, sizeof(*out));
   out->space = space;
   out->vec = 1;
   out->array_len = 1;

   while (parse_decl_mod(p, &out->type, &out->vec, &out->align))
      ;

   if (out->type == PTX_TYPE_NONE) {
      parse_error(p, "expected variable type");
      return false;
   }
   if (p->tok.type != PTX_TOK_IDENT) {
      parse_error(p, "expected variable name");
      return false;
   }
   out->name = tok_str(p);
   next(p);

   if (accept_punct(p, '[')) {
      if (p->tok.type == PTX_TOK_INT)
         out->array_len = expect_int(p);
      else if (space == PTX_SPACE_SHARED)
         out->array_len = 0;
      else
         parse_error(p, "unsupported: unsized array");
      expect_punct(p, ']');
   }

   if (accept_punct(p, '=')) {
      struct util_dynarray vals;
      util_dynarray_init(&vals, p->mod->mem_ctx);
      parse_initializer(p, &vals);
      out->init = vals.data;
      out->num_init = util_dynarray_num_elements(&vals, uint64_t);
   }
   expect_punct(p, ';');

   if (!out->align)
      out->align = elem_bytes(out->type) * out->vec;
   uint32_t size = elem_bytes(out->type) * out->vec * out->array_len;

   uint32_t *cursor = NULL;
   if (space == PTX_SPACE_SHARED)
      cursor = &cursors->shared;
   else if (space == PTX_SPACE_LOCAL)
      cursor = &cursors->local;
   else if (space == PTX_SPACE_CONST || space == PTX_SPACE_GLOBAL)
      cursor = &cursors->constant;
   if (cursor) {
      *cursor = ALIGN_POT(*cursor, out->align);
      out->offset = *cursor;
      *cursor += size;
   }
   return !p->failed;
}

static bool
parse_param(struct ptx_parser *p, struct ptx_param *param)
{
   memset(param, 0, sizeof(*param));
   param->vec = 1;
   param->array_len = 1;
   if (!tok_is_directive(p, ".param")) {
      parse_error(p, "expected .param");
      return false;
   }
   next(p);

   bool after_ptr = false;
   for (;;) {
      if (tok_is_directive(p, ".ptr")) {
         after_ptr = true;
         next(p);
         continue;
      }
      if (tok_is_directive(p, ".global") || tok_is_directive(p, ".shared") || tok_is_directive(p, ".const") ||
          tok_is_directive(p, ".local")) {
         next(p);
         continue;
      }
      if (!parse_decl_mod(p, &param->type, &param->vec, after_ptr ? NULL : &param->info.align))
         break;
   }

   if (param->type == PTX_TYPE_NONE) {
      parse_error(p, "expected parameter type");
      return false;
   }
   if (p->tok.type != PTX_TOK_IDENT) {
      parse_error(p, "expected parameter name");
      return false;
   }
   param->info.name = tok_str(p);
   next(p);
   if (accept_punct(p, '[')) {
      param->array_len = expect_int(p);
      expect_punct(p, ']');
   }

   param->info.size = elem_bytes(param->type) * param->vec * param->array_len;
   if (!param->info.align)
      param->info.align = elem_bytes(param->type) * param->vec;
   return !p->failed;
}

static void parse_operand(struct ptx_parser *p, struct ptx_operand *op);

static void
parse_vector(struct ptx_parser *p, struct ptx_operand *op)
{
   struct util_dynarray elems;
   util_dynarray_init(&elems, p->mod->mem_ctx);
   expect_punct(p, '{');
   while (!p->failed && !tok_is_punct(p, '}')) {
      struct ptx_operand e;
      parse_operand(p, &e);
      util_dynarray_append_typed(&elems, struct ptx_operand, e);
      if (!accept_punct(p, ','))
         break;
   }
   expect_punct(p, '}');
   op->kind = PTX_OPERAND_VEC;
   op->vec.num = util_dynarray_num_elements(&elems, struct ptx_operand);
   op->vec.elems = elems.data;
}

static void
parse_address(struct ptx_parser *p, struct ptx_operand *op)
{
   op->kind = PTX_OPERAND_ADDR;
   if (p->tok.type == PTX_TOK_REG) {
      split_reg(p, &op->addr.base_reg, &op->index);
      next(p);
   } else if (p->tok.type == PTX_TOK_IDENT) {
      op->addr.base_name = tok_str(p);
      next(p);
   } else {
      parse_error(p, "expected address base");
      return;
   }

   if (accept_punct(p, '+')) {
      if (p->tok.type != PTX_TOK_INT) {
         parse_error(p, "expected address offset");
         return;
      }
      op->addr.offset = (int64_t)p->tok.u;
      next(p);
   } else if (p->tok.type == PTX_TOK_INT && (int64_t)p->tok.u < 0) {
      op->addr.offset = (int64_t)p->tok.u;
      next(p);
   }

   if (accept_punct(p, ',')) {
      struct ptx_operand coords;
      parse_vector(p, &coords);
      op->addr.coords = coords.vec.elems;
      op->addr.num_coords = coords.vec.num;
   }

   expect_punct(p, ']');
}

static void
parse_operand(struct ptx_parser *p, struct ptx_operand *op)
{
   memset(op, 0, sizeof(*op));

   if (accept_punct(p, '-') || accept_punct(p, '!'))
      op->negate = true;

   switch (p->tok.type) {
   case PTX_TOK_REG:
      op->kind = PTX_OPERAND_REG;
      split_reg(p, &op->name, &op->index);
      next(p);
      return;
   case PTX_TOK_SPECIAL_REG:
      op->kind = PTX_OPERAND_SPECIAL;
      op->name = tok_str(p);
      next(p);
      return;
   case PTX_TOK_INT:
      op->kind = PTX_OPERAND_IMM;
      op->imm.bits = p->tok.u;
      next(p);
      return;
   case PTX_TOK_F32: {
      op->kind = PTX_OPERAND_IMM;
      uint32_t bits;
      memcpy(&bits, &p->tok.f32, sizeof(bits));
      op->imm.bits = bits;
      op->imm.is_f32 = true;
      next(p);
      return;
   }
   case PTX_TOK_F64: {
      op->kind = PTX_OPERAND_IMM;
      uint64_t bits;
      memcpy(&bits, &p->tok.f64, sizeof(bits));
      op->imm.bits = bits;
      op->imm.is_f64 = true;
      next(p);
      return;
   }
   case PTX_TOK_IDENT: {
      const char *scoped = lookup_scoped_reg(p, p->tok.start, p->tok.len);
      if (scoped) {
         op->kind = PTX_OPERAND_REG;
         op->name = scoped;
         op->index = 0;
         next(p);
         return;
      }
      op->kind = PTX_OPERAND_IDENT;
      op->name = tok_str(p);
      next(p);
      return;
   }
   case PTX_TOK_PUNCT:
      break;
   default:
      parse_error(p, "unexpected token in operand");
      return;
   }

   if (tok_is_punct(p, '{'))
      parse_vector(p, op);
   else if (accept_punct(p, '['))
      parse_address(p, op);
   else
      parse_error(p, "unexpected token in operand");
}

static void
parse_guard(struct ptx_parser *p, struct ptx_instr *instr)
{
   struct ptx_operand *guard = rzalloc(p->mod->mem_ctx, struct ptx_operand);
   guard->kind = PTX_OPERAND_REG;
   guard->negate = accept_punct(p, '!');
   if (p->tok.type != PTX_TOK_REG) {
      parse_error(p, "expected guard predicate");
      return;
   }
   split_reg(p, &guard->name, &guard->index);
   next(p);
   instr->guard = guard;
}

static void
parse_instr(struct ptx_parser *p, struct ptx_instr *instr)
{
   memset(instr, 0, sizeof(*instr));
   instr->line = p->tok.line;
   instr->col = p->tok.col;

   if (accept_punct(p, '@'))
      parse_guard(p, instr);

   if (p->tok.type != PTX_TOK_IDENT) {
      parse_error(p, "expected instruction");
      return;
   }
   instr->opcode = tok_str(p);
   if (strcmp(instr->opcode, "call") == 0) {
      parse_error(p, "unsupported: device function calls");
      return;
   }
   next(p);

   struct util_dynarray mods;
   util_dynarray_init(&mods, p->mod->mem_ctx);
   while (p->tok.type == PTX_TOK_DIRECTIVE) {
      const char *m = tok_str(p);
      util_dynarray_append_typed(&mods, const char *, m);
      next(p);
   }
   instr->mods = mods.data;
   instr->num_mods = util_dynarray_num_elements(&mods, const char *);

   struct util_dynarray ops;
   util_dynarray_init(&ops, p->mod->mem_ctx);
   while (!p->failed && !tok_is_punct(p, ';')) {
      struct ptx_operand op;
      parse_operand(p, &op);
      util_dynarray_append_typed(&ops, struct ptx_operand, op);
      if (accept_punct(p, ','))
         continue;
      if (accept_punct(p, '|')) {
         struct ptx_operand second;
         parse_operand(p, &second);
         second.second_dst = true;
         util_dynarray_append_typed(&ops, struct ptx_operand, second);
         if (accept_punct(p, ','))
            continue;
      }
      break;
   }
   expect_punct(p, ';');
   instr->ops = ops.data;
   instr->num_ops = util_dynarray_num_elements(&ops, struct ptx_operand);
}

static bool
parse_reg_decls(struct ptx_parser *p, struct util_dynarray *regs)
{
   next(p);
   enum ptx_type type = tok_type(p);
   if (type == PTX_TYPE_NONE) {
      parse_error(p, "expected register type");
      return false;
   }
   next(p);
   do {
      struct ptx_reg_decl decl = {.type = type};
      if (p->tok.type == PTX_TOK_REG) {
         decl.prefix = tok_str(p);
      } else if (p->tok.type == PTX_TOK_IDENT) {
         decl.prefix = bind_scoped_reg(p, tok_str(p));
      } else {
         parse_error(p, "expected register name");
         return false;
      }
      next(p);
      if (accept_punct(p, '<')) {
         decl.count = expect_int(p);
         expect_punct(p, '>');
      }
      util_dynarray_append_typed(regs, struct ptx_reg_decl, decl);
   } while (!p->failed && accept_punct(p, ','));
   expect_punct(p, ';');
   return !p->failed;
}

static bool
parse_entry_params(struct ptx_parser *p, struct ptx_entry *entry)
{
   struct util_dynarray params;
   util_dynarray_init(&params, p->mod->mem_ctx);
   uint32_t cursor = 0;
   if (accept_punct(p, '(')) {
      while (!p->failed && !tok_is_punct(p, ')')) {
         struct ptx_param param;
         if (!parse_param(p, &param))
            return false;
         cursor = ALIGN_POT(cursor, param.info.align);
         param.info.offset = cursor;
         cursor += param.info.size;
         util_dynarray_append_typed(&params, struct ptx_param, param);
         if (!accept_punct(p, ','))
            break;
      }
      expect_punct(p, ')');
   }
   entry->params = params.data;
   entry->num_params = util_dynarray_num_elements(&params, struct ptx_param);
   entry->params_size = ALIGN_POT(cursor, PTX_PARAM_ALIGN);
   return !p->failed;
}

static void
parse_entry_directives(struct ptx_parser *p, struct ptx_entry *entry)
{
   while (p->tok.type == PTX_TOK_DIRECTIVE || p->tok.type == PTX_TOK_INT || p->tok.type == PTX_TOK_STRING ||
          tok_is_punct(p, ',')) {
      if (tok_is_directive(p, ".maxntid") || tok_is_directive(p, ".reqntid")) {
         next(p);
         entry->max_threads[0] = entry->max_threads[1] = entry->max_threads[2] = 1;
         for (unsigned i = 0; i < 3 && p->tok.type == PTX_TOK_INT; i++) {
            entry->max_threads[i] = expect_int(p);
            if (!accept_punct(p, ','))
               break;
         }
         continue;
      }
      next(p);
   }
}

static bool
parse_entry(struct ptx_parser *p, struct ptx_entry *entry, uint32_t module_shared_size)
{
   memset(entry, 0, sizeof(*entry));
   if (p->tok.type != PTX_TOK_IDENT) {
      parse_error(p, "expected entry name");
      return false;
   }
   entry->name = tok_str(p);
   next(p);

   if (!parse_entry_params(p, entry))
      return false;
   parse_entry_directives(p, entry);
   expect_punct(p, '{');

   struct util_dynarray regs, vars, items;
   util_dynarray_init(&regs, p->mod->mem_ctx);
   util_dynarray_init(&vars, p->mod->mem_ctx);
   util_dynarray_init(&items, p->mod->mem_ctx);
   struct alloc_cursors cursors = {.shared = module_shared_size};
   unsigned depth = 0;

   while (!p->failed && !(depth == 0 && tok_is_punct(p, '}'))) {
      if (p->tok.type == PTX_TOK_EOF) {
         parse_error(p, "unexpected end of input in entry");
         return false;
      }
      if (accept_punct(p, '{')) {
         depth++;
         push_scope(p);
         continue;
      }
      if (accept_punct(p, '}')) {
         depth--;
         pop_scope(p);
         continue;
      }
      if (tok_is_directive(p, ".pragma")) {
         skip_statement(p);
         continue;
      }
      if (tok_is_directive(p, ".reg")) {
         if (!parse_reg_decls(p, &regs))
            return false;
         continue;
      }
      if (tok_is_directive(p, ".shared") || tok_is_directive(p, ".local")) {
         enum ptx_space space = tok_is_directive(p, ".shared") ? PTX_SPACE_SHARED : PTX_SPACE_LOCAL;
         next(p);
         struct ptx_var_decl var;
         if (!parse_var_decl(p, space, &var, &cursors))
            return false;
         util_dynarray_append_typed(&vars, struct ptx_var_decl, var);
         continue;
      }
      if (tok_is_directive(p, ".loc")) {
         skip_loc(p);
         continue;
      }
      if (p->tok.type == PTX_TOK_DIRECTIVE) {
         parse_error(p, "unsupported directive in entry body");
         return false;
      }
      struct ptx_block_item item = {0};
      if (p->tok.type == PTX_TOK_LABEL_DEF) {
         item.is_label = true;
         item.label = tok_str(p);
         next(p);
      } else {
         parse_instr(p, &item.instr);
      }
      util_dynarray_append_typed(&items, struct ptx_block_item, item);
   }
   expect_punct(p, '}');

   entry->regs = regs.data;
   entry->num_regs = util_dynarray_num_elements(&regs, struct ptx_reg_decl);
   entry->vars = vars.data;
   entry->num_vars = util_dynarray_num_elements(&vars, struct ptx_var_decl);
   entry->items = items.data;
   entry->num_items = util_dynarray_num_elements(&items, struct ptx_block_item);
   entry->shared_size = cursors.shared;
   entry->local_size = cursors.local;
   return !p->failed;
}

struct ptx_module *
ptx_module_parse(const char *text, size_t len)
{
   if (ptx_debug_flags() & PTX_DEBUG_PTX)
      fprintf(stderr, "%.*s\n", (int)len, text);

   void *mem_ctx = ralloc_context(NULL);
   struct ptx_module *mod = rzalloc(mem_ctx, struct ptx_module);
   mod->mem_ctx = mem_ctx;

   struct ptx_parser parser = {0};
   struct ptx_parser *p = &parser;
   p->mod = mod;
   util_dynarray_init(&p->bindings, mem_ctx);
   util_dynarray_init(&p->scope_marks, mem_ctx);
   ptx_lexer_init(&p->lex, text, len);
   next(p);

   struct util_dynarray globals, entries;
   util_dynarray_init(&globals, mem_ctx);
   util_dynarray_init(&entries, mem_ctx);
   struct alloc_cursors cursors = {0};

   while (!p->failed && p->tok.type != PTX_TOK_EOF) {
      if (tok_is_directive(p, ".version")) {
         next(p);
         if (p->tok.type == PTX_TOK_F64)
            mod->version = (float)p->tok.f64;
         else
            parse_error(p, "expected version number");
         next(p);
         continue;
      }
      if (tok_is_directive(p, ".target")) {
         next(p);
         if (p->tok.type != PTX_TOK_IDENT) {
            parse_error(p, "expected target");
            break;
         }
         mod->target = tok_str(p);
         next(p);
         while (accept_punct(p, ',')) {
            if (p->tok.type == PTX_TOK_IDENT)
               next(p);
         }
         continue;
      }
      if (tok_is_directive(p, ".address_size")) {
         next(p);
         mod->address_size = expect_int(p);
         continue;
      }
      if (tok_is_directive(p, ".visible") || tok_is_directive(p, ".extern") || tok_is_directive(p, ".weak")) {
         next(p);
         continue;
      }
      if (tok_is_directive(p, ".entry")) {
         next(p);
         struct ptx_entry entry;
         if (!parse_entry(p, &entry, cursors.shared))
            break;
         util_dynarray_append_typed(&entries, struct ptx_entry, entry);
         continue;
      }
      if (tok_is_directive(p, ".func")) {
         parse_error(p, "unsupported: device functions");
         break;
      }
      if (tok_is_directive(p, ".global") || tok_is_directive(p, ".shared") || tok_is_directive(p, ".const")) {
         enum ptx_space space = tok_is_directive(p, ".global")   ? PTX_SPACE_GLOBAL
                                : tok_is_directive(p, ".shared") ? PTX_SPACE_SHARED
                                                                 : PTX_SPACE_CONST;
         next(p);
         struct ptx_var_decl var;
         if (!parse_var_decl(p, space, &var, &cursors))
            break;
         util_dynarray_append_typed(&globals, struct ptx_var_decl, var);
         continue;
      }
      if (tok_is_directive(p, ".loc")) {
         skip_loc(p);
         continue;
      }
      if (tok_is_directive(p, ".pragma")) {
         skip_statement(p);
         continue;
      }
      if (tok_is_directive(p, ".section") || tok_is_directive(p, ".file")) {
         skip_section(p);
         continue;
      }
      if (p->tok.type == PTX_TOK_DIRECTIVE) {
         parse_error(p, "unsupported directive '%.*s'", (int)p->tok.len, p->tok.start);
         break;
      }
      parse_error(p, "unexpected token at module level");
      break;
   }

   if (p->failed) {
      ralloc_free(mem_ctx);
      return NULL;
   }

   mod->globals = globals.data;
   mod->num_globals = util_dynarray_num_elements(&globals, struct ptx_var_decl);
   mod->const_data_size = cursors.constant;
   mod->entries = entries.data;
   mod->num_entries = util_dynarray_num_elements(&entries, struct ptx_entry);
   return mod;
}

void
ptx_module_destroy(struct ptx_module *mod)
{
   if (mod)
      ralloc_free(mod->mem_ctx);
}

unsigned
ptx_module_num_entries(const struct ptx_module *mod)
{
   return mod->num_entries;
}

const char *
ptx_module_entry_name(const struct ptx_module *mod, unsigned idx)
{
   return mod->entries[idx].name;
}

int
ptx_module_find_entry(const struct ptx_module *mod, const char *name)
{
   for (unsigned i = 0; i < mod->num_entries; i++)
      if (strcmp(mod->entries[i].name, name) == 0)
         return (int)i;
   return -1;
}

unsigned
ptx_entry_num_params(const struct ptx_module *mod, unsigned entry)
{
   return mod->entries[entry].num_params;
}

const struct ptx_param_info *
ptx_entry_param(const struct ptx_module *mod, unsigned entry, unsigned idx)
{
   return &mod->entries[entry].params[idx].info;
}

uint32_t
ptx_entry_params_size(const struct ptx_module *mod, unsigned entry)
{
   return mod->entries[entry].params_size;
}

bool
ptx_entry_max_threads(const struct ptx_module *mod, unsigned entry, uint32_t out[3])
{
   const struct ptx_entry *e = &mod->entries[entry];
   if (!e->max_threads[0])
      return false;
   for (unsigned i = 0; i < 3; i++)
      out[i] = e->max_threads[i];
   return true;
}

uint32_t
ptx_entry_shared_size(const struct ptx_module *mod, unsigned entry)
{
   return mod->entries[entry].shared_size;
}

size_t
ptx_module_data_size(const struct ptx_module *mod)
{
   return ALIGN_POT(mod->const_data_size, PTX_PARAM_ALIGN);
}

void
ptx_module_write_data(const struct ptx_module *mod, void *dst)
{
   memset(dst, 0, ptx_module_data_size(mod));
   for (unsigned i = 0; i < mod->num_globals; i++) {
      const struct ptx_var_decl *var = &mod->globals[i];
      if ((var->space != PTX_SPACE_CONST && var->space != PTX_SPACE_GLOBAL) || !var->num_init)
         continue;
      unsigned bytes = elem_bytes(var->type);
      unsigned num_elems = MIN2(var->num_init, var->vec * var->array_len);
      uint8_t *out = (uint8_t *)dst + var->offset;
      for (unsigned j = 0; j < num_elems; j++)
         memcpy(out + j * bytes, &var->init[j], bytes);
   }
}
