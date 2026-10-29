/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#ifndef PTX_PRIVATE_H
#define PTX_PRIVATE_H

#include "ptx.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PTX_FATBIN_MAGIC     0xBA55ED50u
#define PTX_FATBIN_KIND_PTX  1
#define PTX_FATBIN_FLAG_LZ4  0x2000u
#define PTX_FATBIN_FLAG_ZSTD 0x8000u

enum ptx_token_type {
   PTX_TOK_EOF,
   PTX_TOK_IDENT,
   PTX_TOK_DIRECTIVE,
   PTX_TOK_REG,
   PTX_TOK_SPECIAL_REG,
   PTX_TOK_LABEL_DEF,
   PTX_TOK_INT,
   PTX_TOK_F32,
   PTX_TOK_F64,
   PTX_TOK_PUNCT,
   PTX_TOK_STRING,
};

struct ptx_token {
   enum ptx_token_type type;
   const char *start;
   unsigned len;
   unsigned line, col;
   union {
      uint64_t u;
      float f32;
      double f64;
      char punct;
   };
};

struct ptx_lexer {
   const char *cur, *end;
   unsigned line, col;
};

void ptx_lexer_init(struct ptx_lexer *lex, const char *text, size_t len);
bool ptx_lexer_next(struct ptx_lexer *lex, struct ptx_token *tok, char *err, size_t err_len);

enum ptx_type {
   PTX_TYPE_NONE,
   PTX_TYPE_PRED,
   PTX_TYPE_B8,
   PTX_TYPE_B16,
   PTX_TYPE_B32,
   PTX_TYPE_B64,
   PTX_TYPE_U8,
   PTX_TYPE_U16,
   PTX_TYPE_U32,
   PTX_TYPE_U64,
   PTX_TYPE_S8,
   PTX_TYPE_S16,
   PTX_TYPE_S32,
   PTX_TYPE_S64,
   PTX_TYPE_F16,
   PTX_TYPE_F16X2,
   PTX_TYPE_BF16,
   PTX_TYPE_F32,
   PTX_TYPE_F64,
   PTX_TYPE_E4M3X2,
   PTX_TYPE_E5M2X2,
   PTX_TYPE_E4M3,
   PTX_TYPE_E5M2,
   PTX_TYPE_COUNT,
};

enum ptx_type ptx_type_from_name(const char *name);
unsigned ptx_type_bits(enum ptx_type t);
bool ptx_type_is_float(enum ptx_type t);
bool ptx_type_is_signed(enum ptx_type t);

enum ptx_space {
   PTX_SPACE_GENERIC,
   PTX_SPACE_GLOBAL,
   PTX_SPACE_SHARED,
   PTX_SPACE_LOCAL,
   PTX_SPACE_PARAM,
   PTX_SPACE_CONST,
};

struct ptx_reg_decl {
   const char *prefix;
   enum ptx_type type;
   unsigned count;
};

struct ptx_var_decl {
   const char *name;
   enum ptx_space space;
   enum ptx_type type;
   unsigned align, array_len, vec;
   uint32_t offset;
   uint64_t *init;
   unsigned num_init;
};

struct ptx_param {
   struct ptx_param_info info;
   enum ptx_type type;
   unsigned array_len, vec;
};

enum ptx_operand_kind {
   PTX_OPERAND_REG,
   PTX_OPERAND_IMM,
   PTX_OPERAND_SPECIAL,
   PTX_OPERAND_ADDR,
   PTX_OPERAND_VEC,
   PTX_OPERAND_IDENT,
};

struct ptx_operand {
   enum ptx_operand_kind kind;
   bool negate;
   bool second_dst;
   const char *name;
   /* Register number of a REG operand, or of the base register of an ADDR operand. */
   unsigned index;
   union {
      struct {
         uint64_t bits;
         bool is_f32, is_f64;
      } imm;
      struct {
         const char *base_name;
         const char *base_reg;
         int64_t offset;
         struct ptx_operand *coords;
         unsigned num_coords;
      } addr;
      struct {
         struct ptx_operand *elems;
         unsigned num;
      } vec;
   };
};

struct ptx_instr {
   const char *opcode;
   const char **mods;
   unsigned num_mods;
   struct ptx_operand *ops;
   unsigned num_ops;
   struct ptx_operand *guard;
   unsigned line, col;
};

struct ptx_block_item {
   bool is_label;
   const char *label;
   struct ptx_instr instr;
};

struct ptx_entry {
   const char *name;
   struct ptx_param *params;
   unsigned num_params;
   uint32_t params_size;
   struct ptx_reg_decl *regs;
   unsigned num_regs;
   struct ptx_var_decl *vars;
   unsigned num_vars;
   struct ptx_block_item *items;
   unsigned num_items;
   unsigned shared_size, local_size;
   unsigned max_threads[3];
};

struct ptx_module {
   void *mem_ctx;
   float version;
   const char *target;
   unsigned address_size;
   struct ptx_var_decl *globals;
   unsigned num_globals;
   uint32_t const_data_size;
   struct ptx_entry *entries;
   unsigned num_entries;
};

#ifdef __cplusplus
}
#endif

#endif
