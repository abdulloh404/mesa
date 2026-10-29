/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "util/macros.h"

#include "ptx_private.h"

static const char *const special_regs[] = {
   "%tid", "%ntid", "%ctaid", "%nctaid", "%laneid", "%warpid", "%nwarpid", "%warpsize",
   "%smid", "%nsmid", "%gridid", "%clock", "%clock64", "%lanemask_eq", "%lanemask_le",
   "%lanemask_lt", "%lanemask_ge", "%lanemask_gt",
};

void
ptx_lexer_init(struct ptx_lexer *lex, const char *text, size_t len)
{
   lex->cur = text;
   lex->end = text + len;
   lex->line = 1;
   lex->col = 1;
}

static void
advance(struct ptx_lexer *lex, size_t n)
{
   for (size_t i = 0; i < n && lex->cur < lex->end; i++) {
      if (*lex->cur == '\n') {
         lex->line++;
         lex->col = 1;
      } else {
         lex->col++;
      }
      lex->cur++;
   }
}

static bool
skip_space_and_comments(struct ptx_lexer *lex, char *err, size_t err_len)
{
   for (;;) {
      while (lex->cur < lex->end && isspace((unsigned char)*lex->cur))
         advance(lex, 1);
      if (lex->end - lex->cur >= 2 && lex->cur[0] == '/' && lex->cur[1] == '/') {
         while (lex->cur < lex->end && *lex->cur != '\n')
            advance(lex, 1);
         continue;
      }
      if (lex->end - lex->cur >= 2 && lex->cur[0] == '/' && lex->cur[1] == '*') {
         unsigned line = lex->line, col = lex->col;
         advance(lex, 2);
         while (lex->cur < lex->end && !(lex->end - lex->cur >= 2 && lex->cur[0] == '*' && lex->cur[1] == '/'))
            advance(lex, 1);
         if (lex->cur >= lex->end) {
            snprintf(err, err_len, "%u:%u: unterminated comment", line, col);
            return false;
         }
         advance(lex, 2);
         continue;
      }
      return true;
   }
}

static bool
is_ident_start(char c)
{
   return isalpha((unsigned char)c) || c == '_' || c == '$';
}

static bool
is_ident_char(char c)
{
   return isalnum((unsigned char)c) || c == '_' || c == '$';
}

static bool
is_special_reg(const char *s, unsigned len)
{
   for (unsigned i = 0; i < ARRAY_SIZE(special_regs); i++) {
      if (strlen(special_regs[i]) == len && memcmp(special_regs[i], s, len) == 0)
         return true;
   }
   return false;
}

static bool
lex_hex_float(struct ptx_lexer *lex, struct ptx_token *tok, const char *start, const char *p, bool neg,
              char prefix, unsigned digits)
{
   if (lex->end - p <= 2 || p[0] != '0' || tolower((unsigned char)p[1]) != prefix)
      return false;
   const char *h = p + 2;
   unsigned n = 0;
   while (h + n < lex->end && isxdigit((unsigned char)h[n]))
      n++;
   if (n != digits)
      return false;

   uint64_t bits = strtoull(h, NULL, 16);
   if (digits == 8) {
      uint32_t bits32 = bits;
      memcpy(&tok->f32, &bits32, sizeof(tok->f32));
      if (neg)
         tok->f32 = -tok->f32;
      tok->type = PTX_TOK_F32;
   } else {
      memcpy(&tok->f64, &bits, sizeof(tok->f64));
      if (neg)
         tok->f64 = -tok->f64;
      tok->type = PTX_TOK_F64;
   }
   tok->len = (h + digits) - start;
   advance(lex, tok->len);
   return true;
}

