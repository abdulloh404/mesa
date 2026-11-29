/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * AIR module builder, see air_builder.h. Encodings follow LLVM 14's bitcode
 * writer (Apple's AIR reader) and were checked against Apple's output with
 * llvm-bcanalyzer.
 */

#include "air_builder.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "air_decls.h"
#include "kk_air_bitcode.h"
#include "kk_air_types.h"

/* ------------------------------------------------------------------------
 * Small containers
 * ------------------------------------------------------------------------ */

#define AIR_ARR(T)                                                            \
   struct {                                                                   \
      T *data;                                                                \
      uint32_t count, cap;                                                    \
   }

static bool
arr_grow(void **data, uint32_t *cap, uint32_t need, size_t elsize)
{
   if (need <= *cap)
      return true;
   uint32_t ncap = *cap ? *cap : 16;
   while (ncap < need) {
      if (ncap > (UINT32_MAX >> 1))
         return false;
      ncap *= 2;
   }
   void *p = realloc(*data, (size_t)ncap * elsize);
   if (!p)
      return false;
   *data = p;
   *cap = ncap;
   return true;
}

/* Append one element; returns its index, or UINT32_MAX on failure. */
#define ARR_PUSH(m, a, val)                                                   \
   (arr_grow((void **)&(a).data, &(a).cap, (a).count + 1,                     \
             sizeof(*(a).data))                                               \
       ? ((a).data[(a).count] = (val), (a).count++)                           \
       : air_oom(m))

/* Open-addressing set of 1-based indices; hash and equality by callback. */
struct air_hset {
   uint32_t *slots; /* 0 = empty, else index + 1 */
   uint32_t cap, count;
};

typedef bool (*air_eq_fn)(const struct air_module *m, uint32_t idx,
                          const void *key);

static uint64_t
hash_mix(uint64_t h, uint64_t v)
{
   h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
   return h;
}

static uint64_t
hash_str(uint64_t h, const char *s)
{
   for (; *s; s++)
      h = (h ^ (uint8_t)*s) * 0x100000001b3ull;
   return hash_mix(h, 0xff);
}

struct air_type_info {
   uint8_t code;
   uint32_t a;      /* int bits, vector length, address space */
   uint64_t n;      /* array length */
   air_type elem;   /* element, pointee, return type */
   uint32_t first;  /* into type_ops (struct elems, fn params) */
   uint32_t nops;
   char *name;      /* named struct */
   uint32_t id;     /* 0-based bitcode type id = index */
};

enum air_const_code {
   AIR_CC_INT,
   AIR_CC_FP,
   AIR_CC_UNDEF,
   AIR_CC_NULL,
   AIR_CC_AGG,
   AIR_CC_DATA,
};

struct air_const {
   air_type type;
   uint8_t code;
   uint64_t bits;
   uint32_t first, nops; /* AGG: into value_ops; DATA: into data_ops */
};

struct air_gvar {
   char *name;
   air_type valtype;
   air_type ptrtype;
   unsigned addrspace;
   bool is_const;
   enum air_linkage linkage;
   unsigned align;
   air_value init;
};

struct air_func {
   char *name;
   air_type fntype;
   air_type ptrtype;
   const struct air_decl_info *decl; /* NULL for the kernel */
   uint32_t attr_list;               /* 1-based PARAMATTR entry, 0 = none */
   /* declaration's attribute sets (canonical text), for call sites */
   char *fn_attrs;
   char **param_attrs;
   unsigned nparams;
   /* last call-site list made for ptr_deref = deref_bytes (0 = none) */
   unsigned deref_bytes;
   uint32_t deref_list;
};

enum air_inst_op {
   AIR_I_BINOP,
   AIR_I_FNEG,
   AIR_I_CAST,
   AIR_I_CMP,
   AIR_I_SELECT,
   AIR_I_EXTRACT,
   AIR_I_EXTRACTVAL,
   AIR_I_INSERTVAL,
   AIR_I_INSERT,
   AIR_I_PHI,
   AIR_I_ALLOCA,
   AIR_I_GEP,
   AIR_I_LOAD,
   AIR_I_STORE,
   AIR_I_CALL,
   AIR_I_BR,
   AIR_I_CONDBR,
   AIR_I_RET,
};

struct air_inst {
   uint8_t op;
   uint8_t sub;    /* binop / cast / predicate */
   uint8_t fmf;
   uint8_t vol;
   uint32_t align; /* load/store/alloca; call: attribute list */
   air_type type;  /* result type (void type when none) */
   air_type type2; /* gep source element, alloca allocated type, call fn type */
   uint32_t first; /* ops in value_ops; phi: head of phi_in list */
   uint32_t nops;
   air_block bb;   /* owning block */
   uint32_t id;    /* value id, set by the writer */
};

struct air_phi_in {
   air_value v;
   air_block from;
   uint32_t next; /* 1-based, 0 = end */
};

struct air_bb {
   AIR_ARR(uint32_t) insts;
   bool placed;
   uint32_t layout; /* 0-based index in layout */
};

enum air_md_kind { AIR_MD_STRING, AIR_MD_VALUE, AIR_MD_NODE };

struct air_md_info {
   uint8_t kind;
   char *str;
   air_value value;
   uint32_t first, nops; /* NODE: into md_ops */
};

struct air_named_md {
   char *name;
   uint32_t first, nops;
};

/* Attribute group: one index (0xFFFFFFFF = function, 0 = return, 1.. params)
 * and its attribute set in canonical text. */
struct air_attr_group {
   uint32_t index;
   char *text;
};

struct air_attr_list {
   uint32_t first, nops; /* group ids (1-based) in list_ops */
};

struct air_kernel_arg {
   struct air_arg_desc desc;
   char *air_name, *type_name, *arg_name, *interp1, *interp2;
};

struct air_module {
   char *error;

   AIR_ARR(struct air_type_info) types;
   AIR_ARR(air_type) type_ops;
   struct air_hset type_set;

   AIR_ARR(struct air_const) consts;
   AIR_ARR(air_value) value_ops; /* AGG elems, inst operands */
   AIR_ARR(uint64_t) data_ops;
   struct air_hset const_set;

   AIR_ARR(struct air_gvar) gvars;
   AIR_ARR(struct air_func) funcs;
   struct air_hset decl_set;

   AIR_ARR(struct air_attr_group) groups;
   AIR_ARR(uint32_t) list_ops;
   AIR_ARR(struct air_attr_list) lists;

   /* kernel */
   uint32_t kernel; /* 1-based func index, 0 = none */
   AIR_ARR(struct air_kernel_arg) args;
   enum air_fp_strictness fp;

   AIR_ARR(struct air_inst) insts;
   AIR_ARR(struct air_phi_in) phi_in;
   AIR_ARR(struct air_bb) bbs;
   AIR_ARR(air_block) layout;
   air_block cur;

   AIR_ARR(struct air_md_info) mds;
   AIR_ARR(air_md) md_ops;
   AIR_ARR(struct air_named_md) named;
   struct air_hset md_set;
};

/* Static, never freed (destroy compares the pointer): allocating the
 * out-of-memory message could itself fail and lose the sticky error. */
static char air_oom_msg[] = "out of memory";

static uint32_t
air_oom(struct air_module *m)
{
   if (!m->error)
      m->error = air_oom_msg;
   return UINT32_MAX;
}

static void
air_fail(struct air_module *m, const char *fmt, ...)
{
   if (m->error)
      return;
   char buf[256];
   va_list ap;
   va_start(ap, fmt);
   vsnprintf(buf, sizeof(buf), fmt, ap);
   va_end(ap);
   m->error = strdup(buf);
   if (!m->error)
      m->error = air_oom_msg;
}

static char *
air_strdup(struct air_module *m, const char *s)
{
   char *r = strdup(s ? s : "");
   if (!r)
      air_oom(m);
   return r;
}

/* Find-or-insert in a hash set. *idx_out receives the found index (0-based)
 * or UINT32_MAX when absent; on absence the caller inserts with hset_add. */
static uint32_t
hset_find(const struct air_module *m, const struct air_hset *s, uint64_t h,
          air_eq_fn eq, const void *key)
{
   if (!s->cap)
      return UINT32_MAX;
   uint32_t mask = s->cap - 1;
   for (uint32_t i = (uint32_t)h & mask;; i = (i + 1) & mask) {
      uint32_t v = s->slots[i];
      if (!v)
         return UINT32_MAX;
      if (eq(m, v - 1, key))
         return v - 1;
   }
}

static bool hset_add(struct air_module *m, struct air_hset *s, uint64_t h,
                     uint32_t idx, uint64_t (*rehash)(const struct air_module *,
                                                      uint32_t));

static bool
hset_add(struct air_module *m, struct air_hset *s, uint64_t h, uint32_t idx,
         uint64_t (*rehash)(const struct air_module *, uint32_t))
{
   if ((s->count + 1) * 2 > s->cap) {
      uint32_t ncap = s->cap ? s->cap * 2 : 64;
      uint32_t *ns = calloc(ncap, sizeof(uint32_t));
      if (!ns) {
         air_oom(m);
         return false;
      }
      for (uint32_t i = 0; i < s->cap; i++) {
         uint32_t v = s->slots[i];
         if (!v)
            continue;
         uint32_t j = (uint32_t)rehash(m, v - 1) & (ncap - 1);
         while (ns[j])
            j = (j + 1) & (ncap - 1);
         ns[j] = v;
      }
      free(s->slots);
      s->slots = ns;
      s->cap = ncap;
   }
   uint32_t mask = s->cap - 1;
   uint32_t i = (uint32_t)h & mask;
   while (s->slots[i])
      i = (i + 1) & mask;
   s->slots[i] = idx + 1;
   s->count++;
   return true;
}

/* ------------------------------------------------------------------------
 * Module
 * ------------------------------------------------------------------------ */

struct air_module *
air_module_create(void)
{
   return calloc(1, sizeof(struct air_module));
}

void
air_module_destroy(struct air_module *m)
{
   if (!m)
      return;
   for (uint32_t i = 0; i < m->types.count; i++)
      free(m->types.data[i].name);
   for (uint32_t i = 0; i < m->gvars.count; i++)
      free(m->gvars.data[i].name);
   for (uint32_t i = 0; i < m->funcs.count; i++) {
      struct air_func *f = &m->funcs.data[i];
      free(f->name);
      free(f->fn_attrs);
      for (unsigned p = 0; p < f->nparams; p++)
         free(f->param_attrs ? f->param_attrs[p] : NULL);
      free(f->param_attrs);
   }
   for (uint32_t i = 0; i < m->groups.count; i++)
      free(m->groups.data[i].text);
   for (uint32_t i = 0; i < m->args.count; i++) {
      free(m->args.data[i].air_name);
      free(m->args.data[i].type_name);
      free(m->args.data[i].arg_name);
      free(m->args.data[i].interp1);
      free(m->args.data[i].interp2);
   }
   for (uint32_t i = 0; i < m->bbs.count; i++)
      free(m->bbs.data[i].insts.data);
   for (uint32_t i = 0; i < m->mds.count; i++)
      free(m->mds.data[i].str);
   for (uint32_t i = 0; i < m->named.count; i++)
      free(m->named.data[i].name);
   free(m->types.data);
   free(m->type_ops.data);
   free(m->type_set.slots);
   free(m->consts.data);
   free(m->value_ops.data);
   free(m->data_ops.data);
   free(m->const_set.slots);
   free(m->gvars.data);
   free(m->funcs.data);
   free(m->decl_set.slots);
   free(m->groups.data);
   free(m->list_ops.data);
   free(m->lists.data);
   free(m->args.data);
   free(m->insts.data);
   free(m->phi_in.data);
   free(m->bbs.data);
   free(m->layout.data);
   free(m->mds.data);
   free(m->md_ops.data);
   free(m->named.data);
   free(m->md_set.slots);
   if (m->error != air_oom_msg)
      free(m->error);
   free(m);
}

bool
air_module_failed(const struct air_module *m)
{
   return m->error != NULL;
}

const char *
air_module_error(const struct air_module *m)
{
   return m->error;
}

/* ------------------------------------------------------------------------
 * Types
 * ------------------------------------------------------------------------ */

static const struct air_type_info *
tinfo(const struct air_module *m, air_type t)
{
   return (t && t <= m->types.count) ? &m->types.data[t - 1] : NULL;
}

static uint64_t
type_hash_key(const struct air_type_info *k, const air_type *ops)
{
   uint64_t h = hash_mix(0x1234, k->code);
   h = hash_mix(h, k->a);
   h = hash_mix(h, k->n);
   h = hash_mix(h, k->elem);
   for (uint32_t i = 0; i < k->nops; i++)
      h = hash_mix(h, ops[i]);
   if (k->name)
      h = hash_str(h, k->name);
   return h;
}

static uint64_t
type_rehash(const struct air_module *m, uint32_t idx)
{
   const struct air_type_info *t = &m->types.data[idx];
   return type_hash_key(t, m->type_ops.data + t->first);
}

struct type_key {
   const struct air_type_info *info;
   const air_type *ops;
};

static bool
type_eq(const struct air_module *m, uint32_t idx, const void *key)
{
   const struct type_key *k = key;
   const struct air_type_info *t = &m->types.data[idx];
   if (t->code != k->info->code || t->a != k->info->a ||
       t->n != k->info->n || t->elem != k->info->elem ||
       t->nops != k->info->nops)
      return false;
   if ((t->name == NULL) != (k->info->name == NULL))
      return false;
   if (t->name && strcmp(t->name, k->info->name) != 0)
      return false;
   for (uint32_t i = 0; i < t->nops; i++) {
      if (m->type_ops.data[t->first + i] != k->ops[i])
         return false;
   }
   return true;
}

static air_type
type_intern(struct air_module *m, uint8_t code, uint32_t a, uint64_t n,
            air_type elem, uint32_t nops, const air_type *ops,
            const char *name)
{
   if (m->error)
      return 0;
   struct air_type_info k = {
      .code = code, .a = a, .n = n, .elem = elem, .nops = nops,
      .name = (char *)name,
   };
   uint64_t h = type_hash_key(&k, ops);
   struct type_key key = { &k, ops };
   uint32_t found = hset_find(m, &m->type_set, h, type_eq, &key);
   if (found != UINT32_MAX)
      return found + 1;

   k.first = m->type_ops.count;
   for (uint32_t i = 0; i < nops; i++) {
      if (ARR_PUSH(m, m->type_ops, ops[i]) == UINT32_MAX)
         return 0;
   }
   k.name = name ? air_strdup(m, name) : NULL;
   k.id = m->types.count;
   uint32_t idx = ARR_PUSH(m, m->types, k);
   if (idx == UINT32_MAX) {
      free(k.name);
      return 0;
   }
   if (!hset_add(m, &m->type_set, h, idx, type_rehash))
      return 0;
   return idx + 1;
}

air_type
air_t_void(struct air_module *m)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_VOID, 0, 0, 0, 0, NULL, NULL);
}

