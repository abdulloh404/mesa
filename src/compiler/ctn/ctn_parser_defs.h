/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <new>
#include "util/ralloc.h"
#include "ctn_ast.h"

typedef void *yyscan_t;
int _ctn_lexer_lex_init(yyscan_t *scanner);
void _ctn_lexer_set_extra(struct ctn_parse_state *extra, yyscan_t yyscanner);
int _ctn_lexer_lex_destroy(yyscan_t yyscanner);

struct ctn_parse_state {
   struct linear_ctx *ctx;
   FILE *input;
   struct ctn_ast_program *program;
   yyscan_t yyscanner;
};

void ctn_parse_register_typedef_symbols(struct ctn_parse_state *state, struct ctn_ast_declaration *decl);

static inline char *
_ctn_parse_strdup(struct ctn_parse_state *state, const char *str, size_t len)
{
   char *new_str = (char *)linear_alloc_child(state->ctx, len + 1);
   memcpy(new_str, str, len);
   new_str[len] = '\0';
   return new_str;
}

static inline char *
_ctn_parse_strdup(struct ctn_parse_state *state, const char *str)
{
   return _ctn_parse_strdup(state, str, strlen(str));
}

template <typename T>
T *
_ctn_parse_alloc(struct ctn_parse_state *state)
{
   return new (linear_alloc_child(state->ctx, sizeof(T))) T{};
}