static bool
lex_number(struct ptx_lexer *lex, struct ptx_token *tok, char *err, size_t err_len)
{
   const char *s = lex->cur;
   const char *p = s;
   bool neg = false;

   if (*p == '-') {
      neg = true;
      p++;
   }

   if (lex_hex_float(lex, tok, s, p, neg, 'f', 8) || lex_hex_float(lex, tok, s, p, neg, 'd', 16))
      return true;

   int base = 10;
   const char *digits = p;
   if (lex->end - p > 2 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
      base = 16;
      digits = p + 2;
   } else if (lex->end - p > 2 && p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) {
      base = 2;
      digits = p + 2;
   }

   const char *q = digits;
   bool is_float = false;
   while (q < lex->end) {
      if (base == 16 ? isxdigit((unsigned char)*q) : isdigit((unsigned char)*q)) {
         q++;
      } else if (base == 10 && (*q == '.' || *q == 'e' || *q == 'E')) {
         is_float = true;
         q++;
         if ((q[-1] == 'e' || q[-1] == 'E') && q < lex->end && (*q == '+' || *q == '-'))
            q++;
      } else {
         break;
      }
   }
   if (q == digits) {
      snprintf(err, err_len, "%u:%u: malformed number", lex->line, lex->col);
      return false;
   }

   if (is_float) {
      tok->type = PTX_TOK_F64;
      tok->f64 = strtod(s, NULL);
      tok->len = q - s;
      advance(lex, tok->len);
      return true;
   }

   uint64_t v = strtoull(digits, NULL, base);
   if (q < lex->end && (*q == 'U' || *q == 'u'))
      q++;
   tok->type = PTX_TOK_INT;
   tok->u = neg ? (uint64_t)(-(int64_t)v) : v;
   tok->len = q - s;
   advance(lex, tok->len);
   return true;
}

bool
ptx_lexer_next(struct ptx_lexer *lex, struct ptx_token *tok, char *err, size_t err_len)
{
   if (!skip_space_and_comments(lex, err, err_len))
      return false;

   tok->start = lex->cur;
   tok->line = lex->line;
   tok->col = lex->col;
   tok->len = 0;
   tok->u = 0;

   if (lex->cur >= lex->end) {
      tok->type = PTX_TOK_EOF;
      return true;
   }

   char c = *lex->cur;

   if (isdigit((unsigned char)c) || (c == '-' && lex->cur + 1 < lex->end && isdigit((unsigned char)lex->cur[1])))
      return lex_number(lex, tok, err, err_len);

   if (c == '.' && lex->cur + 1 < lex->end && is_ident_char(lex->cur[1])) {
      const char *p = lex->cur + 1;
      while (p < lex->end && is_ident_char(*p))
         p++;
      while (p + 2 < lex->end && p[0] == ':' && p[1] == ':' && is_ident_char(p[2])) {
         p += 2;
         while (p < lex->end && is_ident_char(*p))
            p++;
      }
      tok->type = PTX_TOK_DIRECTIVE;
      tok->len = p - lex->cur;
      advance(lex, tok->len);
      return true;
   }

   if (c == '%' && lex->cur + 1 < lex->end && is_ident_char(lex->cur[1])) {
      const char *p = lex->cur + 1;
      while (p < lex->end && is_ident_char(*p))
         p++;
      unsigned base_len = p - lex->cur;
      if (is_special_reg(lex->cur, base_len)) {
         if (p + 1 < lex->end && p[0] == '.' && (p[1] == 'x' || p[1] == 'y' || p[1] == 'z' || p[1] == 'w') &&
             (p + 2 >= lex->end || !is_ident_char(p[2])))
            p += 2;
         tok->type = PTX_TOK_SPECIAL_REG;
      } else {
         tok->type = PTX_TOK_REG;
      }
      tok->len = p - lex->cur;
      advance(lex, tok->len);
      return true;
   }

   if (is_ident_start(c)) {
      const char *p = lex->cur;
      while (p < lex->end && is_ident_char(*p))
         p++;
      tok->len = p - lex->cur;
      if (p < lex->end && *p == ':') {
         tok->type = PTX_TOK_LABEL_DEF;
         advance(lex, tok->len + 1);
      } else {
         tok->type = PTX_TOK_IDENT;
         advance(lex, tok->len);
      }
      return true;
   }

   if (c == '"') {
      const char *p = lex->cur + 1;
      while (p < lex->end && *p != '"')
         p++;
      if (p >= lex->end) {
         snprintf(err, err_len, "%u:%u: unterminated string", lex->line, lex->col);
         return false;
      }
      tok->type = PTX_TOK_STRING;
      tok->len = p + 1 - lex->cur;
      advance(lex, tok->len);
      return true;
   }

   if (c != '\0' && strchr("{}[](),;:@!+-=<>|", c)) {
      tok->type = PTX_TOK_PUNCT;
      tok->punct = c;
      tok->len = 1;
      advance(lex, 1);
      return true;
   }

   snprintf(err, err_len, "%u:%u: unexpected character '%c'", lex->line, lex->col, c);
   return false;
}