air_type
air_t_int(struct air_module *m, unsigned bits)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_INTEGER, bits, 0, 0, 0, NULL, NULL);
}

air_type
air_t_half(struct air_module *m)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_HALF, 0, 0, 0, 0, NULL, NULL);
}

air_type
air_t_float(struct air_module *m)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_FLOAT, 0, 0, 0, 0, NULL, NULL);
}

air_type
air_t_metadata(struct air_module *m)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_METADATA, 0, 0, 0, 0, NULL, NULL);
}

air_type
air_t_label(struct air_module *m)
{
   return type_intern(m, KK_LLVM_TYPE_CODE_LABEL, 0, 0, 0, 0, NULL, NULL);
}

air_type
air_t_vec(struct air_module *m, unsigned n, air_type elem)
{
   if (!tinfo(m, elem) || n < 2) {
      air_fail(m, "bad vector type");
      return 0;
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_VECTOR, n, 0, elem, 0, NULL, NULL);
}

air_type
air_t_array(struct air_module *m, uint64_t n, air_type elem)
{
   if (!tinfo(m, elem)) {
      air_fail(m, "bad array type");
      return 0;
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_ARRAY, 0, n, elem, 0, NULL, NULL);
}

air_type
air_t_ptr(struct air_module *m, air_type pointee, unsigned addrspace)
{
   if (!tinfo(m, pointee)) {
      air_fail(m, "bad pointer type");
      return 0;
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_POINTER, addrspace, 0, pointee, 0,
                      NULL, NULL);
}

air_type
air_t_struct(struct air_module *m, const char *name, unsigned n,
             const air_type *elems)
{
   for (unsigned i = 0; i < n; i++) {
      if (!tinfo(m, elems[i])) {
         air_fail(m, "bad struct element");
         return 0;
      }
   }
   /* one struct per name: the name alone is the identity */
   for (uint32_t i = 0; i < m->types.count; i++) {
      const struct air_type_info *t = &m->types.data[i];
      if (t->code == KK_LLVM_TYPE_CODE_OPAQUE && !strcmp(t->name, name)) {
         air_fail(m, "struct %s already opaque", name);
         return 0;
      }
      if (t->code == KK_LLVM_TYPE_CODE_STRUCT_NAMED && !strcmp(t->name, name)) {
         if (t->nops != n || memcmp(m->type_ops.data + t->first, elems,
                                    n * sizeof(air_type)) != 0) {
            air_fail(m, "struct %s redefined", name);
            return 0;
         }
         return i + 1;
      }
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_STRUCT_NAMED, 0, 0, 0, n, elems,
                      name);
}

air_type
air_t_opaque(struct air_module *m, const char *name)
{
   for (uint32_t i = 0; i < m->types.count; i++) {
      const struct air_type_info *t = &m->types.data[i];
      if (t->name && !strcmp(t->name, name)) {
         if (t->code != KK_LLVM_TYPE_CODE_OPAQUE) {
            air_fail(m, "struct %s is not opaque", name);
            return 0;
         }
         return i + 1;
      }
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_OPAQUE, 0, 0, 0, 0, NULL, name);
}

air_type
air_t_literal(struct air_module *m, unsigned n, const air_type *elems)
{
   for (unsigned i = 0; i < n; i++) {
      if (!tinfo(m, elems[i])) {
         air_fail(m, "bad literal struct element");
         return 0;
      }
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_STRUCT_ANON, 0, 0, 0, n, elems,
                      NULL);
}

air_type
air_t_packed_literal(struct air_module *m, unsigned n, const air_type *elems)
{
   for (unsigned i = 0; i < n; i++) {
      if (!tinfo(m, elems[i])) {
         air_fail(m, "bad packed literal struct element");
         return 0;
      }
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_STRUCT_ANON, 1, 0, 0, n, elems,
                      NULL);
}

air_type
air_t_fn(struct air_module *m, air_type ret, unsigned n, const air_type *params)
{
   if (!tinfo(m, ret)) {
      air_fail(m, "bad function return type");
      return 0;
   }
   for (unsigned i = 0; i < n; i++) {
      if (!tinfo(m, params[i])) {
         air_fail(m, "bad function parameter type");
         return 0;
      }
   }
   return type_intern(m, KK_LLVM_TYPE_CODE_FUNCTION, 0, 0, ret, n, params,
                      NULL);
}

static const char *
skip_ws(const char *p)
{
   while (*p == ' ')
      p++;
   return p;
}

static air_type
parse_type(struct air_module *m, const char **pp)
{
   const char *p = skip_ws(*pp);
   air_type t = 0;
   if (*p == '<') {
      char *end;
      unsigned long n = strtoul(p + 1, &end, 10);
      p = skip_ws(end);
      if (*p != 'x') {
         air_fail(m, "bad vector type text");
         return 0;
      }
      p++;
      air_type e = parse_type(m, &p);
      p = skip_ws(p);
      if (*p != '>') {
         air_fail(m, "bad vector type text");
         return 0;
      }
      p++;
      t = air_t_vec(m, (unsigned)n, e);
   } else if (*p == '[') {
      char *end;
      unsigned long long n = strtoull(p + 1, &end, 10);
      p = skip_ws(end);
      if (*p != 'x') {
         air_fail(m, "bad array type text");
         return 0;
      }
      p++;
      air_type e = parse_type(m, &p);
      p = skip_ws(p);
      if (*p != ']') {
         air_fail(m, "bad array type text");
         return 0;
      }
      p++;
      t = air_t_array(m, n, e);
   } else if (*p == 'i' && p[1] >= '0' && p[1] <= '9') {
      char *end;
      unsigned long bits = strtoul(p + 1, &end, 10);
      p = end;
      t = air_t_int(m, (unsigned)bits);
   } else if (!strncmp(p, "float", 5)) {
      p += 5;
      t = air_t_float(m);
   } else if (!strncmp(p, "half", 4)) {
      p += 4;
      t = air_t_half(m);
   } else if (!strncmp(p, "void", 4)) {
      p += 4;
      t = air_t_void(m);
   } else if (*p == '{') {
      /* literal struct "{ a, b }" */
      air_type el[8];
      unsigned n = 0;
      p = skip_ws(p + 1);
      while (*p != '}') {
         if (n == 8) {
            air_fail(m, "literal struct text too long");
            return 0;
         }
         el[n++] = parse_type(m, &p);
         if (m->error)
            return 0;
         p = skip_ws(p);
         if (*p == ',')
            p = skip_ws(p + 1);
         else if (*p != '}') {
            air_fail(m, "bad literal struct text");
            return 0;
         }
      }
      p++;
      t = air_t_literal(m, n, el);
   } else if (*p == '%') {
      const char *s = ++p;
      while (*p && *p != ' ' && *p != '*' && *p != ',')
         p++;
      for (uint32_t i = 0; i < m->types.count; i++) {
         const struct air_type_info *ti = &m->types.data[i];
         if (ti->name && strlen(ti->name) == (size_t)(p - s) &&
             !strncmp(ti->name, s, p - s)) {
            t = i + 1;
            break;
         }
      }
      if (!t && p - s > 8 && p - s < 64 && !strncmp(s, "struct._", 8)) {
         /* Apple's opaque handle types (%struct._texture_2d_t etc.) */
         char nm[64];
         memcpy(nm, s, p - s);
         nm[p - s] = 0;
         t = air_t_opaque(m, nm);
      }
      if (!t) {
         air_fail(m, "unknown struct type in text");
         return 0;
      }
   } else {
      air_fail(m, "unknown type text '%s'", p);
      return 0;
   }
   /* pointer suffixes */
   for (;;) {
      p = skip_ws(p);
      unsigned as = 0;
      if (!strncmp(p, "addrspace(", 10)) {
         char *end;
         as = (unsigned)strtoul(p + 10, &end, 10);
         p = end;
         if (*p != ')') {
            air_fail(m, "bad addrspace text");
            return 0;
         }
         p = skip_ws(p + 1);
         if (*p != '*') {
            air_fail(m, "addrspace without pointer");
            return 0;
         }
      }
      if (*p != '*')
         break;
      p++;
      t = air_t_ptr(m, t, as);
   }
   *pp = p;
   return t;
}

air_type
air_t_parse(struct air_module *m, const char *text)
{
   const char *p = text;
   air_type t = parse_type(m, &p);
   if (t && *skip_ws(p) != '\0') {
      air_fail(m, "trailing type text '%s'", text);
      return 0;
   }
   return t;
}

bool
air_t_is_float(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (ti && ti->code == KK_LLVM_TYPE_CODE_VECTOR)
      ti = tinfo(m, ti->elem);
   return ti && (ti->code == KK_LLVM_TYPE_CODE_FLOAT ||
                 ti->code == KK_LLVM_TYPE_CODE_HALF);
}

bool
air_t_is_vector(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   return ti && ti->code == KK_LLVM_TYPE_CODE_VECTOR;
}

unsigned
air_t_vec_len(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   return (ti && ti->code == KK_LLVM_TYPE_CODE_VECTOR) ? ti->a : 0;
}

air_type
air_t_elem(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (!ti)
      return 0;
   switch (ti->code) {
   case KK_LLVM_TYPE_CODE_VECTOR:
   case KK_LLVM_TYPE_CODE_ARRAY:
   case KK_LLVM_TYPE_CODE_POINTER:
      return ti->elem;
   default:
      return 0;
   }
}

unsigned
air_t_int_bits(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   return (ti && ti->code == KK_LLVM_TYPE_CODE_INTEGER) ? ti->a : 0;
}

unsigned
air_t_scalar_bits(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (ti && ti->code == KK_LLVM_TYPE_CODE_VECTOR)
      ti = tinfo(m, ti->elem);
   if (!ti)
      return 0;
   switch (ti->code) {
   case KK_LLVM_TYPE_CODE_INTEGER:
      return ti->a;
   case KK_LLVM_TYPE_CODE_HALF:
      return 16;
   case KK_LLVM_TYPE_CODE_FLOAT:
      return 32;
   default:
      return 0;
   }
}

static bool
t_is_ptr(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   return ti && ti->code == KK_LLVM_TYPE_CODE_POINTER;
}

static bool
t_is_void(const struct air_module *m, air_type t)
{
   const struct air_type_info *ti = tinfo(m, t);
   return ti && ti->code == KK_LLVM_TYPE_CODE_VOID;
}

/* ------------------------------------------------------------------------
 * Constants
 * ------------------------------------------------------------------------ */

struct const_key {
   const struct air_const *c;
   const void *ops; /* air_value[] or uint64_t[] */
};

static uint64_t
const_hash_key(const struct air_const *c, const void *ops)
{
   uint64_t h = hash_mix(0x5678, c->type);
   h = hash_mix(h, c->code);
   h = hash_mix(h, c->bits);
   for (uint32_t i = 0; i < c->nops; i++) {
      h = hash_mix(h, c->code == AIR_CC_DATA ? ((const uint64_t *)ops)[i]
                                             : ((const air_value *)ops)[i]);
   }
   return h;
}

static uint64_t
const_rehash(const struct air_module *m, uint32_t idx)
{
   const struct air_const *c = &m->consts.data[idx];
   const void *ops = c->code == AIR_CC_DATA
                        ? (const void *)(m->data_ops.data + c->first)
                        : (const void *)(m->value_ops.data + c->first);
   return const_hash_key(c, ops);
}

static bool
const_eq(const struct air_module *m, uint32_t idx, const void *key)
{
   const struct const_key *k = key;
   const struct air_const *c = &m->consts.data[idx];
   if (c->type != k->c->type || c->code != k->c->code ||
       c->bits != k->c->bits || c->nops != k->c->nops)
      return false;
   if (c->code == AIR_CC_DATA)
      return !memcmp(m->data_ops.data + c->first, k->ops,
                     c->nops * sizeof(uint64_t));
   if (c->code == AIR_CC_AGG)
      return !memcmp(m->value_ops.data + c->first, k->ops,
                     c->nops * sizeof(air_value));
   return true;
}

static air_value
const_intern(struct air_module *m, air_type t, uint8_t code, uint64_t bits,
             uint32_t nops, const void *ops)
{
   if (m->error)
      return 0;
   if (!tinfo(m, t)) {
      air_fail(m, "constant without type");
      return 0;
   }
   struct air_const c = { .type = t, .code = code, .bits = bits, .nops = nops };
   uint64_t h = const_hash_key(&c, ops);
   struct const_key key = { &c, ops };
   uint32_t found = hset_find(m, &m->const_set, h, const_eq, &key);
   if (found != UINT32_MAX)
      return ((uint32_t)AIR_VK_CONST << 29) | found;

   if (code == AIR_CC_DATA) {
      c.first = m->data_ops.count;
      for (uint32_t i = 0; i < nops; i++) {
         if (ARR_PUSH(m, m->data_ops, ((const uint64_t *)ops)[i]) == UINT32_MAX)
            return 0;
      }
   } else if (code == AIR_CC_AGG) {
      c.first = m->value_ops.count;
      for (uint32_t i = 0; i < nops; i++) {
         if (ARR_PUSH(m, m->value_ops, ((const air_value *)ops)[i]) == UINT32_MAX)
            return 0;
      }
   }
   if (m->consts.count >= (1u << 29)) {
      air_fail(m, "too many constants");
      return 0;
   }
   uint32_t idx = ARR_PUSH(m, m->consts, c);
   if (idx == UINT32_MAX)
      return 0;
   if (!hset_add(m, &m->const_set, h, idx, const_rehash))
      return 0;
   return ((uint32_t)AIR_VK_CONST << 29) | idx;
}

static uint64_t
mask_bits(uint64_t bits, unsigned width)
{
   return width >= 64 ? bits : (bits & ((1ull << width) - 1));
}

air_value
air_c_int(struct air_module *m, air_type t, uint64_t bits)
{
   unsigned w = air_t_int_bits(m, t);
   if (!w) {
      air_fail(m, "air_c_int on a non-integer type");
      return 0;
   }
   return const_intern(m, t, AIR_CC_INT, mask_bits(bits, w), 0, NULL);
}

air_value
air_c_fp(struct air_module *m, air_type t, uint64_t bits)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (!ti || (ti->code != KK_LLVM_TYPE_CODE_FLOAT &&
               ti->code != KK_LLVM_TYPE_CODE_HALF)) {
      air_fail(m, "air_c_fp on a non-float type");
      return 0;
   }
   unsigned w = ti->code == KK_LLVM_TYPE_CODE_HALF ? 16 : 32;
   return const_intern(m, t, AIR_CC_FP, mask_bits(bits, w), 0, NULL);
}

air_value
air_c_undef(struct air_module *m, air_type t)
{
   return const_intern(m, t, AIR_CC_UNDEF, 0, 0, NULL);
}

air_value
air_c_null(struct air_module *m, air_type t)
{
   return const_intern(m, t, AIR_CC_NULL, 0, 0, NULL);
}

air_value
air_c_aggregate(struct air_module *m, air_type t, unsigned n,
                const air_value *elems)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (!ti || (ti->code != KK_LLVM_TYPE_CODE_VECTOR &&
               ti->code != KK_LLVM_TYPE_CODE_ARRAY)) {
      air_fail(m, "aggregate constant of a non-aggregate type");
      return 0;
   }
   uint64_t len = ti->code == KK_LLVM_TYPE_CODE_VECTOR ? ti->a : ti->n;
   if (len != n) {
      air_fail(m, "aggregate constant length mismatch");
      return 0;
   }
   for (unsigned i = 0; i < n; i++) {
      if (AIR_VALUE_KIND(elems[i]) != AIR_VK_CONST ||
          air_value_type(m, elems[i]) != ti->elem) {
         air_fail(m, "aggregate element is not a constant of the element type");
         return 0;
      }
   }
   return const_intern(m, t, AIR_CC_AGG, 0, n, elems);
}

air_value
air_c_data(struct air_module *m, air_type t, unsigned n, const uint64_t *elems)
{
   const struct air_type_info *ti = tinfo(m, t);
   if (!ti || (ti->code != KK_LLVM_TYPE_CODE_VECTOR &&
               ti->code != KK_LLVM_TYPE_CODE_ARRAY)) {
      air_fail(m, "data constant of a non-aggregate type");
      return 0;
   }
   uint64_t len = ti->code == KK_LLVM_TYPE_CODE_VECTOR ? ti->a : ti->n;
   unsigned w = air_t_int_bits(m, ti->elem);
   if (len != n || !w) {
      air_fail(m, "data constant must be integer elements of the right count");
      return 0;
   }
   uint64_t *masked = malloc((n ? n : 1) * sizeof(uint64_t));
   if (!masked) {
      air_oom(m);
      return 0;
   }
   for (unsigned i = 0; i < n; i++)
      masked[i] = mask_bits(elems[i], w);
   air_value v = const_intern(m, t, AIR_CC_DATA, 0, n, masked);
   free(masked);
   return v;
}

air_value
air_c_splat(struct air_module *m, air_type t, uint64_t bits)
{
   unsigned n = air_t_vec_len(m, t);
   air_type et = n ? air_t_elem(m, t) : t;
   air_value s = air_t_is_float(m, et) ? air_c_fp(m, et, bits)
                                       : air_c_int(m, et, bits);
   if (!n || !s)
      return s;
   air_value elems[16];
   if (n > 16) {
      air_fail(m, "splat wider than 16");
      return 0;
   }
   for (unsigned i = 0; i < n; i++)
      elems[i] = s;
   return air_c_aggregate(m, t, n, elems);
}

/* ------------------------------------------------------------------------
 * Attributes
 * ------------------------------------------------------------------------ */

struct attr_tok {
   uint8_t kind; /* 0 enum, 1 int, 3 string key, 4 string key+value */
   uint32_t id;
   uint64_t val;
   char key[64];
   char value[32];
   char name[32]; /* enum/int name, for sorting */
};

static const struct {
   const char *name;
   uint32_t id;
   bool is_int;
} attr_names[] = {
   { "align", 1, true },          { "argmemonly", 45, false },
   { "convergent", 43, false },   { "dereferenceable", 41, true },
   { "immarg", 60, false },       { "inaccessiblememonly", 49, false },
   { "mustprogress", 70, false }, { "noalias", 9, false },
   { "nocallback", 71, false },   { "nocapture", 11, false },
   { "nofree", 62, false },       { "noinline", 14, false },
   { "nonnull", 39, false },      { "nosync", 63, false },
   { "noundef", 68, false },      { "nounwind", 18, false },
   { "readnone", 20, false },     { "readonly", 21, false },
   { "speculatable", 53, false }, { "willreturn", 61, false },
   { "writeonly", 52, false },
};

/* Parse attribute text (LLVM's printed form) into tokens. */
static unsigned
attr_parse(struct air_module *m, const char *text, struct attr_tok *out,
           unsigned max)
{
   unsigned n = 0;
   const char *p = text;
   while (*(p = skip_ws(p))) {
      if (n == max) {
         air_fail(m, "too many attributes");
         return 0;
      }
      struct attr_tok *t = &out[n];
      memset(t, 0, sizeof(*t));
      if (*p == '"') {
         const char *k = ++p;
         while (*p && *p != '"')
            p++;
         if (!*p || (size_t)(p - k) >= sizeof(t->key)) {
            air_fail(m, "bad string attribute");
            return 0;
         }
         memcpy(t->key, k, p - k);
         p++;
         t->kind = 3;
         if (*p == '=') {
            p++;
            if (*p != '"') {
               air_fail(m, "bad string attribute value");
               return 0;
            }
            const char *v = ++p;
            while (*p && *p != '"')
               p++;
            if (!*p || (size_t)(p - v) >= sizeof(t->value)) {
               air_fail(m, "bad string attribute value");
               return 0;
            }
            memcpy(t->value, v, p - v);
            p++;
            t->kind = 4;
         }
      } else {
         const char *w = p;
         while (*p && *p != ' ' && *p != '(')
            p++;
         size_t len = p - w;
         unsigned i;
         for (i = 0; i < sizeof(attr_names) / sizeof(attr_names[0]); i++) {
            if (strlen(attr_names[i].name) == len &&
                !strncmp(attr_names[i].name, w, len))
               break;
         }
         if (i == sizeof(attr_names) / sizeof(attr_names[0])) {
            air_fail(m, "unknown attribute '%.*s'", (int)len, w);
            return 0;
         }
         t->id = attr_names[i].id;
         snprintf(t->name, sizeof(t->name), "%s", attr_names[i].name);
         if (attr_names[i].is_int) {
            t->kind = 1;
            /* "align 4" or "dereferenceable(4)" */
            if (*p == '(')
               p++;
            p = skip_ws(p);
            char *end;
            t->val = strtoull(p, &end, 10);
            if (end == p) {
               air_fail(m, "integer attribute without value");
               return 0;
            }
            p = end;
            if (*p == ')')
               p++;
         }
      }
      n++;
   }
   return n;
}

static int
attr_cmp(const void *a, const void *b)
{
   const struct attr_tok *x = a, *y = b;
   int cx = x->kind >= 3 ? 2 : x->kind, cy = y->kind >= 3 ? 2 : y->kind;
   if (cx != cy)
      return cx - cy;
   return cx == 2 ? strcmp(x->key, y->key) : strcmp(x->name, y->name);
}

/* Canonical text: enum attrs, int attrs, strings, each sorted by name. */
static char *
attr_canon(struct air_module *m, const char *a, const char *b)
{
   struct attr_tok toks[40];
   unsigned n = attr_parse(m, a ? a : "", toks, 40);
   if (b && !m->error)
      n += attr_parse(m, b, toks + n, 40 - n);
   if (m->error)
      return NULL;
   qsort(toks, n, sizeof(toks[0]), attr_cmp);
   char buf[1024];
   size_t len = 0;
   buf[0] = '\0';
   for (unsigned i = 0; i < n; i++) {
      if (i > 0 && !attr_cmp(&toks[i], &toks[i - 1])) {
         /* Same name: identical is a duplicate; a different value (e.g.
          * a call-site align 16 against a declared align 4) is a conflict,
          * since qsort would otherwise keep either one. */
         if (toks[i].kind != toks[i - 1].kind ||
             toks[i].val != toks[i - 1].val ||
             strcmp(toks[i].value, toks[i - 1].value) != 0) {
            air_fail(m, "conflicting values for attribute '%s'",
                     toks[i].kind >= 3 ? toks[i].key : toks[i].name);
            return NULL;
         }
         continue;
      }
      int w;
      switch (toks[i].kind) {
      case 0:
         w = snprintf(buf + len, sizeof(buf) - len, "%s%s", len ? " " : "",
                      toks[i].name);
         break;
      case 1:
         w = snprintf(buf + len, sizeof(buf) - len, "%s%s(%llu)",
                      len ? " " : "", toks[i].name,
                      (unsigned long long)toks[i].val);
         break;
      case 3:
         w = snprintf(buf + len, sizeof(buf) - len, "%s\"%s\"", len ? " " : "",
                      toks[i].key);
         break;
      default:
         w = snprintf(buf + len, sizeof(buf) - len, "%s\"%s\"=\"%s\"",
                      len ? " " : "", toks[i].key, toks[i].value);
         break;
      }
      if (w < 0 || (size_t)w >= sizeof(buf) - len) {
         air_fail(m, "attribute text too long");
         return NULL;
      }
      len += w;
   }
   return air_strdup(m, buf);
}

/* Group id (1-based) for (index, canonical text). */
static uint32_t
attr_group(struct air_module *m, uint32_t index, const char *canon)
{
   for (uint32_t i = 0; i < m->groups.count; i++) {
      if (m->groups.data[i].index == index &&
          !strcmp(m->groups.data[i].text, canon))
         return i + 1;
   }
   struct air_attr_group g = { index, air_strdup(m, canon) };
   if (!g.text)
      return 0;
   uint32_t idx = ARR_PUSH(m, m->groups, g);
   if (idx == UINT32_MAX) {
      free(g.text);
      return 0;
   }
   return idx + 1;
}

/* Attribute list id (1-based) from a function set and per-parameter sets
 * (canonical text, NULL/empty = none). 0 when everything is empty. */
static uint32_t
attr_list(struct air_module *m, const char *fn, unsigned nparams,
          char *const *params)
{
   uint32_t ids[40];
   unsigned n = 0;
   if (fn && *fn)
      ids[n++] = attr_group(m, 0xFFFFFFFFu, fn);
   for (unsigned p = 0; p < nparams; p++) {
      if (params && params[p] && *params[p]) {
         if (n == 40) {
            air_fail(m, "too many attribute groups");
            return 0;
         }
         ids[n++] = attr_group(m, p + 1, params[p]);
      }
   }
   if (m->error || !n)
      return 0;
   for (uint32_t i = 0; i < m->lists.count; i++) {
      const struct air_attr_list *l = &m->lists.data[i];
      if (l->nops == n && !memcmp(m->list_ops.data + l->first, ids,
                                  n * sizeof(uint32_t)))
         return i + 1;
   }
   struct air_attr_list l = { m->list_ops.count, n };
   for (unsigned i = 0; i < n; i++) {
      if (ARR_PUSH(m, m->list_ops, ids[i]) == UINT32_MAX)
         return 0;
   }
   uint32_t idx = ARR_PUSH(m, m->lists, l);
   return idx == UINT32_MAX ? 0 : idx + 1;
}

/* ------------------------------------------------------------------------
 * Globals and functions
 * ------------------------------------------------------------------------ */

air_value
air_global(struct air_module *m, const char *name, air_type valtype,
           unsigned addrspace, bool is_const, enum air_linkage linkage,
           unsigned align, air_value init)
{
   if (m->error)
      return 0;
   if (!tinfo(m, valtype) || (align & (align - 1)) || !align) {
      air_fail(m, "bad global");
      return 0;
   }
   if (init && (AIR_VALUE_KIND(init) != AIR_VK_CONST ||
                air_value_type(m, init) != valtype)) {
      air_fail(m, "global initialiser must be a constant of the value type");
      return 0;
   }
   struct air_gvar g = {
      .name = air_strdup(m, name),
      .valtype = valtype,
      .ptrtype = air_t_ptr(m, valtype, addrspace),
      .addrspace = addrspace,
      .is_const = is_const,
      .linkage = linkage,
      .align = align,
      .init = init,
   };
   if (!g.name || !g.ptrtype) {
      free(g.name);
      return 0;
   }
   uint32_t idx = ARR_PUSH(m, m->gvars, g);
   if (idx == UINT32_MAX) {
      free(g.name);
      return 0;
   }
   return ((uint32_t)AIR_VK_GVAR << 29) | idx;
}

static uint64_t
decl_rehash(const struct air_module *m, uint32_t idx)
{
   return hash_str(0x9abc, m->funcs.data[idx].name);
}

static bool
decl_eq(const struct air_module *m, uint32_t idx, const void *key)
{
   return !strcmp(m->funcs.data[idx].name, key);
}

static char *
nth_field(struct air_module *m, const char *s, char sep, unsigned n)
{
   /* n-th field of s split on sep at nesting depth 0 */
   int depth = 0;
   unsigned f = 0;
   const char *start = s;
   for (const char *p = s;; p++) {
      if (*p == '(' || *p == '<' || *p == '[')
         depth++;
      else if (*p == ')' || *p == '>' || *p == ']')
         depth--;
      if (*p == '\0' || (*p == sep && depth == 0)) {
         if (f == n) {
            char *r = malloc(p - start + 1);
            if (!r) {
               air_oom(m);
               return NULL;
            }
            memcpy(r, start, p - start);
            r[p - start] = '\0';
            return r;
         }
         if (*p == '\0')
            return air_strdup(m, "");
         f++;
         start = p + 1;
      }
   }
}

static unsigned
count_fields(const char *s, char sep)
{
   if (!*s)
      return 0;
   int depth = 0;
   unsigned n = 1;
   for (const char *p = s; *p; p++) {
      if (*p == '(' || *p == '<' || *p == '[')
         depth++;
      else if (*p == ')' || *p == '>' || *p == ']')
         depth--;
      else if (*p == sep && depth == 0)
         n++;
   }
   return n;
}

static int
decl_info_cmp(const void *key, const void *ent)
{
   return strcmp((const char *)key, ((const struct air_decl_info *)ent)->name);
}

air_value
air_declare(struct air_module *m, const char *name)
{
   if (m->error)
      return 0;
   uint64_t h = hash_str(0x9abc, name);
   uint32_t found = hset_find(m, &m->decl_set, h, decl_eq, name);
   if (found != UINT32_MAX)
      return ((uint32_t)AIR_VK_FUNC << 29) | found;

   const struct air_decl_info *d =
      bsearch(name, air_decl_table, AIR_DECL_COUNT, sizeof(air_decl_table[0]),
              decl_info_cmp);
   if (!d)
      return 0; /* caller falls back */

   unsigned np = count_fields(d->params, ',');
   air_type ptypes[16];
   if (np > 16) {
      air_fail(m, "declare %s: too many parameters", name);
      return 0;
   }
   for (unsigned i = 0; i < np; i++) {
      char *f = nth_field(m, d->params, ',', i);
      ptypes[i] = f ? air_t_parse(m, f) : 0;
      free(f);
   }
   air_type ret = air_t_parse(m, d->ret);
   air_type fnt = air_t_fn(m, ret, np, ptypes);
   if (m->error)
      return 0;

   struct air_func fn = {
      .name = air_strdup(m, name),
      .fntype = fnt,
      .ptrtype = air_t_ptr(m, fnt, 0),
      .decl = d,
      .nparams = np,
   };
   fn.fn_attrs = attr_canon(m, d->fn_attrs, NULL);
   fn.param_attrs = calloc(np ? np : 1, sizeof(char *));
   if (!fn.param_attrs)
      air_oom(m);
   for (unsigned i = 0; i < np && !m->error; i++) {
      char *f = nth_field(m, d->param_attrs, ';', i);
      fn.param_attrs[i] = f ? attr_canon(m, f, NULL) : NULL;
      free(f);
   }
   if (!m->error)
      fn.attr_list = attr_list(m, fn.fn_attrs, np, fn.param_attrs);
   uint32_t idx = m->error ? UINT32_MAX : ARR_PUSH(m, m->funcs, fn);
   if (idx == UINT32_MAX) {
      free(fn.name);
      free(fn.fn_attrs);
      for (unsigned i = 0; fn.param_attrs && i < np; i++)
         free(fn.param_attrs[i]);
      free(fn.param_attrs);
      return 0;
   }
   if (!hset_add(m, &m->decl_set, h, idx, decl_rehash))
      return 0;
   return ((uint32_t)AIR_VK_FUNC << 29) | idx;
}

/* ------------------------------------------------------------------------
 * Blocks and instructions
 * ------------------------------------------------------------------------ */

air_block
air_block_new(struct air_module *m)
{
   if (m->error)
      return 0;
   struct air_bb b = { 0 };
   uint32_t idx = ARR_PUSH(m, m->bbs, b);
   return idx == UINT32_MAX ? 0 : idx + 1;
}

void
air_block_begin(struct air_module *m, air_block b)
{
   if (m->error)
      return;
   if (!b || b > m->bbs.count || m->bbs.data[b - 1].placed) {
      air_fail(m, "air_block_begin: bad or already placed block");
      return;
   }
   struct air_bb *bb = &m->bbs.data[b - 1];
   bb->placed = true;
   bb->layout = m->layout.count;
   if (ARR_PUSH(m, m->layout, b) == UINT32_MAX)
      return;
   m->cur = b;
}

air_block
air_block_current(const struct air_module *m)
{
   return m->cur;
}

static bool
inst_is_term(uint8_t op)
{
   return op == AIR_I_BR || op == AIR_I_CONDBR || op == AIR_I_RET;
}

bool
air_block_terminated(const struct air_module *m, air_block b)
{
   if (!b || b > m->bbs.count)
      return false;
   const struct air_bb *bb = &m->bbs.data[b - 1];
   return bb->insts.count &&
          inst_is_term(m->insts.data[bb->insts.data[bb->insts.count - 1]].op);
}

air_type
air_value_type(const struct air_module *m, air_value v)
{
   uint32_t i = AIR_VALUE_INDEX(v);
   switch (AIR_VALUE_KIND(v)) {
   case AIR_VK_GVAR:
      return i < m->gvars.count ? m->gvars.data[i].ptrtype : 0;
   case AIR_VK_FUNC:
      return i < m->funcs.count ? m->funcs.data[i].ptrtype : 0;
   case AIR_VK_CONST:
      return i < m->consts.count ? m->consts.data[i].type : 0;
   case AIR_VK_ARG:
      return i < m->args.count ? m->args.data[i].desc.type : 0;
   case AIR_VK_INST:
      return i < m->insts.count ? m->insts.data[i].type : 0;
   default:
      return 0;
   }
}

static bool
value_ok(struct air_module *m, air_value v)
{
   if (!air_value_type(m, v)) {
      air_fail(m, "invalid value handle");
      return false;
   }
   return true;
}

/* Append an instruction to the current block. */
static air_value
inst_add(struct air_module *m, struct air_inst in, unsigned nops,
         const air_value *ops)
{
   if (m->error)
      return 0;
   if (!m->cur) {
      air_fail(m, "no current block");
      return 0;
   }
   if (air_block_terminated(m, m->cur)) {
      air_fail(m, "instruction after the block terminator");
      return 0;
   }
   for (unsigned i = 0; i < nops; i++) {
      if (!value_ok(m, ops[i]))
         return 0;
   }
   if (!in.type)
      in.type = air_t_void(m);
   in.first = m->value_ops.count;
   in.nops = nops;
   in.bb = m->cur;
   for (unsigned i = 0; i < nops; i++) {
      if (ARR_PUSH(m, m->value_ops, ops[i]) == UINT32_MAX)
         return 0;
   }
   if (m->insts.count >= (1u << 29)) {
      air_fail(m, "too many instructions");
      return 0;
   }
   uint32_t idx = ARR_PUSH(m, m->insts, in);
   if (idx == UINT32_MAX)
      return 0;
   struct air_bb *bb = &m->bbs.data[m->cur - 1];
   if (ARR_PUSH(m, bb->insts, idx) == UINT32_MAX)
      return 0;
   return ((uint32_t)AIR_VK_INST << 29) | idx;
}

static bool
fmf_ok(struct air_module *m, air_type t, uint8_t fmf)
{
   if (fmf && !air_t_is_float(m, t)) {
      air_fail(m, "fast-math flags on a non-float value");
      return false;
   }
   if (fmf & KK_LLVM_FMF_UNSAFE_ALGEBRA) {
      air_fail(m, "legacy UnsafeAlgebra bit set");
      return false;
   }
   return true;
}

/* IR R1 (16 Nov 2026): scalar integer constant folding. The emitter builds
 * constant shift masks and zext'd constant offsets that Apple's metallib
 * folds; folding them here keeps the module closer to what it optimises. */
static bool
const_int_of(const struct air_module *m, air_value v, uint64_t *bits)
{
   if (AIR_VALUE_KIND(v) != AIR_VK_CONST)
      return false;
   uint32_t i = AIR_VALUE_INDEX(v);
   if (i >= m->consts.count || m->consts.data[i].code != AIR_CC_INT ||
       air_t_is_vector(m, m->consts.data[i].type))
      return false;
   *bits = m->consts.data[i].bits;
   return true;
}

static uint64_t
sext_bits(uint64_t bits, unsigned width)
{
   return width >= 64 || !(bits >> (width - 1) & 1)
             ? bits
             : bits | ~((1ull << width) - 1);
}

air_value
air_binop(struct air_module *m, enum air_binop op, air_value a, air_value b,
          uint8_t fmf)
{
   if (m->error || !value_ok(m, a) || !value_ok(m, b))
      return 0;
   air_type t = air_value_type(m, a);
   if (air_value_type(m, b) != t) {
      air_fail(m, "binop operand types differ");
      return 0;
   }
   bool is_fp_op = op >= AIR_FADD;
   air_type st = air_t_is_vector(m, t) ? air_t_elem(m, t) : t;
   bool type_ok = is_fp_op ? air_t_is_float(m, t) : air_t_int_bits(m, st) != 0;
   if (!type_ok || !fmf_ok(m, t, fmf)) {
      air_fail(m, "binop kind does not match operand type");
      return 0;
   }
   uint64_t ca, cb;
   if (!is_fp_op && const_int_of(m, a, &ca) && const_int_of(m, b, &cb)) {
      switch (op) {
      case AIR_ADD: return air_c_int(m, t, ca + cb);
      case AIR_SUB: return air_c_int(m, t, ca - cb);
      case AIR_MUL: return air_c_int(m, t, ca * cb);
      case AIR_AND: return air_c_int(m, t, ca & cb);
      case AIR_OR:  return air_c_int(m, t, ca | cb);
      case AIR_XOR: return air_c_int(m, t, ca ^ cb);
      default: break; /* shifts and divisions can be poison/UB: keep them */
      }
   }
   struct air_inst in = { .op = AIR_I_BINOP, .sub = op, .fmf = fmf, .type = t };
   air_value ops[2] = { a, b };
   return inst_add(m, in, 2, ops);
}

air_value
air_fneg(struct air_module *m, air_value a, uint8_t fmf)
{
   if (m->error || !value_ok(m, a))
      return 0;
   air_type t = air_value_type(m, a);
   if (!air_t_is_float(m, t) || !fmf_ok(m, t, fmf)) {
      air_fail(m, "fneg of a non-float");
      return 0;
   }
   struct air_inst in = { .op = AIR_I_FNEG, .fmf = fmf, .type = t };
   return inst_add(m, in, 1, &a);
}

air_value
air_cast(struct air_module *m, enum air_castop op, air_value v, air_type dst)
{
   if (m->error || !value_ok(m, v))
      return 0;
   if (!tinfo(m, dst)) {
      air_fail(m, "cast to an invalid type");
      return 0;
   }
   air_type src = air_value_type(m, v);
   unsigned sb = air_t_scalar_bits(m, src), db = air_t_scalar_bits(m, dst);
   bool ok;
   switch (op) {
   case AIR_TRUNC:
      ok = air_t_int_bits(m, air_t_is_vector(m, src) ? air_t_elem(m, src) : src) &&
           air_t_int_bits(m, air_t_is_vector(m, dst) ? air_t_elem(m, dst) : dst) &&
           db < sb;
      break;
   case AIR_ZEXT:
   case AIR_SEXT:
      ok = !air_t_is_float(m, src) && !air_t_is_float(m, dst) && sb && db > sb;
      break;
   case AIR_FPTRUNC:
      ok = air_t_is_float(m, src) && air_t_is_float(m, dst) && db < sb;
      break;
   case AIR_FPEXT:
      ok = air_t_is_float(m, src) && air_t_is_float(m, dst) && db > sb;
      break;
   case AIR_FPTOUI:
   case AIR_FPTOSI:
      ok = air_t_is_float(m, src) && !air_t_is_float(m, dst) && db;
      break;
   case AIR_UITOFP:
   case AIR_SITOFP:
      ok = !air_t_is_float(m, src) && sb && air_t_is_float(m, dst);
      break;
   case AIR_PTRTOINT:
      ok = t_is_ptr(m, src) && air_t_int_bits(m, dst);
      break;
   case AIR_INTTOPTR:
      ok = air_t_int_bits(m, src) && t_is_ptr(m, dst);
      break;
   case AIR_BITCAST:
      ok = (t_is_ptr(m, src) && t_is_ptr(m, dst) &&
            tinfo(m, src)->a == tinfo(m, dst)->a) ||
           (!t_is_ptr(m, src) && !t_is_ptr(m, dst) && sb &&
            sb * (air_t_vec_len(m, src) ? air_t_vec_len(m, src) : 1) ==
               db * (air_t_vec_len(m, dst) ? air_t_vec_len(m, dst) : 1));
      break;
   default:
      ok = false;
      break;
   }
   if (ok && op != AIR_BITCAST && op != AIR_PTRTOINT && op != AIR_INTTOPTR &&
       air_t_vec_len(m, src) != air_t_vec_len(m, dst))
      ok = false;
   if (!ok) {
      air_fail(m, "invalid cast %d", op);
      return 0;
   }
   uint64_t c;
   if ((op == AIR_ZEXT || op == AIR_SEXT || op == AIR_TRUNC) &&
       const_int_of(m, v, &c)) {
      /* const_int_of rejects vectors, so src and dst are scalar ints */
      return air_c_int(m, dst, op == AIR_SEXT ? sext_bits(c, sb) : c);
   }
   struct air_inst in = { .op = AIR_I_CAST, .sub = op, .type = dst };
   return inst_add(m, in, 1, &v);
}

air_value
air_cmp(struct air_module *m, unsigned pred, air_value a, air_value b,
        uint8_t fmf)
{
   if (m->error || !value_ok(m, a) || !value_ok(m, b))
      return 0;
   air_type t = air_value_type(m, a);
   if (air_value_type(m, b) != t) {
      air_fail(m, "compare operand types differ");
      return 0;
   }
   bool fp = pred <= KK_LLVM_FCMP_TRUE;
   bool ip = pred >= KK_LLVM_ICMP_EQ && pred <= KK_LLVM_ICMP_SLE;
   if ((fp && !air_t_is_float(m, t)) || (!fp && !ip) ||
       (ip && air_t_is_float(m, t)) || !fmf_ok(m, t, fmf)) {
      air_fail(m, "compare predicate does not match operand type");
      return 0;
   }
   air_type rt = air_t_int(m, 1);
   if (air_t_is_vector(m, t))
      rt = air_t_vec(m, air_t_vec_len(m, t), rt);
   struct air_inst in = { .op = AIR_I_CMP, .sub = pred, .fmf = fmf, .type = rt };
   air_value ops[2] = { a, b };
   return inst_add(m, in, 2, ops);
}

air_value
air_select(struct air_module *m, air_value cond, air_value t, air_value f,
           uint8_t fmf)
{
   if (m->error || !value_ok(m, cond) || !value_ok(m, t) || !value_ok(m, f))
      return 0;
   air_type ty = air_value_type(m, t);
   air_type ct = air_value_type(m, cond);
   if (air_value_type(m, f) != ty || air_t_scalar_bits(m, ct) != 1 ||
       air_t_is_float(m, ct) ||
       (air_t_is_vector(m, ct) && air_t_vec_len(m, ct) != air_t_vec_len(m, ty)) ||
       !fmf_ok(m, ty, fmf)) {
      air_fail(m, "invalid select");
      return 0;
   }
   struct air_inst in = { .op = AIR_I_SELECT, .fmf = fmf, .type = ty };
   air_value ops[3] = { t, f, cond };
   return inst_add(m, in, 3, ops);
}

air_value
air_extract(struct air_module *m, air_value vec, unsigned idx)
{
   if (m->error || !value_ok(m, vec))
      return 0;
   air_type vt = air_value_type(m, vec);
   if (idx >= air_t_vec_len(m, vt)) {
      air_fail(m, "extractelement index out of range");
      return 0;
   }
   /* Apple's -O0 form uses an i64 index */
   air_value ops[2] = { vec, air_c_int(m, air_t_int(m, 64), idx) };
   struct air_inst in = { .op = AIR_I_EXTRACT, .type = air_t_elem(m, vt) };
   return inst_add(m, in, 2, ops);
}

air_value
air_extractvalue(struct air_module *m, air_value agg, unsigned idx)
{
   if (m->error || !value_ok(m, agg))
      return 0;
   const struct air_type_info *ti = tinfo(m, air_value_type(m, agg));
   if (!ti || (ti->code != KK_LLVM_TYPE_CODE_STRUCT_ANON &&
               ti->code != KK_LLVM_TYPE_CODE_STRUCT_NAMED) ||
       idx >= ti->nops) {
      air_fail(m, "invalid extractvalue");
      return 0;
   }
   /* the index is a literal of the record, kept in align */
   struct air_inst in = { .op = AIR_I_EXTRACTVAL, .align = idx,
                          .type = m->type_ops.data[ti->first + idx] };
   return inst_add(m, in, 1, &agg);
}

air_value
air_insertvalue(struct air_module *m, air_value agg, air_value elt,
                unsigned idx)
{
   if (m->error || !value_ok(m, agg) || !value_ok(m, elt))
      return 0;
   const air_type at = air_value_type(m, agg);
   const struct air_type_info *ti = tinfo(m, at);
   if (!ti) {
      air_fail(m, "invalid insertvalue");
      return 0;
   }
   air_type expected_elt = 0;
   if (ti->code == KK_LLVM_TYPE_CODE_STRUCT_ANON ||
       ti->code == KK_LLVM_TYPE_CODE_STRUCT_NAMED) {
      if (idx < ti->nops)
         expected_elt = m->type_ops.data[ti->first + idx];
   } else if (ti->code == KK_LLVM_TYPE_CODE_ARRAY) {
      if (idx < ti->n)
         expected_elt = ti->elem;
   }
   if (!expected_elt || air_value_type(m, elt) != expected_elt) {
      air_fail(m, "invalid insertvalue");
      return 0;
   }
   air_value ops[2] = { agg, elt };
   struct air_inst in = { .op = AIR_I_INSERTVAL, .align = idx, .type = at };
   return inst_add(m, in, 2, ops);
}

air_value
air_insert(struct air_module *m, air_value vec, air_value elt, unsigned idx)
{
   if (m->error || !value_ok(m, vec) || !value_ok(m, elt))
      return 0;
   air_type vt = air_value_type(m, vec);
   if (idx >= air_t_vec_len(m, vt) ||
       air_value_type(m, elt) != air_t_elem(m, vt)) {
      air_fail(m, "invalid insertelement");
      return 0;
   }
   /* Apple's -O0 form uses an i32 index */
   air_value ops[3] = { vec, elt, air_c_int(m, air_t_int(m, 32), idx) };
   struct air_inst in = { .op = AIR_I_INSERT, .type = vt };
   return inst_add(m, in, 3, ops);
}

air_value
air_phi(struct air_module *m, air_type t, uint8_t fmf)
{
   if (m->error)
      return 0;
   if (!tinfo(m, t) || t_is_void(m, t)) {
      air_fail(m, "phi of an invalid or void type");
      return 0;
   }
   if (!fmf_ok(m, t, fmf))
      return 0;
   /* phis must come first in their block */
   const struct air_bb *bb = m->cur ? &m->bbs.data[m->cur - 1] : NULL;
   if (bb && bb->insts.count &&
       m->insts.data[bb->insts.data[bb->insts.count - 1]].op != AIR_I_PHI) {
      air_fail(m, "phi after a non-phi instruction");
      return 0;
   }
   struct air_inst in = { .op = AIR_I_PHI, .fmf = fmf, .type = t };
   air_value v = inst_add(m, in, 0, NULL);
   if (v)
      m->insts.data[AIR_VALUE_INDEX(v)].first = 0; /* empty incoming list */
   return v;
}

void
air_phi_add(struct air_module *m, air_value phi, air_value v, air_block from)
{
   if (m->error || !value_ok(m, v))
      return;
   if (AIR_VALUE_KIND(phi) != AIR_VK_INST ||
       AIR_VALUE_INDEX(phi) >= m->insts.count ||
       m->insts.data[AIR_VALUE_INDEX(phi)].op != AIR_I_PHI) {
      air_fail(m, "air_phi_add on a non-phi");
      return;
   }
   struct air_inst *in = &m->insts.data[AIR_VALUE_INDEX(phi)];
   if (air_value_type(m, v) != in->type || !from || from > m->bbs.count) {
      air_fail(m, "phi incoming type or block mismatch");
      return;
   }
   struct air_phi_in pi = { v, from, in->first };
   uint32_t idx = ARR_PUSH(m, m->phi_in, pi);
   if (idx == UINT32_MAX)
      return;
   in = &m->insts.data[AIR_VALUE_INDEX(phi)];
   in->first = idx + 1;
   in->nops++;
}

static unsigned
log2_align(unsigned a)
{
   unsigned l = 0;
   while ((1u << l) < a)
      l++;
   return l;
}

air_value
air_alloca(struct air_module *m, air_type t, unsigned align)
{
   if (m->error)
      return 0;
   if (!tinfo(m, t) || !align || (align & (align - 1))) {
      air_fail(m, "bad alloca");
      return 0;
   }
   if (!m->layout.count || m->cur != m->layout.data[0]) {
      air_fail(m, "alloca outside the entry block");
      return 0;
   }
   air_value one = air_c_int(m, air_t_int(m, 32), 1);
   struct air_inst in = {
      .op = AIR_I_ALLOCA, .align = align, .type = air_t_ptr(m, t, 0),
      .type2 = t,
   };
   return inst_add(m, in, 1, &one);
}

air_value
air_gep(struct air_module *m, air_type src_elem, air_value base,
        unsigned nidx, const air_value *idx, air_type result)
{
   if (m->error || !value_ok(m, base))
      return 0;
   air_type bt = air_value_type(m, base);
   if (!t_is_ptr(m, bt) || air_t_elem(m, bt) != src_elem ||
       !t_is_ptr(m, result) || !nidx || nidx > 8) {
      air_fail(m, "invalid getelementptr");
      return 0;
   }
   air_value ops[9];
   ops[0] = base;
   for (unsigned i = 0; i < nidx; i++) {
      if (!air_t_int_bits(m, air_value_type(m, idx[i]))) {
         air_fail(m, "getelementptr index is not an integer");
         return 0;
      }
      ops[i + 1] = idx[i];
   }
   struct air_inst in = { .op = AIR_I_GEP, .type = result, .type2 = src_elem };
   return inst_add(m, in, nidx + 1, ops);
}

air_value
air_load(struct air_module *m, air_type t, air_value ptr, unsigned align,
         bool is_volatile)
{
   if (m->error || !value_ok(m, ptr))
      return 0;
   air_type pt = air_value_type(m, ptr);
   if (!t_is_ptr(m, pt) || air_t_elem(m, pt) != t || !align ||
       (align & (align - 1))) {
      air_fail(m, "invalid load");
      return 0;
   }
   struct air_inst in = {
      .op = AIR_I_LOAD, .vol = is_volatile, .align = align, .type = t,
   };
   return inst_add(m, in, 1, &ptr);
}

void
air_store(struct air_module *m, air_value val, air_value ptr, unsigned align,
          bool is_volatile)
{
   if (m->error || !value_ok(m, ptr) || !value_ok(m, val))
      return;
   air_type pt = air_value_type(m, ptr);
   if (!t_is_ptr(m, pt) || air_t_elem(m, pt) != air_value_type(m, val) ||
       !align || (align & (align - 1))) {
      air_fail(m, "invalid store");
      return;
   }
   struct air_inst in = { .op = AIR_I_STORE, .vol = is_volatile, .align = align };
   air_value ops[2] = { ptr, val };
   inst_add(m, in, 2, ops);
}

air_value
air_call(struct air_module *m, air_value fn, unsigned nargs,
         const air_value *args, uint8_t fmf, unsigned ptr_deref)
{
   if (m->error)
      return 0;
   if (AIR_VALUE_KIND(fn) != AIR_VK_FUNC ||
       AIR_VALUE_INDEX(fn) >= m->funcs.count ||
       !m->funcs.data[AIR_VALUE_INDEX(fn)].decl) {
      air_fail(m, "call target is not a declare");
      return 0;
   }
   const struct air_func *f = &m->funcs.data[AIR_VALUE_INDEX(fn)];
   const struct air_type_info *ft = tinfo(m, f->fntype);
   if (nargs != ft->nops || nargs > 16) {
      air_fail(m, "call to %s: %u arguments, %u expected", f->name, nargs,
               ft->nops);
      return 0;
   }
   for (unsigned i = 0; i < nargs; i++) {
      if (!value_ok(m, args[i]) ||
          air_value_type(m, args[i]) != m->type_ops.data[ft->first + i]) {
         air_fail(m, "call to %s: argument %u type mismatch", f->name, i);
         return 0;
      }
   }
   if (!fmf_ok(m, ft->elem, fmf))
      return 0;

   /* Call-site attributes: the declaration's, plus Apple's
    * "nonnull align N dereferenceable(N)" on pointer arguments when asked. */
   uint32_t list = f->attr_list;
   if (ptr_deref && f->deref_bytes == ptr_deref) {
      list = f->deref_list; /* cached: depends only on (declare, N) */
   } else if (ptr_deref) {
      char *params[16] = { 0 };
      char extra[64];
      snprintf(extra, sizeof(extra), "nonnull align %u dereferenceable(%u)",
               ptr_deref, ptr_deref);
      for (unsigned i = 0; i < nargs; i++) {
         bool is_ptr = t_is_ptr(m, m->type_ops.data[ft->first + i]);
         params[i] = is_ptr ? attr_canon(m, f->param_attrs[i], extra)
                            : air_strdup(m, f->param_attrs[i] ? f->param_attrs[i] : "");
      }
      f = &m->funcs.data[AIR_VALUE_INDEX(fn)];
      list = m->error ? 0 : attr_list(m, f->fn_attrs, nargs, params);
      for (unsigned i = 0; i < nargs; i++)
         free(params[i]);
      if (m->error)
         return 0;
      struct air_func *fw = &m->funcs.data[AIR_VALUE_INDEX(fn)];
      fw->deref_bytes = ptr_deref;
      fw->deref_list = list;
   }

   air_value ops[17];
   ops[0] = fn;
   for (unsigned i = 0; i < nargs; i++)
      ops[i + 1] = args[i];
   struct air_inst in = {
      .op = AIR_I_CALL, .fmf = fmf, .align = list, .type = ft->elem,
      .type2 = m->funcs.data[AIR_VALUE_INDEX(fn)].fntype,
   };
   return inst_add(m, in, nargs + 1, ops);
}

static bool
block_ok(struct air_module *m, air_block b)
{
   if (!b || b > m->bbs.count) {
      air_fail(m, "invalid block handle");
      return false;
   }
   return true;
}

void
air_br(struct air_module *m, air_block target)
{
   if (m->error || !block_ok(m, target))
      return;
   struct air_inst in = { .op = AIR_I_BR, .align = target };
   inst_add(m, in, 0, NULL);
}

void
air_condbr(struct air_module *m, air_value cond, air_block t, air_block f)
{
   if (m->error || !block_ok(m, t) || !block_ok(m, f) || !value_ok(m, cond))
      return;
   if (air_value_type(m, cond) != air_t_int(m, 1)) {
      air_fail(m, "branch condition is not i1");
      return;
   }
   /* targets in type2 (true) and align (false) */
   struct air_inst in = { .op = AIR_I_CONDBR, .type2 = t, .align = f };
   inst_add(m, in, 1, &cond);
}

void
air_ret_void(struct air_module *m)
{
   struct air_inst in = { .op = AIR_I_RET };
   inst_add(m, in, 0, NULL);
}

void
air_ret_val(struct air_module *m, air_value val)
{
   if (m->error || !value_ok(m, val))
      return;
   struct air_inst in = { .op = AIR_I_RET };
   inst_add(m, in, 1, &val);
}

/* ------------------------------------------------------------------------
 * Entry function (compute / vertex / fragment)
 * ------------------------------------------------------------------------ */

air_value
air_entry_create(struct air_module *m, const char *name, air_type ret_type,
                 unsigned nargs, const struct air_arg_desc *descs,
                 air_value *args, air_block *entry)
{
   if (m->error)
      return 0;
   if (m->kernel) {
      air_fail(m, "one entry per module");
      return 0;
   }
   if (nargs > AIR_MAX_ENTRY_ARGS) {
      air_fail(m, "too many entry arguments");
      return 0;
   }
   air_type *ptypes = nargs ? calloc(nargs, sizeof(*ptypes)) : NULL;
   char **pattrs = nargs ? calloc(nargs, sizeof(*pattrs)) : NULL;
   if (nargs && (!ptypes || !pattrs)) {
      free(ptypes);
      free(pattrs);
      air_oom(m);
      return 0;
   }
   for (unsigned i = 0; i < nargs; i++) {
      ptypes[i] = descs[i].type;
      if (!tinfo(m, ptypes[i])) {
         air_fail(m, "entry argument %u has no type", i);
         for (unsigned j = 0; j < i; j++)
            free(pattrs[j]);
         free(ptypes);
         free(pattrs);
         return 0;
      }
      const char *raw_attr =
         (descs[i].kind == AIR_ARG_ROOT || descs[i].kind == AIR_ARG_PER_DRAW)
            ? "noundef align 8 dereferenceable(8) \"air-buffer-no-alias\""
         : descs[i].kind == AIR_ARG_SAMPLERS
            ? "noundef align 8 dereferenceable(32768) \"air-buffer-no-alias\""
         : descs[i].kind == AIR_ARG_THREADGROUP
            ? "noundef \"air-buffer-no-alias\""
         : (descs[i].kind == AIR_ARG_FRAG_INPUT ||
            descs[i].kind == AIR_ARG_FRAG_POS)
            ? ""
            : "noundef";
      if (*raw_attr) {
         pattrs[i] = air_strdup(m, raw_attr);
         char *c = pattrs[i] ? attr_canon(m, pattrs[i], NULL) : NULL;
         free(pattrs[i]);
         pattrs[i] = c;
      }
   }
   air_type fnt = air_t_fn(m, ret_type ? ret_type : air_t_void(m), nargs, ptypes);
   free(ptypes);
   struct air_func fn = {
      .name = air_strdup(m, name),
      .fntype = fnt,
      .ptrtype = fnt ? air_t_ptr(m, fnt, 0) : 0,
      .nparams = nargs,
      .param_attrs = calloc(nargs ? nargs : 1, sizeof(char *)),
   };
   if (!fn.param_attrs)
      air_oom(m);
   for (unsigned i = 0; i < nargs && fn.param_attrs; i++)
      fn.param_attrs[i] = pattrs[i];
   if (!fn.param_attrs) {
      for (unsigned i = 0; i < nargs; i++)
         free(pattrs[i]);
   }
   free(pattrs);
   uint32_t idx = m->error ? UINT32_MAX : ARR_PUSH(m, m->funcs, fn);
   if (idx == UINT32_MAX) {
      free(fn.name);
      for (unsigned i = 0; fn.param_attrs && i < nargs; i++)
         free(fn.param_attrs[i]);
      free(fn.param_attrs);
      return 0;
   }
   m->kernel = idx + 1;

   for (unsigned i = 0; i < nargs; i++) {
      struct air_kernel_arg a = {
         .desc = descs[i],
         .air_name = air_strdup(m, descs[i].air_name),
         .type_name = air_strdup(m, descs[i].type_name),
         .arg_name = air_strdup(m, descs[i].arg_name),
         .interp1 = air_strdup(m, descs[i].interp1),
         .interp2 = air_strdup(m, descs[i].interp2),
      };
      a.desc.air_name = a.air_name;
      a.desc.type_name = a.type_name;
      a.desc.arg_name = a.arg_name;
      a.desc.interp1 = a.interp1;
      a.desc.interp2 = a.interp2;
      uint32_t ai = ARR_PUSH(m, m->args, a);
      if (ai == UINT32_MAX) {
         free(a.air_name);
         free(a.type_name);
         free(a.arg_name);
         free(a.interp1);
         free(a.interp2);
         return 0;
      }
      args[i] = ((uint32_t)AIR_VK_ARG << 29) | ai;
   }

   air_block b = air_block_new(m);
   air_block_begin(m, b);
   if (entry)
      *entry = b;
   return m->error ? 0 : (((uint32_t)AIR_VK_FUNC << 29) | idx);
}

air_value
air_kernel_create(struct air_module *m, const char *name, unsigned nargs,
                  const struct air_arg_desc *descs, air_value *args,
                  air_block *entry)
{
   return air_entry_create(m, name, air_t_void(m), nargs, descs, args, entry);
}

void
air_kernel_note_fp(struct air_module *m, enum air_fp_strictness s)
{
   if (s > m->fp)
      m->fp = s;
}

/* ------------------------------------------------------------------------
 * Metadata
 * ------------------------------------------------------------------------ */

struct md_key {
   uint8_t kind;
   const char *str;
   air_value value;
   uint32_t nops;
   const air_md *ops;
};

static uint64_t
md_hash_key(const struct md_key *k)
{
   uint64_t h = hash_mix(0xdef0, k->kind);
   if (k->str)
      h = hash_str(h, k->str);
   h = hash_mix(h, k->value);
   for (uint32_t i = 0; i < k->nops; i++)
      h = hash_mix(h, k->ops[i]);
   return h;
}

static uint64_t
md_rehash(const struct air_module *m, uint32_t idx)
{
   const struct air_md_info *d = &m->mds.data[idx];
   struct md_key k = { d->kind, d->str, d->value, d->nops,
                       m->md_ops.data + d->first };
   return md_hash_key(&k);
}

static bool
md_eq(const struct air_module *m, uint32_t idx, const void *key)
{
   const struct md_key *k = key;
   const struct air_md_info *d = &m->mds.data[idx];
   if (d->kind != k->kind || d->value != k->value || d->nops != k->nops)
      return false;
   if ((d->str == NULL) != (k->str == NULL) ||
       (d->str && strcmp(d->str, k->str)))
      return false;
   return !d->nops ||
          !memcmp(m->md_ops.data + d->first, k->ops, d->nops * sizeof(air_md));
}

static air_md
md_intern(struct air_module *m, const struct md_key *k)
{
   if (m->error)
      return 0;
   uint64_t h = md_hash_key(k);
   uint32_t found = hset_find(m, &m->md_set, h, md_eq, k);
   if (found != UINT32_MAX)
      return found + 1;
   struct air_md_info d = {
      .kind = k->kind, .value = k->value, .first = m->md_ops.count,
      .nops = k->nops,
   };
   if (k->str && !(d.str = air_strdup(m, k->str)))
      return 0;
   for (uint32_t i = 0; i < k->nops; i++) {
      if (k->ops[i] > m->mds.count) {
         air_fail(m, "metadata operand out of range");
         free(d.str);
         return 0;
      }
      if (ARR_PUSH(m, m->md_ops, k->ops[i]) == UINT32_MAX) {
         free(d.str);
         return 0;
      }
   }
   uint32_t idx = ARR_PUSH(m, m->mds, d);
   if (idx == UINT32_MAX) {
      free(d.str);
      return 0;
   }
   if (!hset_add(m, &m->md_set, h, idx, md_rehash))
      return 0;
   return idx + 1;
}

air_md
air_md_string(struct air_module *m, const char *s)
{
   struct md_key k = { .kind = AIR_MD_STRING, .str = s };
   return md_intern(m, &k);
}

air_md
air_md_value(struct air_module *m, air_value v)
{
   if (m->error || !value_ok(m, v))
      return 0;
   enum air_value_kind kind = AIR_VALUE_KIND(v);
   if (kind != AIR_VK_CONST && kind != AIR_VK_FUNC && kind != AIR_VK_GVAR) {
      air_fail(m, "module metadata may only reference module values");
      return 0;
   }
   struct md_key k = { .kind = AIR_MD_VALUE, .value = v };
   return md_intern(m, &k);
}

air_md
air_md_i32(struct air_module *m, int32_t v)
{
   return air_md_value(m, air_c_int(m, air_t_int(m, 32), (uint32_t)v));
}

air_md
air_md_node(struct air_module *m, unsigned n, const air_md *ops)
{
   struct md_key k = { .kind = AIR_MD_NODE, .nops = n, .ops = ops };
   return md_intern(m, &k);
}

void
air_md_named(struct air_module *m, const char *name, unsigned n,
             const air_md *nodes)
{
   if (m->error)
      return;
   struct air_named_md nm = { air_strdup(m, name), m->md_ops.count, n };
   if (!nm.name)
      return;
   for (unsigned i = 0; i < n; i++) {
      if (!nodes[i] || nodes[i] > m->mds.count ||
          m->mds.data[nodes[i] - 1].kind != AIR_MD_NODE) {
         air_fail(m, "named metadata operand is not a node");
         free(nm.name);
         return;
      }
      if (ARR_PUSH(m, m->md_ops, nodes[i]) == UINT32_MAX) {
         free(nm.name);
         return;
      }
   }
   if (ARR_PUSH(m, m->named, nm) == UINT32_MAX)
      free(nm.name);
}

void
air_module_add_entry_metadata(struct air_module *m,
                              enum kk_air_shader_stage stage,
                              unsigned nouts,
                              const struct air_out_desc *outs,
                              bool early_frag_tests)
{
   if (m->error)
      return;
   if (!m->kernel) {
      air_fail(m, "entry metadata without an entry function");
      return;
   }
   air_type i32 = air_t_int(m, 32);
   air_type sdk_t = air_t_array(m, 2, i32);
   uint64_t sdk[2] = { KK_MTLB_OS_MAJOR, KK_MTLB_OS_MINOR };
   air_md sdkv = air_md_value(m, air_c_data(m, sdk_t, 2, sdk));

   /* llvm.module.flags, as Apple's front end writes them */
   static const struct {
      int32_t behaviour;
      const char *key;
      int32_t val;
   } flags[] = {
      { 1, "wchar_size", 4 },
      { 7, "frame-pointer", 2 },
      { 7, "air.max_device_buffers", 31 },
      { 7, "air.max_constant_buffers", 31 },
      { 7, "air.max_threadgroup_buffers", 31 },
      { 7, "air.max_textures", 128 },
      { 7, "air.max_read_write_textures", 8 },
      { 7, "air.max_samplers", 16 },
   };
   air_md mf[9];
   mf[0] = air_md_node(m, 3, (air_md[]){ air_md_i32(m, 2),
                                         air_md_string(m, "SDK Version"), sdkv });
   for (unsigned i = 0; i < 8; i++) {
      mf[i + 1] = air_md_node(m, 3, (air_md[]){ air_md_i32(m, flags[i].behaviour),
                                                air_md_string(m, flags[i].key),
                                                air_md_i32(m, flags[i].val) });
   }

   /* Entry metadata: !{fn, !{outs...}, !{args...}} */
   unsigned nargs = m->args.count;
   air_md *argn = nargs ? calloc(nargs, sizeof(*argn)) : NULL;
   if (nargs && !argn) {
      air_oom(m);
      return;
   }
   for (unsigned i = 0; i < nargs; i++) {
      const struct air_kernel_arg *a = &m->args.data[i];
      if (a->desc.kind == AIR_ARG_ROOT || a->desc.kind == AIR_ARG_PER_DRAW) {
         const bool per_draw = a->desc.kind == AIR_ARG_PER_DRAW;
         air_md sti = air_md_node(m, 5, (air_md[]){
            air_md_i32(m, 0), air_md_i32(m, 8), air_md_i32(m, 1),
            air_md_string(m, "ulong"), air_md_string(m, "contents") });
         air_md ops[] = {
            air_md_i32(m, (int32_t)i), air_md_string(m, "air.buffer"),
            air_md_string(m, "air.buffer_size"), air_md_i32(m, 8),
            air_md_string(m, "air.location_index"), air_md_i32(m, per_draw ? 2 : 0),
            air_md_i32(m, 1), air_md_string(m, "air.read"),
            air_md_string(m, "air.address_space"), air_md_i32(m, 2),
            air_md_string(m, "air.struct_type_info"), sti,
            air_md_string(m, "air.arg_type_size"), air_md_i32(m, 8),
            air_md_string(m, "air.arg_type_align_size"), air_md_i32(m, 8),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, "Buffer"),
            air_md_string(m, "air.arg_name"), air_md_string(m, per_draw ? "per_draw" : "buf0"),
         };
         argn[i] = air_md_node(m, sizeof(ops) / sizeof(ops[0]), ops);
      } else if (a->desc.kind == AIR_ARG_THREADGROUP) {
         air_md ops[] = {
            air_md_i32(m, (int32_t)i), air_md_string(m, "air.buffer"),
            air_md_string(m, "air.location_index"), air_md_i32(m, 0),
            air_md_i32(m, 1), air_md_string(m, "air.read_write"),
            air_md_string(m, "air.address_space"), air_md_i32(m, 3),
            air_md_string(m, "air.arg_type_size"), air_md_i32(m, 4),
            air_md_string(m, "air.arg_type_align_size"), air_md_i32(m, 4),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, "uint"),
            air_md_string(m, "air.arg_name"), air_md_string(m, "kk_wa19_tg"),
         };
         argn[i] = air_md_node(m, sizeof(ops) / sizeof(ops[0]), ops);
      } else if (a->desc.kind == AIR_ARG_SAMPLERS) {
         air_md smp = air_md_node(m, 9, (air_md[]){
            air_md_i32(m, 0), air_md_string(m, "air.sampler"),
            air_md_string(m, "air.location_index"), air_md_i32(m, 0),
            air_md_i32(m, 1), air_md_string(m, "air.arg_type_name"),
            air_md_string(m, "sampler"), air_md_string(m, "air.arg_name"),
            air_md_string(m, "handles") });
         air_md sti = air_md_node(m, 7, (air_md[]){
            air_md_i32(m, 0), air_md_i32(m, 8), air_md_i32(m, 4096),
            air_md_string(m, "sampler"), air_md_string(m, "handles"),
            air_md_string(m, "air.indirect_argument"), smp });
         air_md ops[] = {
            air_md_i32(m, (int32_t)i), air_md_string(m, "air.indirect_buffer"),
            air_md_string(m, "air.buffer_size"), air_md_i32(m, 32768),
            air_md_string(m, "air.location_index"), air_md_i32(m, 1),
            air_md_i32(m, 1), air_md_string(m, "air.read"),
            air_md_string(m, "air.address_space"), air_md_i32(m, 2),
            air_md_string(m, "air.struct_type_info"), sti,
            air_md_string(m, "air.arg_type_size"), air_md_i32(m, 32768),
            air_md_string(m, "air.arg_type_align_size"), air_md_i32(m, 8),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, "SamplerTable"),
            air_md_string(m, "air.arg_name"), air_md_string(m, "sampler_table"),
         };
         argn[i] = air_md_node(m, sizeof(ops) / sizeof(ops[0]), ops);
      } else if (a->desc.kind == AIR_ARG_FRAG_POS) {
         air_md ops[] = {
            air_md_i32(m, (int32_t)i), air_md_string(m, "air.position"),
            air_md_string(m, "air.center"), air_md_string(m, "air.no_perspective"),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, a->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, a->arg_name),
         };
         argn[i] = air_md_node(m, 8, ops);
      } else if (a->desc.kind == AIR_ARG_FRAG_INPUT) {
         air_md ops[9];
         unsigned no = 0;
         ops[no++] = air_md_i32(m, (int32_t)i);
         ops[no++] = air_md_string(m, "air.fragment_input");
         ops[no++] = air_md_string(m, a->air_name);
         if (a->interp1 && *a->interp1)
            ops[no++] = air_md_string(m, a->interp1);
         if (a->interp2 && *a->interp2)
            ops[no++] = air_md_string(m, a->interp2);
         ops[no++] = air_md_string(m, "air.arg_type_name");
         ops[no++] = air_md_string(m, a->type_name);
         ops[no++] = air_md_string(m, "air.arg_name");
         ops[no++] = air_md_string(m, a->arg_name);
         argn[i] = air_md_node(m, no, ops);
      } else if (a->desc.kind == AIR_ARG_RENDER_TARGET) {
         air_md ops[] = {
            air_md_i32(m, (int32_t)i), air_md_string(m, "air.render_target"),
            air_md_i32(m, (int32_t)a->desc.index),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, a->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, a->arg_name),
         };
         argn[i] = air_md_node(m, 7, ops);
      } else {
         air_md ops[8];
         unsigned no = 0;
         ops[no++] = air_md_i32(m, (int32_t)i);
         ops[no++] = air_md_string(m, a->air_name);
         if (a->interp1 && *a->interp1)
            ops[no++] = air_md_string(m, a->interp1);
         if (a->interp2 && *a->interp2)
            ops[no++] = air_md_string(m, a->interp2);
         ops[no++] = air_md_string(m, "air.arg_type_name");
         ops[no++] = air_md_string(m, a->type_name);
         ops[no++] = air_md_string(m, "air.arg_name");
         ops[no++] = air_md_string(m, a->arg_name);
         argn[i] = air_md_node(m, no, ops);
      }
   }

   air_md *outn = nouts ? calloc(nouts, sizeof(*outn)) : NULL;
   if (nouts && !outn) {
      free(argn);
      air_oom(m);
      return;
   }
   for (unsigned i = 0; i < nouts; i++) {
      const struct air_out_desc *o = &outs[i];
      if (o->kind == AIR_OUT_VERTEX_OUTPUT) {
         air_md ops[] = {
            air_md_string(m, "air.vertex_output"), air_md_string(m, o->air_name),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, o->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, o->arg_name),
         };
         outn[i] = air_md_node(m, 6, ops);
      } else if (o->kind == AIR_OUT_RENDER_TARGET) {
         air_md ops[] = {
            air_md_string(m, "air.render_target"),
            air_md_i32(m, (int32_t)o->index), air_md_i32(m, 0),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, o->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, o->arg_name),
         };
         outn[i] = air_md_node(m, 7, ops);
      } else if (o->kind == AIR_OUT_DEPTH) {
         air_md ops[] = {
            air_md_string(m, "air.depth"),
            air_md_string(m, "air.depth_qualifier"),
            air_md_string(m, o->air_name),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, o->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, o->arg_name),
         };
         outn[i] = air_md_node(m, 7, ops);
      } else if (o->kind == AIR_OUT_CLIP_DISTANCE) {
         air_md ops[] = {
            air_md_string(m, "air.clip_distance"),
            air_md_string(m, "air.clip_distance_array_size"),
            air_md_i32(m, (int32_t)o->index),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, o->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, o->arg_name),
         };
         outn[i] = air_md_node(m, 7, ops);
      } else {
         air_md ops[] = {
            air_md_string(m, o->air_name),
            air_md_string(m, "air.arg_type_name"), air_md_string(m, o->type_name),
            air_md_string(m, "air.arg_name"), air_md_string(m, o->arg_name),
         };
         outn[i] = air_md_node(m, 5, ops);
      }
   }

   air_md kfn = air_md_value(m, ((uint32_t)AIR_VK_FUNC << 29) | (m->kernel - 1));
   air_md out_md = air_md_node(m, nouts, outn);
   air_md arg_md = air_md_node(m, nargs, argn);
   free(outn);
   free(argn);

   air_md knode;
   if (stage == KK_AIR_STAGE_FRAGMENT && early_frag_tests) {
      knode = air_md_node(m, 4, (air_md[]){
         kfn, out_md, arg_md, air_md_string(m, "early_fragment_tests") });
   } else {
      knode = air_md_node(m, 3, (air_md[]){ kfn, out_md, arg_md });
   }

   air_md opts[3] = {
      air_md_node(m, 1, (air_md[]){ air_md_string(m, "air.compile.denorms_disable") }),
      air_md_node(m, 1, (air_md[]){ air_md_string(m, "air.compile.fast_math_enable") }),
      air_md_node(m, 1, (air_md[]){ air_md_string(m, "air.compile.framebuffer_fetch_enable") }),
   };
   air_md ident = air_md_node(m, 1, (air_md[]){ air_md_string(m, KK_AIR_PRODUCER_IDENT) });
   air_md ver = air_md_node(m, 3, (air_md[]){ air_md_i32(m, KK_AIR_MAJOR_VERSION),
                                              air_md_i32(m, KK_AIR_MINOR_VERSION),
                                              air_md_i32(m, 0) });
   air_md lang = air_md_node(m, 4, (air_md[]){ air_md_string(m, "Metal"),
                                               air_md_i32(m, KK_MSL_MAJOR_VERSION),
                                               air_md_i32(m, KK_MSL_MINOR_VERSION),
                                               air_md_i32(m, 0) });
   air_md src = air_md_node(m, 1, (air_md[]){ air_md_string(m, "kosmickrisp.air") });

   const char *stage_md = stage == KK_AIR_STAGE_VERTEX   ? "air.vertex"
                        : stage == KK_AIR_STAGE_FRAGMENT ? "air.fragment"
                                                         : "air.kernel";
   air_md_named(m, "llvm.module.flags", 9, mf);
   air_md_named(m, stage_md, 1, &knode);
   air_md_named(m, "air.compile_options", 3, opts);
   air_md_named(m, "llvm.ident", 1, &ident);
   air_md_named(m, "air.version", 1, &ver);
   air_md_named(m, "air.language_version", 1, &lang);
   air_md_named(m, "air.source_file_name", 1, &src);
}

void
air_module_add_kernel_metadata(struct air_module *m)
{
   air_module_add_entry_metadata(m, KK_AIR_STAGE_COMPUTE, 0, NULL, false);
}

/* ------------------------------------------------------------------------
 * Writer
 * ------------------------------------------------------------------------ */

struct air_writer {
   struct air_module *m;
   struct kk_air_bitstream *bs;
   uint32_t first_const, first_arg, first_inst;
   AIR_ARR(uint64_t) rec;
};

static void
rec_reset(struct air_writer *w)
{
   w->rec.count = 0;
}

static void
rec_push(struct air_writer *w, uint64_t v)
{
   ARR_PUSH(w->m, w->rec, v);
}

static void
rec_emit(struct air_writer *w, uint32_t code)
{
   if (!w->m->error)
      kk_air_bs_emit_record(w->bs, code, w->rec.data, w->rec.count);
   rec_reset(w);
}

static void
rec_push_str(struct air_writer *w, const char *s)
{
   for (; *s; s++)
      rec_push(w, (uint8_t)*s);
}

static uint32_t
tid(const struct air_module *m, air_type t)
{
   return m->types.data[t - 1].id;
}

/* Absolute value id. Instructions must already be numbered. */
static uint32_t
vid(const struct air_writer *w, air_value v)
{
   const struct air_module *m = w->m;
   uint32_t i = AIR_VALUE_INDEX(v);
   switch (AIR_VALUE_KIND(v)) {
   case AIR_VK_GVAR:
      return i;
   case AIR_VK_FUNC:
      return m->gvars.count + i;
   case AIR_VK_CONST:
      return w->first_const + i;
   case AIR_VK_ARG:
      return w->first_arg + i;
   case AIR_VK_INST:
      return m->insts.data[i].id;
   default:
      return UINT32_MAX;
   }
}

static void
write_types(struct air_writer *w)
{
   struct air_module *m = w->m;
   kk_air_bs_enter_block(w->bs, KK_LLVM_TYPE_BLOCK_ID_NEW, 4);
   rec_push(w, m->types.count);
   rec_emit(w, KK_LLVM_TYPE_CODE_NUMENTRY);
   for (uint32_t i = 0; i < m->types.count; i++) {
      const struct air_type_info *t = &m->types.data[i];
      switch (t->code) {
      case KK_LLVM_TYPE_CODE_INTEGER:
         rec_push(w, t->a);
         break;
      case KK_LLVM_TYPE_CODE_POINTER:
         rec_push(w, tid(m, t->elem));
         rec_push(w, t->a);
         break;
      case KK_LLVM_TYPE_CODE_VECTOR:
         rec_push(w, t->a);
         rec_push(w, tid(m, t->elem));
         break;
      case KK_LLVM_TYPE_CODE_ARRAY:
         rec_push(w, t->n);
         rec_push(w, tid(m, t->elem));
         break;
      case KK_LLVM_TYPE_CODE_STRUCT_NAMED:
         rec_push_str(w, t->name);
         rec_emit(w, KK_LLVM_TYPE_CODE_STRUCT_NAME);
         rec_push(w, 0); /* not packed */
         for (uint32_t j = 0; j < t->nops; j++)
            rec_push(w, tid(m, m->type_ops.data[t->first + j]));
         break;
      case KK_LLVM_TYPE_CODE_OPAQUE:
         rec_push_str(w, t->name);
         rec_emit(w, KK_LLVM_TYPE_CODE_STRUCT_NAME);
         rec_push(w, 0);
         break;
      case KK_LLVM_TYPE_CODE_STRUCT_ANON:
         rec_push(w, t->a); /* 0 = unpacked, 1 = packed */
         for (uint32_t j = 0; j < t->nops; j++)
            rec_push(w, tid(m, m->type_ops.data[t->first + j]));
         break;
      case KK_LLVM_TYPE_CODE_FUNCTION:
         rec_push(w, 0); /* not vararg */
         rec_push(w, tid(m, t->elem));
         for (uint32_t j = 0; j < t->nops; j++)
            rec_push(w, tid(m, m->type_ops.data[t->first + j]));
         break;
      default:
         break;
      }
      rec_emit(w, t->code);
   }
   kk_air_bs_exit_block(w->bs);
}

/* Kernel function attributes: Apple's group #0, with the fp strings from
 * the most conservative mode and min-legal-vector-width from the widest
 * vector argument or value. */
static char *
kernel_fn_attrs(struct air_writer *w)
{
   struct air_module *m = w->m;
   unsigned width = 0;
   for (uint32_t i = 0; i < m->args.count; i++) {
      air_type t = m->args.data[i].desc.type;
      if (air_t_is_vector(m, t)) {
         unsigned b = air_t_vec_len(m, t) * air_t_scalar_bits(m, t);
         if (b > width)
            width = b;
      }
   }
   for (uint32_t i = 0; i < m->insts.count; i++) {
      air_type t = m->insts.data[i].type;
      if (air_t_is_vector(m, t)) {
         unsigned b = air_t_vec_len(m, t) * air_t_scalar_bits(m, t);
         if (b > width)
            width = b;
      }
   }
   const char *inf_nan = m->fp == AIR_FP_FAST ? "true" : "false";
   const char *sz = m->fp == AIR_FP_SAFE ? "false" : "true";
   char buf[640];
   snprintf(buf, sizeof(buf),
            "convergent mustprogress noinline nounwind "
            "\"approx-func-fp-math\"=\"true\" \"frame-pointer\"=\"all\" "
            "\"min-legal-vector-width\"=\"%u\" \"no-builtins\" "
            "\"no-infs-fp-math\"=\"%s\" \"no-nans-fp-math\"=\"%s\" "
            "\"no-signed-zeros-fp-math\"=\"%s\" \"no-trapping-math\"=\"true\" "
            "\"stack-protector-buffer-size\"=\"8\" \"unsafe-fp-math\"=\"%s\"",
            width, inf_nan, inf_nan, sz, sz);
   return attr_canon(m, buf, NULL);
}

static void
write_attrs(struct air_writer *w)
{
   struct air_module *m = w->m;
   if (!m->groups.count)
      return;
   kk_air_bs_enter_block(w->bs, KK_LLVM_PARAMATTR_GROUP_BLOCK_ID, 3);
   for (uint32_t g = 0; g < m->groups.count; g++) {
      struct attr_tok toks[40];
      unsigned n = attr_parse(m, m->groups.data[g].text, toks, 40);
      rec_push(w, g + 1);
      rec_push(w, m->groups.data[g].index);
      for (unsigned i = 0; i < n; i++) {
         rec_push(w, toks[i].kind);
         switch (toks[i].kind) {
         case 0:
            rec_push(w, toks[i].id);
            break;
         case 1:
            rec_push(w, toks[i].id);
            rec_push(w, toks[i].val);
            break;
         case 3:
            rec_push_str(w, toks[i].key);
            rec_push(w, 0);
            break;
         default:
            rec_push_str(w, toks[i].key);
            rec_push(w, 0);
            rec_push_str(w, toks[i].value);
            rec_push(w, 0);
            break;
         }
      }
      rec_emit(w, KK_LLVM_PARAMATTR_GRP_CODE_ENTRY);
   }
   kk_air_bs_exit_block(w->bs);

   kk_air_bs_enter_block(w->bs, KK_LLVM_PARAMATTR_BLOCK_ID, 3);
   for (uint32_t l = 0; l < m->lists.count; l++) {
      for (uint32_t i = 0; i < m->lists.data[l].nops; i++)
         rec_push(w, m->list_ops.data[m->lists.data[l].first + i]);
      rec_emit(w, KK_LLVM_PARAMATTR_CODE_ENTRY);
   }
   kk_air_bs_exit_block(w->bs);
}

/* LLVM's signed VBR operand. INT64_MIN has no positive magnitude: LLVM
 * writes it as 1 ("-0"), which its reader decodes as 1 << 63. */
static uint64_t
sign_rot(int64_t v)
{
   if (v == INT64_MIN)
      return 1;
   return v >= 0 ? ((uint64_t)v << 1) : ((((uint64_t)0 - (uint64_t)v) << 1) | 1);
}

static void
write_constants(struct air_writer *w)
{
   struct air_module *m = w->m;
   if (!m->consts.count)
      return;
   kk_air_bs_enter_block(w->bs, KK_LLVM_CONSTANTS_BLOCK_ID, 4);
   air_type cur = 0;
   for (uint32_t i = 0; i < m->consts.count; i++) {
      const struct air_const *c = &m->consts.data[i];
      if (c->type != cur) {
         rec_push(w, tid(m, c->type));
         rec_emit(w, KK_LLVM_CST_CODE_SETTYPE);
         cur = c->type;
      }
      switch (c->code) {
      case AIR_CC_INT: {
         unsigned bits = air_t_int_bits(m, c->type);
         int64_t sv = bits >= 64 ? (int64_t)c->bits
                                 : (int64_t)(c->bits << (64 - bits)) >> (64 - bits);
         rec_push(w, sign_rot(sv));
         rec_emit(w, KK_LLVM_CST_CODE_INTEGER);
         break;
      }
      case AIR_CC_FP:
         rec_push(w, c->bits);
         rec_emit(w, KK_LLVM_CST_CODE_FLOAT);
         break;
      case AIR_CC_UNDEF:
         rec_emit(w, KK_LLVM_CST_CODE_UNDEF);
         break;
      case AIR_CC_NULL:
         rec_emit(w, KK_LLVM_CST_CODE_NULL);
         break;
      case AIR_CC_AGG:
         for (uint32_t j = 0; j < c->nops; j++)
            rec_push(w, vid(w, m->value_ops.data[c->first + j]));
         rec_emit(w, KK_LLVM_CST_CODE_AGGREGATE);
         break;
      case AIR_CC_DATA:
         for (uint32_t j = 0; j < c->nops; j++)
            rec_push(w, m->data_ops.data[c->first + j]);
         rec_emit(w, KK_LLVM_CST_CODE_DATA);
         break;
      }
   }
   kk_air_bs_exit_block(w->bs);
}

static void
write_metadata(struct air_writer *w)
{
   struct air_module *m = w->m;
   if (!m->mds.count && !m->named.count)
      return;
   kk_air_bs_enter_block(w->bs, KK_LLVM_METADATA_BLOCK_ID, 4);
   for (uint32_t i = 0; i < m->mds.count; i++) {
      const struct air_md_info *d = &m->mds.data[i];
      switch (d->kind) {
      case AIR_MD_STRING:
         rec_push_str(w, d->str);
         rec_emit(w, KK_LLVM_MD_STRING_OLD);
         break;
      case AIR_MD_VALUE:
         rec_push(w, tid(m, air_value_type(m, d->value)));
         rec_push(w, vid(w, d->value));
         rec_emit(w, KK_LLVM_MD_VALUE);
         break;
      case AIR_MD_NODE:
         for (uint32_t j = 0; j < d->nops; j++)
            rec_push(w, m->md_ops.data[d->first + j]); /* md id + 1, 0 = null */
         rec_emit(w, KK_LLVM_MD_NODE);
         break;
      }
   }
   for (uint32_t i = 0; i < m->named.count; i++) {
      const struct air_named_md *nm = &m->named.data[i];
      rec_push_str(w, nm->name);
      rec_emit(w, KK_LLVM_MD_NAME);
      for (uint32_t j = 0; j < nm->nops; j++)
         rec_push(w, m->md_ops.data[nm->first + j] - 1);
      rec_emit(w, KK_LLVM_MD_NAMED_NODE);
   }
   kk_air_bs_exit_block(w->bs);
}

static uint32_t
bb_id(const struct air_module *m, air_block b)
{
   return m->bbs.data[b - 1].layout;
}

/* Relative operand: current instruction number minus the operand's id.
 * Forward references are only valid in phis (written separately). */
static bool
push_rel(struct air_writer *w, uint32_t cur, air_value v)
{
   uint32_t id = vid(w, v);
   if (id >= cur) {
      air_fail(w->m, "forward reference outside a phi");
      return false;
   }
   rec_push(w, cur - id);
   return true;
}

/* Checks everything write_function relies on and numbers the instructions,
 * before air_module_write puts any byte in the stream: on failure the
 * caller's bitstream is left untouched. */
static bool
prepare_function(struct air_writer *w)
{
   struct air_module *m = w->m;
   /* every block placed, every placed block terminated */
   for (uint32_t b = 1; b <= m->bbs.count; b++) {
      if (!m->bbs.data[b - 1].placed) {
         air_fail(m, "block %u never placed", b);
         return false;
      }
      if (!air_block_terminated(m, b)) {
         air_fail(m, "block %u has no terminator", b);
         return false;
      }
   }
   /* number the instructions with results, in layout order */
   uint32_t next = w->first_inst;
   for (uint32_t l = 0; l < m->layout.count; l++) {
      const struct air_bb *bb = &m->bbs.data[m->layout.data[l] - 1];
      for (uint32_t i = 0; i < bb->insts.count; i++) {
         struct air_inst *in = &m->insts.data[bb->insts.data[i]];
         in->id = t_is_void(m, in->type) ? UINT32_MAX : next++;
      }
   }
   /* operands: no forward reference outside phis, no void value used;
    * phis: at least one incoming, no void incoming */
   uint32_t cur = w->first_inst;
   for (uint32_t l = 0; l < m->layout.count; l++) {
      const struct air_bb *bb = &m->bbs.data[m->layout.data[l] - 1];
      for (uint32_t i = 0; i < bb->insts.count; i++) {
         const struct air_inst *in = &m->insts.data[bb->insts.data[i]];
         if (in->op == AIR_I_PHI) {
            if (!in->nops) {
               air_fail(m, "phi without incoming values");
               return false;
            }
            for (uint32_t e = in->first; e; e = m->phi_in.data[e - 1].next) {
               if (vid(w, m->phi_in.data[e - 1].v) == UINT32_MAX) {
                  air_fail(m, "phi incoming value has no result");
                  return false;
               }
            }
         } else if (in->op != AIR_I_ALLOCA) {
            for (uint32_t j = 0; j < in->nops; j++) {
               uint32_t id = vid(w, m->value_ops.data[in->first + j]);
               if (id == UINT32_MAX) {
                  air_fail(m, "operand has no result (void value)");
                  return false;
               }
               if (id >= cur) {
                  air_fail(m, "forward reference outside a phi");
                  return false;
               }
            }
         }
         if (in->id != UINT32_MAX)
            cur++;
      }
   }
   return true;
}

static void
write_function(struct air_writer *w)
{
   struct air_module *m = w->m;

   kk_air_bs_enter_block(w->bs, KK_LLVM_FUNCTION_BLOCK_ID, 4);
   rec_push(w, m->layout.count);
   rec_emit(w, KK_LLVM_FUNC_CODE_DECLAREBLOCKS);

   uint32_t cur = w->first_inst;
   for (uint32_t l = 0; l < m->layout.count && !m->error; l++) {
      const struct air_bb *bb = &m->bbs.data[m->layout.data[l] - 1];
      for (uint32_t i = 0; i < bb->insts.count && !m->error; i++) {
         const struct air_inst *in = &m->insts.data[bb->insts.data[i]];
         /* a phi's first is its incoming list head, not a value_ops index */
         const air_value *ops =
            in->op == AIR_I_PHI ? NULL : m->value_ops.data + in->first;
         uint32_t code = 0;
         switch (in->op) {
         case AIR_I_BINOP: {
            static const uint8_t opc[] = {
               [AIR_ADD] = 0, [AIR_SUB] = 1, [AIR_MUL] = 2, [AIR_UDIV] = 3,
               [AIR_SDIV] = 4, [AIR_UREM] = 5, [AIR_SREM] = 6, [AIR_SHL] = 7,
               [AIR_LSHR] = 8, [AIR_ASHR] = 9, [AIR_AND] = 10, [AIR_OR] = 11,
               [AIR_XOR] = 12, [AIR_FADD] = 0, [AIR_FSUB] = 1, [AIR_FMUL] = 2,
               /* LLVM reads float division/remainder from the signed codes */
               [AIR_FDIV] = 4, [AIR_FREM] = 6,
            };
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            rec_push(w, opc[in->sub]);
            if (in->fmf)
               rec_push(w, in->fmf);
            code = KK_LLVM_FUNC_CODE_INST_BINOP;
            break;
         }
         case AIR_I_FNEG:
            push_rel(w, cur, ops[0]);
            rec_push(w, KK_LLVM_UNOP_FNEG);
            if (in->fmf)
               rec_push(w, in->fmf);
            code = KK_LLVM_FUNC_CODE_INST_UNOP;
            break;
         case AIR_I_CAST:
            push_rel(w, cur, ops[0]);
            rec_push(w, tid(m, in->type));
            rec_push(w, in->sub);
            code = KK_LLVM_FUNC_CODE_INST_CAST;
            break;
         case AIR_I_CMP:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            rec_push(w, in->sub);
            if (in->fmf)
               rec_push(w, in->fmf);
            code = KK_LLVM_FUNC_CODE_INST_CMP2;
            break;
         case AIR_I_SELECT:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            push_rel(w, cur, ops[2]);
            if (in->fmf)
               rec_push(w, in->fmf);
            code = KK_LLVM_FUNC_CODE_INST_VSELECT;
            break;
         case AIR_I_EXTRACT:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            code = KK_LLVM_FUNC_CODE_INST_EXTRACTELT;
            break;
         case AIR_I_EXTRACTVAL:
            push_rel(w, cur, ops[0]);
            rec_push(w, in->align);
            code = KK_LLVM_FUNC_CODE_INST_EXTRACTVAL;
            break;
         case AIR_I_INSERTVAL:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            rec_push(w, in->align);
            code = KK_LLVM_FUNC_CODE_INST_INSERTVAL;
            break;
         case AIR_I_INSERT:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            push_rel(w, cur, ops[2]);
            code = KK_LLVM_FUNC_CODE_INST_INSERTELT;
            break;
         case AIR_I_PHI: {
            /* incoming count and values checked in prepare_function */
            rec_push(w, tid(m, in->type));
            /* the list is newest first: write it oldest first */
            uint32_t n = in->nops, k = 0;
            uint32_t *order = malloc(n * sizeof(uint32_t));
            if (!order) {
               air_oom(m);
               break;
            }
            for (uint32_t e = in->first; e; e = m->phi_in.data[e - 1].next)
               order[n - 1 - k++] = e - 1;
            for (uint32_t j = 0; j < n; j++) {
               const struct air_phi_in *pi = &m->phi_in.data[order[j]];
               rec_push(w, sign_rot((int64_t)cur - (int64_t)vid(w, pi->v)));
               rec_push(w, bb_id(m, pi->from));
            }
            free(order);
            if (in->fmf)
               rec_push(w, in->fmf);
            code = KK_LLVM_FUNC_CODE_INST_PHI;
            break;
         }
         case AIR_I_ALLOCA:
            rec_push(w, tid(m, in->type2));
            rec_push(w, tid(m, air_value_type(m, ops[0])));
            rec_push(w, vid(w, ops[0])); /* absolute id */
            rec_push(w, (log2_align(in->align) + 1) | (1u << 6));
            code = KK_LLVM_FUNC_CODE_INST_ALLOCA;
            break;
         case AIR_I_GEP:
            rec_push(w, 0); /* never inbounds */
            rec_push(w, tid(m, in->type2));
            for (uint32_t j = 0; j < in->nops; j++)
               push_rel(w, cur, ops[j]);
            code = KK_LLVM_FUNC_CODE_INST_GEP;
            break;
         case AIR_I_LOAD:
            push_rel(w, cur, ops[0]);
            rec_push(w, tid(m, in->type));
            rec_push(w, log2_align(in->align) + 1);
            rec_push(w, in->vol);
            code = KK_LLVM_FUNC_CODE_INST_LOAD;
            break;
         case AIR_I_STORE:
            push_rel(w, cur, ops[0]);
            push_rel(w, cur, ops[1]);
            rec_push(w, log2_align(in->align) + 1);
            rec_push(w, in->vol);
            code = KK_LLVM_FUNC_CODE_INST_STORE;
            break;
         case AIR_I_CALL:
            rec_push(w, in->align); /* attribute list */
            rec_push(w, (1u << 15) | (in->fmf ? (1u << 17) : 0));
            if (in->fmf)
               rec_push(w, in->fmf);
            rec_push(w, tid(m, in->type2));
            for (uint32_t j = 0; j < in->nops; j++)
               push_rel(w, cur, ops[j]);
            code = KK_LLVM_FUNC_CODE_INST_CALL;
            break;
         case AIR_I_BR:
            rec_push(w, bb_id(m, in->align));
            code = KK_LLVM_FUNC_CODE_INST_BR;
            break;
         case AIR_I_CONDBR:
            rec_push(w, bb_id(m, in->type2));
            rec_push(w, bb_id(m, in->align));
            push_rel(w, cur, ops[0]);
            code = KK_LLVM_FUNC_CODE_INST_BR;
            break;
         case AIR_I_RET:
            if (in->nops == 1)
               push_rel(w, cur, ops[0]);
            code = KK_LLVM_FUNC_CODE_INST_RET;
            break;
         }
         rec_emit(w, code);
         if (in->id != UINT32_MAX)
            cur++;
      }
   }
   kk_air_bs_exit_block(w->bs);
}

bool
air_module_write(struct air_module *m, struct kk_air_bitstream *bs)
{
   if (m->error)
      return false;
   if (!m->kernel) {
      air_fail(m, "no kernel");
      return false;
   }
   struct air_writer w = { .m = m, .bs = bs };

   /* The kernel's attribute list needs the final fp mode, so it is made
    * here, before anything is written. */
   struct air_func *k = &m->funcs.data[m->kernel - 1];
   char *kattrs = kernel_fn_attrs(&w);
   k = &m->funcs.data[m->kernel - 1];
   if (kattrs)
      k->attr_list = attr_list(m, kattrs, k->nparams, k->param_attrs);
   free(kattrs);
   /* types used by the writer itself */
   air_t_label(m);
   if (m->error)
      return false;

   w.first_const = m->gvars.count + m->funcs.count;
   w.first_arg = w.first_const + m->consts.count;
   w.first_inst = w.first_arg + m->args.count;

   /* all validation happens here, before the first byte is written */
   if (!prepare_function(&w))
      return false;

   /* string table: globals then functions (record order = value ids) */
   size_t strtab_len = 0;
   for (uint32_t i = 0; i < m->funcs.count; i++)
      strtab_len += strlen(m->funcs.data[i].name);
   for (uint32_t i = 0; i < m->gvars.count; i++)
      strtab_len += strlen(m->gvars.data[i].name);
   char *strtab = malloc(strtab_len + 1);
   if (!strtab) {
      air_oom(m);
      return false;
   }
   size_t off = 0;

   kk_air_bs_enter_block(bs, KK_LLVM_IDENTIFICATION_BLOCK_ID, 3);
   kk_air_bs_emit_record_str(bs, KK_LLVM_IDENT_CODE_STRING, "Apple metal");
   uint64_t epoch = 0;
   kk_air_bs_emit_record(bs, KK_LLVM_IDENT_CODE_EPOCH, &epoch, 1);
   kk_air_bs_exit_block(bs);

   kk_air_bs_enter_block(bs, KK_LLVM_MODULE_BLOCK_ID, 3);
   uint64_t version = 2;
   kk_air_bs_emit_record(bs, KK_LLVM_MODULE_CODE_VERSION, &version, 1);
   kk_air_bs_emit_record_str(bs, KK_LLVM_MODULE_CODE_TRIPLE, KK_AIR_TARGET_TRIPLE);
   kk_air_bs_emit_record_str(bs, KK_LLVM_MODULE_CODE_DATALAYOUT, KK_AIR_DATALAYOUT);

   write_types(&w);
   write_attrs(&w);

   for (uint32_t i = 0; i < m->gvars.count; i++) {
      const struct air_gvar *g = &m->gvars.data[i];
      size_t len = strlen(g->name);
      memcpy(strtab + off, g->name, len);
      rec_push(&w, off);
      rec_push(&w, len);
      off += len;
      rec_push(&w, tid(m, g->valtype));
      rec_push(&w, ((uint64_t)g->addrspace << 2) | 2 | (g->is_const ? 1 : 0));
      rec_push(&w, g->init ? vid(&w, g->init) + 1 : 0);
      rec_push(&w, g->linkage);
      rec_push(&w, log2_align(g->align) + 1);
      rec_push(&w, 0); /* section */
      rec_emit(&w, KK_LLVM_MODULE_CODE_GLOBALVAR);
   }
   for (uint32_t i = 0; i < m->funcs.count; i++) {
      const struct air_func *f = &m->funcs.data[i];
      size_t len = strlen(f->name);
      memcpy(strtab + off, f->name, len);
      rec_push(&w, off);
      rec_push(&w, len);
      off += len;
      rec_push(&w, tid(m, f->fntype));
      rec_push(&w, 0);              /* calling convention */
      rec_push(&w, f->decl ? 1 : 0); /* isproto */
      rec_push(&w, 0);              /* external linkage */
      rec_push(&w, f->attr_list);
      for (unsigned j = 0; j < 10; j++)
         rec_push(&w, 0); /* alignment, section, visibility, gc, unnamed_addr,
                             prologue, dllstorage, comdat, prefix, personality */
      rec_emit(&w, KK_LLVM_MODULE_CODE_FUNCTION);
   }

   write_constants(&w);
   write_metadata(&w);
   write_function(&w);

   kk_air_bs_exit_block(bs); /* module */

   kk_air_bs_enter_block(bs, KK_LLVM_STRTAB_BLOCK_ID, 3);
   kk_air_bs_emit_blob_record(bs, KK_LLVM_STRTAB_BLOB, strtab, off);
   kk_air_bs_exit_block(bs);

   free(strtab);
   free(w.rec.data);
   return !m->error;
}
