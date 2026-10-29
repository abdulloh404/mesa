/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include <zstd.h>
#ifdef HAVE_LZ4
#include <lz4.h>
#endif

#include "compiler/glsl_types.h"
#include "nir.h"
#include "nir_builder.h"

#include "demo_ptx.h"
#include "ptx.h"
#include "ptx_private.h"

namespace {

struct FatbinEntry {
   uint16_t kind;
   uint32_t sm;
   uint32_t flags;
   std::string payload;
};

static void
put_u16(std::vector<uint8_t> &v, size_t off, uint16_t x)
{
   memcpy(&v[off], &x, 2);
}

static void
put_u32(std::vector<uint8_t> &v, size_t off, uint32_t x)
{
   memcpy(&v[off], &x, 4);
}

static void
put_u64(std::vector<uint8_t> &v, size_t off, uint64_t x)
{
   memcpy(&v[off], &x, 8);
}

static std::vector<uint8_t>
make_fatbin(const std::vector<FatbinEntry> &entries)
{
   std::vector<uint8_t> body;
   for (const FatbinEntry &e : entries) {
      std::string payload = e.payload;
      uint32_t uncompressed = e.payload.size();
      if (e.flags & PTX_FATBIN_FLAG_ZSTD) {
         std::string out(ZSTD_compressBound(payload.size()), '\0');
         size_t n = ZSTD_compress(&out[0], out.size(), payload.data(), payload.size(), 3);
         out.resize(n);
         payload = out;
      }
#ifdef HAVE_LZ4
      if (e.flags & PTX_FATBIN_FLAG_LZ4) {
         std::string out(LZ4_compressBound(payload.size()), '\0');
         int n = LZ4_compress_default(payload.data(), &out[0], payload.size(), out.size());
         out.resize(n);
         payload = out;
      }
#endif
      size_t padded = (payload.size() + 7) & ~(size_t)7;
      std::vector<uint8_t> obj(64 + padded, 0);
      put_u16(obj, 0, e.kind);
      put_u16(obj, 2, 0x0101);
      put_u32(obj, 4, 64);
      put_u64(obj, 8, padded);
      put_u32(obj, 16, payload.size());
      put_u32(obj, 28, e.sm);
      put_u32(obj, 40, e.flags);
      put_u32(obj, 56, uncompressed);
      memcpy(&obj[64], payload.data(), payload.size());
      body.insert(body.end(), obj.begin(), obj.end());
   }
   std::vector<uint8_t> fat(16 + body.size(), 0);
   put_u32(fat, 0, PTX_FATBIN_MAGIC);
   put_u16(fat, 4, 1);
   put_u16(fat, 6, 16);
   put_u64(fat, 8, body.size());
   memcpy(&fat[16], body.data(), body.size());
   return fat;
}

struct Extracted {
   enum ptx_fatbin_status status;
   std::string text;
   uint32_t sm;
};

static Extracted
extract(const void *data, size_t size)
{
   Extracted r;
   char *text = NULL;
   size_t len = 0;
   r.sm = 0;
   r.status = ptx_fatbin_extract(data, size, &text, &len, &r.sm);
   if (text) {
      r.text.assign(text, len);
      free(text);
   }
   return r;
}

} // namespace

TEST(fatbin, raw_text_passthrough)
{
   const char *src = ".version 8.0\n.target sm_80\n";
   Extracted r = extract(src, strlen(src));
   EXPECT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, src);
   EXPECT_EQ(r.sm, 0u);
}

TEST(fatbin, bad_magic_is_not_fatbin)
{
   std::vector<uint8_t> zeros(32, 0);
   Extracted r = extract(zeros.data(), zeros.size());
   EXPECT_EQ(r.status, PTX_FATBIN_NOT_FATBIN);
}

TEST(fatbin, picks_highest_sm_ptx)
{
   std::vector<uint8_t> fat = make_fatbin({
      {2, 80, 0x11, "\x7f" "ELF"},
      {1, 90, 0x11, "A"},
      {1, 120, 0x11, "B"},
   });
   Extracted r = extract(fat.data(), fat.size());
   ASSERT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, "B");
   EXPECT_EQ(r.sm, 120u);
}

TEST(fatbin, zstd_entry_decompresses)
{
   std::string ptx = ".version 9.1\n.target sm_90\n.address_size 64\n";
   std::vector<uint8_t> fat = make_fatbin({{1, 90, 0x8011, ptx}});
   Extracted r = extract(fat.data(), fat.size());
   ASSERT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, ptx);
   EXPECT_EQ(r.sm, 90u);
}

static std::vector<uint8_t>
make_cubin(const std::string &ptx_with_nuls)
{
   std::string shstrtab = std::string("\0.shstrtab\0.nv_debug_ptx_txt\0", 30);
   std::vector<uint8_t> elf(64, 0);
   memcpy(&elf[0], "\x7f" "ELF", 4);
   elf[4] = 2;
   elf[5] = 1;
   size_t shstr_off = elf.size();
   elf.insert(elf.end(), shstrtab.begin(), shstrtab.end());
   size_t ptx_off = elf.size();
   elf.insert(elf.end(), ptx_with_nuls.begin(), ptx_with_nuls.end());
   while (elf.size() % 8)
      elf.push_back(0);
   size_t shoff = elf.size();
   auto add_section = [&](uint32_t name, uint64_t off, uint64_t sz) {
      std::vector<uint8_t> sh(64, 0);
      memcpy(&sh[0], &name, 4);
      memcpy(&sh[0x18], &off, 8);
      memcpy(&sh[0x20], &sz, 8);
      elf.insert(elf.end(), sh.begin(), sh.end());
   };
   add_section(0, 0, 0);
   add_section(1, shstr_off, shstrtab.size());
   add_section(11, ptx_off, ptx_with_nuls.size());
   uint64_t shoff64 = shoff;
   uint16_t shentsize = 64, shnum = 3, shstrndx = 1;
   memcpy(&elf[0x28], &shoff64, 8);
   memcpy(&elf[0x3a], &shentsize, 2);
   memcpy(&elf[0x3c], &shnum, 2);
   memcpy(&elf[0x3e], &shstrndx, 2);
   return elf;
}

TEST(fatbin, raw_cubin_with_debug_ptx_section)
{
   std::string ptx = std::string(".version 8.3\0.target sm_86\0.address_size 64\0\0.visible .entry Enc0()\0{\0ret;\0}\0", 77);
   std::vector<uint8_t> elf = make_cubin(ptx);
   Extracted r = extract(elf.data(), elf.size());
   ASSERT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, ".version 8.3\n.target sm_86\n.address_size 64\n\n.visible .entry Enc0()\n{\nret;\n}");
}

TEST(fatbin, no_ptx_object)
{
   std::vector<uint8_t> fat = make_fatbin({{2, 80, 0x11, "\x7f" "ELF"}});
   Extracted r = extract(fat.data(), fat.size());
   EXPECT_EQ(r.status, PTX_FATBIN_NO_PTX);
}

#ifdef HAVE_LZ4
TEST(fatbin, lz4_entry_decompresses)
{
   std::string ptx = ".version 8.7\n.target sm_89\n.address_size 64\n";
   std::vector<uint8_t> fat = make_fatbin({{1, 89, 0x2041, ptx}});
   Extracted r = extract(fat.data(), fat.size());
   ASSERT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, ptx);
   EXPECT_EQ(r.sm, 89u);
}

TEST(fatbin, lz4_corrupt_entry_rejected)
{
   std::string ptx = ".version 8.7\n.target sm_89\n.address_size 64\n";
   std::vector<uint8_t> fat = make_fatbin({{1, 89, 0x2041, ptx}});
   std::fill(fat.begin() + 16 + 64, fat.end(), 0xff);
   Extracted r = extract(fat.data(), fat.size());
   EXPECT_EQ(r.status, PTX_FATBIN_CORRUPT);
}
#else
TEST(fatbin, lz4_flag_rejected)
{
   std::vector<uint8_t> fat = make_fatbin({{1, 90, 0x2011, "junk"}});
   Extracted r = extract(fat.data(), fat.size());
   EXPECT_EQ(r.status, PTX_FATBIN_UNSUPPORTED_COMPRESSION);
}
#endif

TEST(fatbin, truncated_container)
{
   std::vector<uint8_t> fat = make_fatbin({{1, 90, 0x11, ".version 8.0\n"}});
   fat.resize(40);
   Extracted r = extract(fat.data(), fat.size());
   EXPECT_EQ(r.status, PTX_FATBIN_CORRUPT);
}

namespace {

struct Tok {
   enum ptx_token_type type;
   std::string text;
   unsigned line;
};

static std::vector<Tok>
lex_all(const char *src, bool *ok = NULL, std::string *err_out = NULL)
{
   std::vector<Tok> out;
   struct ptx_lexer lex;
   struct ptx_token tok;
   char err[256] = {0};
   ptx_lexer_init(&lex, src, strlen(src));
   for (;;) {
      if (!ptx_lexer_next(&lex, &tok, err, sizeof(err))) {
         if (ok)
            *ok = false;
         if (err_out)
            *err_out = err;
         return out;
      }
      if (tok.type == PTX_TOK_EOF)
         break;
      out.push_back({tok.type, std::string(tok.start, tok.len), tok.line});
   }
   if (ok)
      *ok = true;
   return out;
}

static struct ptx_token
lex_one(const char *src)
{
   struct ptx_lexer lex;
   struct ptx_token tok;
   char err[256];
   ptx_lexer_init(&lex, src, strlen(src));
   EXPECT_TRUE(ptx_lexer_next(&lex, &tok, err, sizeof(err)));
   return tok;
}

} // namespace

TEST(lexer, directives_and_idents)
{
   std::vector<Tok> t = lex_all(".version 9.1\n.target sm_120");
   ASSERT_EQ(t.size(), 4u);
   EXPECT_EQ(t[0].type, PTX_TOK_DIRECTIVE);
   EXPECT_EQ(t[0].text, ".version");
   EXPECT_EQ(t[1].type, PTX_TOK_F64);
   EXPECT_DOUBLE_EQ(lex_one("9.1").f64, 9.1);
   EXPECT_EQ(t[2].type, PTX_TOK_DIRECTIVE);
   EXPECT_EQ(t[2].text, ".target");
   EXPECT_EQ(t[3].type, PTX_TOK_IDENT);
   EXPECT_EQ(t[3].text, "sm_120");
}

TEST(lexer, registers_and_specials)
{
   std::vector<Tok> t = lex_all("%rd1 %p %tid.x %ntid.y");
   ASSERT_EQ(t.size(), 4u);
   EXPECT_EQ(t[0].type, PTX_TOK_REG);
   EXPECT_EQ(t[0].text, "%rd1");
   EXPECT_EQ(t[1].type, PTX_TOK_REG);
   EXPECT_EQ(t[1].text, "%p");
   EXPECT_EQ(t[2].type, PTX_TOK_SPECIAL_REG);
   EXPECT_EQ(t[2].text, "%tid.x");
   EXPECT_EQ(t[3].type, PTX_TOK_SPECIAL_REG);
   EXPECT_EQ(t[3].text, "%ntid.y");
}

TEST(lexer, numbers)
{
   std::vector<Tok> t = lex_all("0f3F800000 0d3FF0000000000000 -385 0x10 16U");
   ASSERT_EQ(t.size(), 5u);
   EXPECT_EQ(t[0].type, PTX_TOK_F32);
   EXPECT_FLOAT_EQ(lex_one("0f3F800000").f32, 1.0f);
   EXPECT_EQ(t[1].type, PTX_TOK_F64);
   EXPECT_DOUBLE_EQ(lex_one("0d3FF0000000000000").f64, 1.0);
   EXPECT_EQ(t[2].type, PTX_TOK_INT);
   EXPECT_EQ(lex_one("-385").u, (uint64_t)(int64_t)-385);
   EXPECT_EQ(t[3].type, PTX_TOK_INT);
   EXPECT_EQ(lex_one("0x10").u, 16u);
   EXPECT_EQ(t[4].type, PTX_TOK_INT);
   EXPECT_EQ(lex_one("16U").u, 16u);
}

TEST(lexer, label_and_guard)
{
   std::vector<Tok> t = lex_all("$L__BB0_2:\n@%p3 bra $L__BB0_2;");
   ASSERT_EQ(t.size(), 6u);
   EXPECT_EQ(t[0].type, PTX_TOK_LABEL_DEF);
   EXPECT_EQ(t[0].text, "$L__BB0_2");
   EXPECT_EQ(t[1].type, PTX_TOK_PUNCT);
   EXPECT_EQ(t[1].text, "@");
   EXPECT_EQ(t[2].type, PTX_TOK_REG);
   EXPECT_EQ(t[2].text, "%p3");
   EXPECT_EQ(t[3].type, PTX_TOK_IDENT);
   EXPECT_EQ(t[3].text, "bra");
   EXPECT_EQ(t[4].type, PTX_TOK_IDENT);
   EXPECT_EQ(t[4].text, "$L__BB0_2");
   EXPECT_EQ(t[5].type, PTX_TOK_PUNCT);
   EXPECT_EQ(t[5].text, ";");
}

TEST(lexer, comments_skipped)
{
   std::vector<Tok> t = lex_all("// c\n/* d */ ret;");
   ASSERT_EQ(t.size(), 2u);
   EXPECT_EQ(t[0].type, PTX_TOK_IDENT);
   EXPECT_EQ(t[0].text, "ret");
   EXPECT_EQ(t[1].type, PTX_TOK_PUNCT);
   EXPECT_EQ(t[1].text, ";");
}

TEST(lexer, vector_braces)
{
   std::vector<Tok> t = lex_all("{%f1, %f2}");
   ASSERT_EQ(t.size(), 5u);
   EXPECT_EQ(t[0].text, "{");
   EXPECT_EQ(t[1].type, PTX_TOK_REG);
   EXPECT_EQ(t[2].text, ",");
   EXPECT_EQ(t[3].type, PTX_TOK_REG);
   EXPECT_EQ(t[4].text, "}");
}

TEST(lexer, line_and_col_tracked)
{
   std::vector<Tok> t = lex_all("ret;\n  bra;");
   ASSERT_EQ(t.size(), 4u);
   EXPECT_EQ(t[0].line, 1u);
   EXPECT_EQ(t[2].line, 2u);
   struct ptx_lexer lex;
   struct ptx_token tok;
   char err[64];
   ptx_lexer_init(&lex, "ret;\n  bra;", 11);
   ptx_lexer_next(&lex, &tok, err, sizeof(err));
   ptx_lexer_next(&lex, &tok, err, sizeof(err));
   ptx_lexer_next(&lex, &tok, err, sizeof(err));
   EXPECT_EQ(tok.col, 3u);
}

TEST(lexer, bad_char_is_error)
{
   bool ok = true;
   std::string err;
   lex_all("`", &ok, &err);
   EXPECT_FALSE(ok);
   EXPECT_NE(err.find("1:1"), std::string::npos);
}

namespace {

static const char kDemoLikePtx[] =
   ".version 9.1\n"
   ".target sm_120\n"
   ".address_size 64\n"
   "\n"
   ".visible .entry add_frog_to_image(\n"
   ".param .u64 add_frog_to_image_param_0,\n"
   ".param .u64 add_frog_to_image_param_1,\n"
   ".param .u32 add_frog_to_image_param_2,\n"
   ".param .u32 add_frog_to_image_param_3\n"
   ")\n"
   "{\n"
   ".reg .pred %p<4>;\n"
   ".reg .b32 %r<153>;\n"
   ".reg .b64 %rd<56>;\n"
   "\n"
   "ld.param.b64 %rd1, [add_frog_to_image_param_0];\n"
   "mov.u32 %r6, %ctaid.x;\n"
   "mad.lo.s32 %r1, %r6, %r7, %r8;\n"
   "setp.ge.u32 %p1, %r1, %r3;\n"
   "@%p3 bra $L__BB0_2;\n"
   "tex.level.2d.v4.f32.f32 {%r26, %r27, %r28, %r29}, [%rd2, {%r24, %r21}], %r25;\n"
   "sust.p.2d.v4.b32.trap [%rd1, {%r1, %r2}], {%r1, %r2, %r3, %r40};\n"
   "$L__BB0_2:\n"
   "ret;\n"
   "}\n";

struct Module {
   struct ptx_module *mod;
   Module(const char *src) : mod(ptx_module_parse(src, strlen(src))) {}
   Module(const std::string &src) : mod(ptx_module_parse(src.c_str(), src.size())) {}
   ~Module() { if (mod) ptx_module_destroy(mod); }
};

static const struct ptx_instr *
find_instr(const struct ptx_entry *e, const char *opcode)
{
   for (unsigned i = 0; i < e->num_items; i++)
      if (!e->items[i].is_label && strcmp(e->items[i].instr.opcode, opcode) == 0)
         return &e->items[i].instr;
   return NULL;
}

} // namespace

TEST(parser, module_header)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   EXPECT_FLOAT_EQ(m.mod->version, 9.1f);
   EXPECT_STREQ(m.mod->target, "sm_120");
   EXPECT_EQ(m.mod->address_size, 64u);
}

TEST(parser, entry_and_params)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   ASSERT_EQ(ptx_module_num_entries(m.mod), 1u);
   EXPECT_STREQ(ptx_module_entry_name(m.mod, 0), "add_frog_to_image");
   ASSERT_EQ(ptx_entry_num_params(m.mod, 0), 4u);
   const uint32_t expect[4][3] = {{0, 8, 8}, {8, 8, 8}, {16, 4, 4}, {20, 4, 4}};
   for (unsigned i = 0; i < 4; i++) {
      const struct ptx_param_info *p = ptx_entry_param(m.mod, 0, i);
      EXPECT_EQ(p->offset, expect[i][0]);
      EXPECT_EQ(p->size, expect[i][1]);
      EXPECT_EQ(p->align, expect[i][2]);
   }
   EXPECT_STREQ(ptx_entry_param(m.mod, 0, 2)->name, "add_frog_to_image_param_2");
   EXPECT_EQ(ptx_entry_params_size(m.mod, 0), 32u);
}

TEST(parser, struct_param_layout)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".visible .entry k(.param .align 8 .b8 p0[24], .param .u32 p1, .param .u64 p2)\n{\nret;\n}\n");
   ASSERT_NE(m.mod, nullptr);
   ASSERT_EQ(ptx_entry_num_params(m.mod, 0), 3u);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 0)->offset, 0u);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 0)->size, 24u);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 1)->offset, 24u);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 2)->offset, 32u);
   EXPECT_EQ(ptx_entry_params_size(m.mod, 0), 48u);
}

TEST(parser, reg_decls)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   const struct ptx_entry *e = &m.mod->entries[0];
   ASSERT_EQ(e->num_regs, 3u);
   EXPECT_STREQ(e->regs[0].prefix, "%p");
   EXPECT_EQ(e->regs[0].type, PTX_TYPE_PRED);
   EXPECT_EQ(e->regs[0].count, 4u);
   EXPECT_STREQ(e->regs[1].prefix, "%r");
   EXPECT_EQ(e->regs[1].type, PTX_TYPE_B32);
   EXPECT_EQ(e->regs[1].count, 153u);
   EXPECT_STREQ(e->regs[2].prefix, "%rd");
   EXPECT_EQ(e->regs[2].type, PTX_TYPE_B64);
   EXPECT_EQ(e->regs[2].count, 56u);
}

TEST(parser, instr_decode)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   const struct ptx_entry *e = &m.mod->entries[0];
   const struct ptx_instr *mad = find_instr(e, "mad");
   ASSERT_NE(mad, nullptr);
   ASSERT_EQ(mad->num_mods, 2u);
   EXPECT_STREQ(mad->mods[0], ".lo");
   EXPECT_STREQ(mad->mods[1], ".s32");
   ASSERT_EQ(mad->num_ops, 4u);
   for (unsigned i = 0; i < 4; i++)
      EXPECT_EQ(mad->ops[i].kind, PTX_OPERAND_REG);
   EXPECT_STREQ(mad->ops[0].name, "%r");
   EXPECT_EQ(mad->ops[0].index, 1u);
   EXPECT_EQ(mad->guard, nullptr);

   const struct ptx_instr *bra = find_instr(e, "bra");
   ASSERT_NE(bra, nullptr);
   ASSERT_NE(bra->guard, nullptr);
   EXPECT_EQ(bra->guard->kind, PTX_OPERAND_REG);
   EXPECT_STREQ(bra->guard->name, "%p");
   EXPECT_EQ(bra->guard->index, 3u);
   EXPECT_FALSE(bra->guard->negate);
   ASSERT_EQ(bra->num_ops, 1u);
   EXPECT_EQ(bra->ops[0].kind, PTX_OPERAND_IDENT);
   EXPECT_STREQ(bra->ops[0].name, "$L__BB0_2");

   const struct ptx_instr *mov = find_instr(e, "mov");
   ASSERT_NE(mov, nullptr);
   EXPECT_EQ(mov->ops[1].kind, PTX_OPERAND_SPECIAL);
   EXPECT_STREQ(mov->ops[1].name, "%ctaid.x");

   const struct ptx_instr *ld = find_instr(e, "ld");
   ASSERT_NE(ld, nullptr);
   EXPECT_EQ(ld->ops[1].kind, PTX_OPERAND_ADDR);
   EXPECT_STREQ(ld->ops[1].addr.base_name, "add_frog_to_image_param_0");
   EXPECT_EQ(ld->ops[1].addr.offset, 0);
}

TEST(parser, tex_operand)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   const struct ptx_instr *tex = find_instr(&m.mod->entries[0], "tex");
   ASSERT_NE(tex, nullptr);
   ASSERT_EQ(tex->num_ops, 3u);
   EXPECT_EQ(tex->ops[0].kind, PTX_OPERAND_VEC);
   EXPECT_EQ(tex->ops[0].vec.num, 4u);
   EXPECT_EQ(tex->ops[0].vec.elems[3].index, 29u);
   EXPECT_EQ(tex->ops[1].kind, PTX_OPERAND_ADDR);
   EXPECT_STREQ(tex->ops[1].addr.base_reg, "%rd");
   EXPECT_EQ(tex->ops[1].addr.num_coords, 2u);
   EXPECT_EQ(tex->ops[1].addr.coords[1].index, 21u);
   EXPECT_EQ(tex->ops[2].kind, PTX_OPERAND_REG);
}

TEST(parser, labels_in_order)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   const struct ptx_entry *e = &m.mod->entries[0];
   ASSERT_GE(e->num_items, 2u);
   const struct ptx_block_item *last = &e->items[e->num_items - 1];
   const struct ptx_block_item *prev = &e->items[e->num_items - 2];
   EXPECT_FALSE(last->is_label);
   EXPECT_STREQ(last->instr.opcode, "ret");
   EXPECT_TRUE(prev->is_label);
   EXPECT_STREQ(prev->label, "$L__BB0_2");
}

TEST(parser, shared_decl_offsets)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".visible .entry k()\n{\n.shared .align 16 .b8 a[64];\n.shared .align 4 .b8 b[8];\nret;\n}\n");
   ASSERT_NE(m.mod, nullptr);
   const struct ptx_entry *e = &m.mod->entries[0];
   ASSERT_EQ(e->num_vars, 2u);
   EXPECT_STREQ(e->vars[0].name, "a");
   EXPECT_EQ(e->vars[0].offset, 0u);
   EXPECT_EQ(e->vars[1].offset, 64u);
   EXPECT_EQ(e->shared_size, 72u);
}

TEST(parser, find_entry)
{
   Module m(kDemoLikePtx);
   ASSERT_NE(m.mod, nullptr);
   EXPECT_EQ(ptx_module_find_entry(m.mod, "add_frog_to_image"), 0);
   EXPECT_EQ(ptx_module_find_entry(m.mod, "nope"), -1);
}

TEST(parser, call_rejected)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".visible .entry k()\n{\n.reg .b32 %r<3>;\ncall (%r1), foo, (%r2);\nret;\n}\n");
   EXPECT_EQ(m.mod, nullptr);
}

TEST(parser, truncated_text_errors)
{
   std::string src(kDemoLikePtx);
   src.resize(src.size() / 2);
   Module m(src);
   EXPECT_EQ(m.mod, nullptr);
}

namespace {

static const char kHeader[] = ".version 8.0\n.target sm_80\n.address_size 64\n";

static const char kDemoParams[] =
   ".param .u64 k_param_0, .param .u64 k_param_1, .param .u32 k_param_2, .param .u32 k_param_3";

static std::string
entry_src(const char *params, const char *body)
{
   return std::string(kHeader) + ".visible .entry k(" + params + ")\n{\n" +
          ".reg .pred %p<8>;\n.reg .b16 %rs<8>;\n.reg .b32 %r<64>;\n.reg .b64 %rd<32>;\n.reg .f32 %f<64>;\n.reg .f64 %fd<32>;\n" +
          body + "\n}\n";
}

struct Shader {
   struct ptx_module *mod;
   nir_shader *nir;
   nir_shader_compiler_options opts;

   Shader(const std::string &src, const char *entry = "k", uint32_t hw_features = 0,
          nir_def *(*byte_perm)(nir_builder *, nir_def *, nir_def *, nir_def *) = NULL)
   {
      glsl_type_singleton_init_or_ref();
      memset(&opts, 0, sizeof(opts));
      mod = ptx_module_parse(src.c_str(), src.size());
      nir = NULL;
      if (mod) {
         struct ptx_to_nir_options o = {};
         o.hw_features = hw_features;
         o.byte_perm = byte_perm;
         nir = ptx_to_nir(mod, entry, &o, &opts);
         if (nir)
            nir_validate_shader(nir, "ptx_tests");
      }
   }

   ~Shader()
   {
      if (nir)
         ralloc_free(nir);
      if (mod)
         ptx_module_destroy(mod);
      glsl_type_singleton_decref();
   }
};

static nir_tex_instr *
find_tex(nir_shader *nir)
{
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_tex)
            return nir_instr_as_tex(instr);
      }
   }
   return NULL;
}

static unsigned
count_tex(nir_shader *nir)
{
   unsigned n = 0;
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_tex)
            n++;
      }
   }
   return n;
}

static unsigned
count_intrinsics(nir_shader *nir, nir_intrinsic_op op)
{
   unsigned n = 0;
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_intrinsic && nir_instr_as_intrinsic(instr)->intrinsic == op)
            n++;
      }
   }
   return n;
}

static unsigned
count_alu(nir_shader *nir, nir_op op)
{
   unsigned n = 0;
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_alu && nir_instr_as_alu(instr)->op == op)
            n++;
      }
   }
   return n;
}

static unsigned
count_uniform_vars(nir_shader *nir, std::vector<unsigned> *locs = NULL)
{
   unsigned n = 0;
   nir_foreach_variable_with_modes(var, nir, nir_var_uniform) {
      n++;
      if (locs)
         locs->push_back(var->data.driver_location);
   }
   return n;
}

} // namespace

TEST(to_nir, empty_entry_validates)
{
   Shader s(entry_src("", "ret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(s.nir->info.stage, MESA_SHADER_KERNEL);
   EXPECT_STREQ(s.nir->info.name, "k");
}

TEST(to_nir, params_become_uniforms)
{
   Shader s(entry_src(kDemoParams, "ld.param.b64 %rd1, [k_param_0];\nld.param.b32 %r3, [k_param_2];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   std::vector<unsigned> locs;
   EXPECT_EQ(count_uniform_vars(s.nir, &locs), 2u);
   ASSERT_EQ(locs.size(), 2u);
   EXPECT_EQ(locs[0] + locs[1], 16u);
   EXPECT_EQ(s.nir->num_uniforms, 32u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_deref), 2u);
}

TEST(to_nir, struct_param_offset_load)
{
   Shader s(entry_src(".param .align 8 .b8 p[16]", "ld.param.u32 %r1, [p+12];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   bool found = false;
   nir_foreach_block(block, nir_shader_get_entrypoint(s.nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *load = nir_instr_as_intrinsic(instr);
         if (load->intrinsic != nir_intrinsic_load_deref)
            continue;
         nir_deref_instr *deref = nir_src_as_deref(load->src[0]);
         while (deref && deref->deref_type != nir_deref_type_array)
            deref = nir_deref_instr_parent(deref);
         ASSERT_NE(deref, nullptr);
         EXPECT_EQ(nir_src_as_uint(deref->arr.index), 12u);
         EXPECT_EQ(nir_deref_instr_get_variable(deref)->data.mode, nir_var_uniform);
         found = true;
      }
   }
   EXPECT_TRUE(found);
}

TEST(to_nir, special_regs)
{
   Shader s(entry_src("", "mov.u32 %r1, %tid.x;\nmov.u32 %r2, %ntid.y;\nmov.u32 %r3, %ctaid.z;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_local_invocation_id), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_workgroup_size), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_workgroup_id), 1u);
   EXPECT_TRUE(s.nir->info.workgroup_size_variable);
}

TEST(to_nir, mov_imm_f32_and_f64)
{
   Shader s(entry_src("", "mov.b32 %r1, 0f3F800000;\nmov.b64 %rd1, 0d3FF0000000000000;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   bool saw32 = false, saw64 = false;
   nir_foreach_block(block, nir_shader_get_entrypoint(s.nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_load_const)
            continue;
         nir_load_const_instr *lc = nir_instr_as_load_const(instr);
         if (lc->def.bit_size == 32 && lc->value[0].u32 == 0x3F800000u)
            saw32 = true;
         if (lc->def.bit_size == 64 && lc->value[0].u64 == 0x3FF0000000000000ull)
            saw64 = true;
      }
   }
   EXPECT_TRUE(saw32);
   EXPECT_TRUE(saw64);
}

TEST(to_nir, mov_pack_unpack)
{
   Shader s(entry_src("", "mov.b64 %rd1, {%r1, %r2};\nmov.b64 {%r3, %r4}, %rd1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_pack_64_2x32_split), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_unpack_64_2x32_split_x), 1u);
}

TEST(to_nir, unknown_opcode_fails)
{
   Shader s(entry_src("", "frobnicate.f32 %f1, %f2;\nret;"));
   EXPECT_EQ(s.nir, nullptr);
}

TEST(to_nir, missing_entry_fails)
{
   Shader s(entry_src("", "ret;"), "nope");
   EXPECT_EQ(s.nir, nullptr);
}

namespace {

static std::string
demo_without(std::initializer_list<const char *> needles)
{
   std::string out;
   std::string src(kDemoPtx);
   size_t pos = 0;
   while (pos < src.size()) {
      size_t nl = src.find('\n', pos);
      if (nl == std::string::npos)
         nl = src.size();
      std::string line = src.substr(pos, nl - pos);
      bool drop = false;
      for (const char *n : needles)
         if (line.find(n) != std::string::npos)
            drop = true;
      if (!drop)
         out += line + "\n";
      pos = nl + 1;
   }
   return out;
}

static nir_alu_instr *
find_alu(nir_shader *nir, nir_op op)
{
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_alu && nir_instr_as_alu(instr)->op == op)
            return nir_instr_as_alu(instr);
      }
   }
   return NULL;
}

} // namespace

TEST(alu, float_arith)
{
   Shader s(entry_src("", "add.f32 %f1, %f2, %f3;\nsub.f32 %f4, %f1, %f3;\nmul.f32 %f5, %f4, %f2;\nfma.rn.f32 %f6, %f5, %f2, %f3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_fadd), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fsub), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fmul), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 1u);
}

TEST(alu, int_arith)
{
   Shader s(entry_src("", "add.s32 %r1, %r2, %r3;\nmad.lo.s32 %r4, %r1, %r2, %r3;\nmul.wide.s32 %rd1, %r1, %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_iadd), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_imul), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_i2i64), 2u);
}

TEST(alu, div_exact_flag)
{
   Shader s(entry_src("", "div.rn.f32 %f1, %f2, %f3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_alu_instr *div = find_alu(s.nir, nir_op_fdiv);
   ASSERT_NE(div, nullptr);
   EXPECT_EQ(div->fp_math_ctrl & nir_fp_exact, (uint32_t)nir_fp_exact);
   EXPECT_TRUE(nir_alu_instr_is_signed_zero_inf_nan_preserve(div));

   Shader t(entry_src("", "div.full.f32 %f1, %f2, %f3;\nret;"));
   ASSERT_NE(t.nir, nullptr);
   div = find_alu(t.nir, nir_op_fdiv);
   ASSERT_NE(div, nullptr);
   EXPECT_NE(div->fp_math_ctrl & nir_fp_exact, (uint32_t)nir_fp_exact);
   EXPECT_TRUE(nir_alu_instr_is_signed_zero_inf_nan_preserve(div));
}

TEST(alu, f64_ops)
{
   Shader s(entry_src("", "cvt.f64.f32 %fd1, %f1;\nsub.f64 %fd2, %fd1, %fd3;\nfma.rn.f64 %fd4, %fd2, %fd1, %fd3;\ncvt.rn.f32.f64 %f2, %fd4;\ncvt.sat.f64.f64 %fd5, %fd4;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f64), 1u);
   nir_alu_instr *sub = find_alu(s.nir, nir_op_fsub);
   ASSERT_NE(sub, nullptr);
   EXPECT_EQ(sub->def.bit_size, 64u);
   nir_alu_instr *fma = find_alu(s.nir, nir_op_ffma);
   ASSERT_NE(fma, nullptr);
   EXPECT_EQ(fma->def.bit_size, 64u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f32), 1u);
   nir_alu_instr *sat = find_alu(s.nir, nir_op_fsat);
   ASSERT_NE(sat, nullptr);
   EXPECT_EQ(sat->def.bit_size, 64u);
}

TEST(alu, min_max_signedness)
{
   Shader s(entry_src("", "min.f64 %fd1, %fd2, %fd3;\nmax.u32 %r1, %r2, %r3;\nmin.s32 %r4, %r5, %r6;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_fmin), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_umax), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_imin), 1u);
}

TEST(alu, setp_variants)
{
   Shader s(entry_src("", "setp.ge.u32 %p1, %r1, %r2;\nsetp.lt.f32 %p2, %f1, %f2;\nsetp.ltu.f32 %p3, %f1, %f2;\nsetp.ne.and.u32 %p4, %r1, %r2, %p1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_uge), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_flt), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_funord), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ior), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ine), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_iand), 1u);
}

TEST(alu, setp_two_dests)
{
   Shader s(entry_src("", "setp.eq.s32 %p1|%p2, %r1, %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ieq), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_inot), 1u);
}

TEST(alu, or_pred_and_selp)
{
   Shader s(entry_src("", "or.pred %p3, %p1, %p2;\nselp.b32 %r1, %r2, %r3, %p3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_alu_instr *ior = find_alu(s.nir, nir_op_ior);
   ASSERT_NE(ior, nullptr);
   EXPECT_EQ(ior->def.bit_size, 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_bcsel), 1u);
}

TEST(alu, cvt_int_float)
{
   Shader s(entry_src("", "cvt.rn.f32.u32 %f1, %r1;\ncvt.rzi.s32.f32 %r2, %f1;\ncvt.rni.u32.f32 %r3, %f1;\ncvt.u64.u32 %rd1, %r1;\ncvt.s64.s32 %rd2, %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_u2f32), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2i32), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fround_even), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2u32), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_u2u64), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_i2i64), 1u);
}

TEST(alu, shifts_and_logic)
{
   Shader s(entry_src("", "shr.s32 %r1, %r2, %r3;\nshr.u32 %r4, %r2, %r3;\nshl.b32 %r5, %r2, %r3;\nand.b32 %r6, %r1, %r2;\nor.b32 %r7, %r1, %r2;\nxor.b32 %r8, %r1, %r2;\nnot.b32 %r9, %r1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ishr), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ushr), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ishl), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_iand), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ior), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ixor), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_inot), 1u);
}

TEST(alu, approx_math)
{
   Shader s(entry_src("", "rsqrt.approx.f32 %f1, %f2;\nsin.approx.f32 %f3, %f2;\nlg2.approx.f32 %f4, %f2;\nex2.approx.f32 %f5, %f2;\nsqrt.rn.f32 %f6, %f2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_frsq), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fsin), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_flog2), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fexp2), 1u);
   nir_alu_instr *sqrt = find_alu(s.nir, nir_op_fsqrt);
   ASSERT_NE(sqrt, nullptr);
   EXPECT_TRUE(nir_alu_instr_is_exact(sqrt));
}

TEST(alu, rz_rounding_rejected_for_fma)
{
   Shader s(entry_src("", "fma.rz.f32 %f1, %f2, %f3, %f4;\nret;"));
   EXPECT_EQ(s.nir, nullptr);
}

TEST(alu, demo_body_compiles)
{
   Shader s(demo_without({"tex.", "sust.", "bra ", "$L__"}), "add_frog_to_image");
   ASSERT_NE(s.nir, nullptr);
   EXPECT_GT(count_alu(s.nir, nir_op_ffma), 40u);
}

namespace {

static void
count_cf(struct exec_list *list, unsigned *ifs, unsigned *loops)
{
   foreach_list_typed(nir_cf_node, node, node, list) {
      if (node->type == nir_cf_node_if) {
         (*ifs)++;
         nir_if *nif = nir_cf_node_as_if(node);
         count_cf(&nif->then_list, ifs, loops);
         count_cf(&nif->else_list, ifs, loops);
      } else if (node->type == nir_cf_node_loop) {
         (*loops)++;
         count_cf(&nir_cf_node_as_loop(node)->body, ifs, loops);
      }
   }
}

static void
count_structure(nir_shader *nir, unsigned *ifs, unsigned *loops)
{
   *ifs = 0;
   *loops = 0;
   count_cf(&nir_shader_get_entrypoint(nir)->body, ifs, loops);
}

} // namespace

TEST(cf, forward_branch_skips)
{
   Shader s(entry_src("", "setp.ge.u32 %p1, %r1, %r2;\n@%p1 bra $L;\nadd.f32 %f1, %f2, %f3;\n$L:\nret;"));
   ASSERT_NE(s.nir, nullptr);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(ifs, 1u);
   EXPECT_EQ(loops, 0u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fadd), 1u);
}

TEST(cf, backward_branch_is_loop)
{
   Shader s(entry_src("", "mov.u32 %r1, 0;\n$L:\nadd.u32 %r1, %r1, 1;\nsetp.lt.u32 %p1, %r1, 10;\n@%p1 bra $L;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(loops, 1u);
}

TEST(cf, guarded_instruction)
{
   Shader s(entry_src("", "@%p1 add.f32 %f1, %f2, %f3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(ifs, 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fadd), 1u);
}

TEST(cf, negated_guard)
{
   Shader s(entry_src("", "@!%p1 bra $L;\nadd.f32 %f1, %f2, %f3;\n$L:\nret;"));
   ASSERT_NE(s.nir, nullptr);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(ifs, 1u);
}

TEST(cf, early_ret)
{
   Shader s(entry_src("", "@%p1 ret;\nadd.f32 %f1, %f2, %f3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_fadd), 1u);
}

TEST(cf, undefined_label_fails)
{
   Shader s(entry_src("", "bra $nope;\nret;"));
   EXPECT_EQ(s.nir, nullptr);
}

TEST(cf, demo_body_with_branch)
{
   Shader s(demo_without({"tex.", "sust."}), "add_frog_to_image");
   ASSERT_NE(s.nir, nullptr);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(ifs, 1u);
   EXPECT_EQ(loops, 0u);
}

namespace {

static nir_intrinsic_instr *
find_intrinsic(nir_shader *nir, nir_intrinsic_op op, unsigned nth = 0)
{
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type == nir_instr_type_intrinsic && nir_instr_as_intrinsic(instr)->intrinsic == op) {
            if (nth == 0)
               return nir_instr_as_intrinsic(instr);
            nth--;
         }
      }
   }
   return NULL;
}

} // namespace

TEST(mem, global_load_store)
{
   Shader s(entry_src("", "ld.global.f32 %f1, [%rd1+4];\nst.global.f32 [%rd2], %f1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_global), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_store_global), 1u);
   nir_intrinsic_instr *load = find_intrinsic(s.nir, nir_intrinsic_load_global);
   ASSERT_NE(load, nullptr);
   nir_scalar addr = nir_scalar_resolved(load->src[0].ssa, 0);
   ASSERT_TRUE(nir_scalar_is_alu(addr));
   EXPECT_EQ(nir_scalar_alu_op(addr), nir_op_iadd);
   nir_scalar off = nir_scalar_chase_alu_src(addr, 1);
   ASSERT_TRUE(nir_scalar_is_const(off));
   EXPECT_EQ(nir_scalar_as_uint(off), 4u);
}

TEST(mem, vector_global_load)
{
   Shader s(entry_src("", "ld.global.v4.f32 {%f1, %f2, %f3, %f4}, [%rd1];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_intrinsic_instr *load = find_intrinsic(s.nir, nir_intrinsic_load_global);
   ASSERT_NE(load, nullptr);
   EXPECT_EQ(load->num_components, 4u);
}

TEST(mem, shared_named)
{
   Shader s(entry_src("", ".shared .align 4 .b8 buf[16];\nst.shared.u32 [buf+8], %r1;\nld.shared.u32 %r2, [buf];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_intrinsic_instr *st = find_intrinsic(s.nir, nir_intrinsic_store_shared);
   ASSERT_NE(st, nullptr);
   EXPECT_EQ(nir_intrinsic_base(st), 0);
   nir_scalar addr = nir_scalar_resolved(st->src[1].ssa, 0);
   ASSERT_TRUE(nir_scalar_is_alu(addr));
   EXPECT_EQ(nir_scalar_alu_op(addr), nir_op_iadd);
   nir_scalar off = nir_scalar_chase_alu_src(addr, 1);
   ASSERT_TRUE(nir_scalar_is_const(off));
   EXPECT_EQ(nir_scalar_as_uint(off), 8u);
   nir_intrinsic_instr *ld = find_intrinsic(s.nir, nir_intrinsic_load_shared);
   ASSERT_NE(ld, nullptr);
   EXPECT_EQ(nir_intrinsic_base(ld), 0);
   EXPECT_EQ(s.nir->info.shared_size, 16u);
}

TEST(mem, shared_via_reg)
{
   Shader s(entry_src("", ".shared .align 4 .b8 buf[16];\nmov.u32 %r1, buf;\nld.shared.u32 %r2, [%r1+4];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_shared), 1u);
}

TEST(mem, local_scratch)
{
   Shader s(entry_src("", ".local .align 8 .b8 depot[32];\nmov.u64 %rd1, depot;\nst.local.u64 [%rd1+8], %rd2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_store_scratch), 1u);
   EXPECT_EQ(s.nir->scratch_size, 32u);
}

TEST(mem, bar_sync)
{
   Shader s(entry_src("", "bar.sync 0;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_intrinsic_instr *bar = find_intrinsic(s.nir, nir_intrinsic_barrier);
   ASSERT_NE(bar, nullptr);
   EXPECT_EQ(nir_intrinsic_execution_scope(bar), SCOPE_WORKGROUP);
}

TEST(cf, trap_exits)
{
   Shader s(entry_src(kDemoParams, "setp.ne.s32 %p0, %r0, 0;\n@%p0 bra $L1;\ntrap;\n$L1:\nret;"));
   ASSERT_NE(s.nir, nullptr);
}

TEST(cvta, to_global_is_identity)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\ncvta.to.global.u64 %rd1, %rd0;\n"
                                   "cvta.global.u64 %rd2, %rd1;\nst.global.u32 [%rd2], %r0;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_store_global), 1u);
}

TEST(cvta, shared_rejected)
{
   Shader s(entry_src(kDemoParams, "cvta.shared.u64 %rd1, %rd0;\nret;"));
   EXPECT_EQ(s.nir, nullptr);
}

TEST(options, hw_feature_parsing)
{
   EXPECT_EQ(ptx_hw_features_from_string("cmat_f16,fp8"), PTX_HW_CMAT_F16 | PTX_HW_FP8);
   EXPECT_EQ(ptx_hw_features_from_string("all"), ~0u);
   EXPECT_EQ(ptx_hw_features_from_string(NULL), 0u);
}

TEST(warp, warp_sz_and_laneid_are_32_wide)
{
   Shader s(entry_src(kDemoParams, "mov.u32 %r0, WARP_SZ;\nmov.u32 %r1, %laneid;\nmov.u32 %r2, %warpsize;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_subgroup_size), 0u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_subgroup_invocation), 1u);
}

static unsigned
count_access(nir_shader *nir, nir_intrinsic_op op, enum gl_access_qualifier access)
{
   unsigned n = 0;
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
         if (intrin->intrinsic == op && (nir_intrinsic_access(intrin) & access) == access)
            n++;
      }
   }
   return n;
}

TEST(mem, cache_qualifiers)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\n"
                                   "ld.global.nc.f32 %f0, [%rd0];\n"
                                   "ld.global.cs.f32 %f1, [%rd0+4];\n"
                                   "ld.global.L1::no_allocate.f32 %f2, [%rd0+8];\n"
                                   "ld.volatile.global.f32 %f3, [%rd0+12];\n"
                                   "add.f32 %f4, %f0, %f1;\nadd.f32 %f5, %f2, %f3;\n"
                                   "st.global.cs.f32 [%rd0+16], %f4;\nst.global.f32 [%rd0+20], %f5;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_global_constant), 1u);
   EXPECT_EQ(count_access(s.nir, nir_intrinsic_load_global, ACCESS_NON_TEMPORAL), 2u);
   EXPECT_EQ(count_access(s.nir, nir_intrinsic_load_global, ACCESS_VOLATILE), 1u);
   EXPECT_EQ(count_access(s.nir, nir_intrinsic_store_global, ACCESS_NON_TEMPORAL), 1u);
   EXPECT_EQ(count_access(s.nir, nir_intrinsic_store_global, (enum gl_access_qualifier)0), 2u);
}

TEST(warp, shfl_down_with_predicate)
{
   Shader s(entry_src(kDemoParams, "mov.u32 %r1, 31;\nmov.u32 %r2, -1;\n"
                                   "shfl.sync.down.b32 %r3|%p1, %r0, 16, %r1, %r2;\n"
                                   "@%p1 st.global.u32 [%rd0], %r3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 1u);
}

TEST(warp, shfl_modes)
{
   const char *modes[] = {"up", "down", "bfly", "idx"};
   for (const char *mode : modes) {
      Shader s(entry_src(kDemoParams, (std::string("shfl.sync.") + mode + ".b32 %r3, %r0, 1, 31, -1;\nret;").c_str()));
      ASSERT_NE(s.nir, nullptr) << mode;
      EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 1u) << mode;
   }
   Shader bad(entry_src(kDemoParams, "shfl.sync.sideways.b32 %r3, %r0, 1, 31, -1;\nret;"));
   EXPECT_EQ(bad.nir, nullptr);
}

TEST(warp, vote_ballot_and_predicates)
{
   Shader s(entry_src(kDemoParams, "vote.sync.ballot.b32 %r1, %p0, -1;\nvote.sync.any.pred %p1, %p0, -1;\n"
                                   "vote.sync.all.pred %p2, !%p0, -1;\nvote.uni.pred %p3, %p0;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_GE(count_intrinsics(s.nir, nir_intrinsic_ballot), 4u);
}

TEST(atom, global_and_shared_integer)
{
   Shader s(entry_src("", "atom.global.add.u32 %r1, [%rd1], %r2;\natom.shared.max.s32 %r3, [%r4], %r2;\n"
                          "red.global.or.b32 [%rd1+8], %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic), 2u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shared_atomic), 1u);
}

TEST(atom, cas_and_inc)
{
   Shader s(entry_src("", "atom.global.cas.b32 %r1, [%rd1], %r2, %r3;\natom.global.inc.u32 %r4, [%rd1], %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic_swap), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic), 1u);
}

TEST(atom, float_add_native_with_hw_support)
{
   Shader s(entry_src("", "atom.shared.add.f32 %f1, [%r4], %f2;\natom.global.add.f32 %f3, [%rd1], %f2;\nret;"), "k",
            PTX_HW_FLOAT_ATOMICS);
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shared_atomic), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic_swap), 0u);
}

TEST(atom, float_add_emulated_without_hw_support)
{
   Shader s(entry_src("", "atom.shared.add.f32 %f1, [%r4], %f2;\natom.global.add.f32 %f3, [%rd1], %f2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shared_atomic_swap), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic_swap), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_global_atomic), 0u);
}

TEST(parser, nested_scopes_and_pragma)
{
   Shader s(entry_src(kDemoParams, ".pragma \"used_bytes_mask 5\";\n{ .reg .b16 %rt<2>;\n"
                                   "{ cvt.rn.f16.f32 %rt0, %f1;}\n}\nret;"));
   ASSERT_NE(s.nir, nullptr);
}

TEST(param, address_in_register)
{
   Shader s(entry_src(kDemoParams, "mov.b64 %rd0, k_param_1;\nld.param.u32 %r0, [%rd0+8];\n"
                                   "ld.param.v2.u32 {%r1, %r2}, [%rd0];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_kernel_input), 2u);
}

TEST(constmem, const_and_global_initializers_live_in_module_data)
{
   std::string src = std::string(kHeader) + ".const .align 16 .b8 weights[8] = {1, 2, 3, 4, 5, 6, 7, 8};\n"
                     ".global .align 4 .f32 scale = 0f40000000;\n"
                     ".visible .entry k()\n{\n.reg .b32 %r<8>;\n.reg .f32 %f<2>;\n"
                     "ld.const.v4.u32 {%r0, %r1, %r2, %r3}, [weights];\nmov.u32 %r4, weights;\n"
                     "ld.const.u16 %r5, [%r4+4];\nld.global.f32 %f0, [scale];\nret;\n}\n";
   Shader s(src);
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_global_constant), 3u);
   EXPECT_GE(count_intrinsics(s.nir, nir_intrinsic_ptx_module_data_base), 1u);

   ASSERT_EQ(ptx_module_data_size(s.mod), 16u);
   uint8_t data[16];
   ptx_module_write_data(s.mod, data);
   EXPECT_EQ(data[0], 1u);
   EXPECT_EQ(data[7], 8u);
   float scale;
   memcpy(&scale, data + 8, 4);
   EXPECT_EQ(scale, 2.0f);
}

TEST(f16x2, fma_packed_with_hw_support)
{
   Shader s(entry_src(kDemoParams, "fma.rn.f16x2 %r3, %r0, %r1, %r2;\nadd.f16x2 %r4, %r3, %r0;\nret;"), "k",
            PTX_HW_PACKED_FP16);
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f32), 0u);
   EXPECT_EQ(count_alu(s.nir, nir_op_pack_32_2x16), 2u);
}

TEST(f16x2, fma_emulated_in_f32_without_hw_support)
{
   Shader s(entry_src(kDemoParams, "fma.rn.f16x2 %r3, %r0, %r1, %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f32), 3u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f16_rtne), 1u);
}

static bool
folded_global_store(nir_shader *nir, uint32_t *out)
{
   nir_lower_vars_to_ssa(nir);
   bool progress;
   do {
      progress = false;
      progress |= nir_opt_copy_prop(nir);
      progress |= nir_opt_constant_folding(nir);
      progress |= nir_opt_dce(nir);
   } while (progress);
   nir_foreach_block(block, nir_shader_get_entrypoint(nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_intrinsic)
            continue;
         nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
         if (intrin->intrinsic != nir_intrinsic_store_global || !nir_src_is_const(intrin->src[0]))
            continue;
         *out = nir_src_as_uint(intrin->src[0]);
         return true;
      }
   }
   return false;
}

TEST(alu, directed_rounding_add_mul)
{
   struct {
      const char *body;
      uint32_t expected;
   } cases[] = {
      {"add.rz.ftz.f32 %f0, 0f3F800000, 0f33C00000;", 0x3f800000u},
      {"add.rn.f32 %f0, 0f3F800000, 0f33C00000;", 0x3f800001u},
      {"add.rp.f32 %f0, 0fBF800000, 0fB3C00000;", 0xbf800000u},
      {"add.rm.f32 %f0, 0fBF800000, 0fB3C00000;", 0xbf800001u},
      {"mul.rz.f32 %f0, 0f3FC00000, 0f3F800001;", 0x3fc00001u},
      {"mul.rn.f32 %f0, 0f3FC00000, 0f3F800001;", 0x3fc00002u},
      {"sub.rm.f32 %f0, 0f3F800000, 0f32800000;", 0x3f7fffffu},
      {"sub.rn.f32 %f0, 0f3F800000, 0f32800000;", 0x3f800000u},
   };
   for (auto &c : cases) {
      Shader s(entry_src(kDemoParams, (std::string(c.body) + "\nst.global.f32 [%rd0], %f0;\nret;").c_str()));
      ASSERT_NE(s.nir, nullptr) << c.body;
      uint32_t v = 0;
      ASSERT_TRUE(folded_global_store(s.nir, &v)) << c.body;
      EXPECT_EQ(v, c.expected) << c.body;
   }
}

TEST(f16x2, cvt_from_two_f32_packs_first_source_high)
{
   Shader s(entry_src(kDemoParams, "cvt.rn.f16x2.f32 %r0, 0f3F800000, 0f40000000;\nst.global.b32 [%rd0], %r0;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   uint32_t v = 0;
   ASSERT_TRUE(folded_global_store(s.nir, &v));
   EXPECT_EQ(v, 0x3c004000u);
}

TEST(fp8, e4m3x2_to_f16x2_software)
{
   struct {
      const char *imm;
      uint32_t expected;
   } cases[] = {
      {"0x4038", 0x40003c00u},
      {"0x0004", 0x00002000u},
      {"0x7fff", 0x7e00fe00u},
      {"0x7e01", 0x5f001800u},
   };
   for (auto &c : cases) {
      Shader s(entry_src(kDemoParams, (std::string("mov.b16 %rs0, ") + c.imm +
                                       ";\ncvt.rn.f16x2.e4m3x2 %r0, %rs0;\nst.global.b32 [%rd0], %r0;\nret;")
                                          .c_str()));
      ASSERT_NE(s.nir, nullptr) << c.imm;
      uint32_t v = 0;
      ASSERT_TRUE(folded_global_store(s.nir, &v)) << c.imm;
      EXPECT_EQ(v, c.expected) << c.imm;
   }
}

TEST(fp8, f32_to_e4m3x2_software)
{
   struct {
      const char *body;
      uint32_t expected;
   } cases[] = {
      {"cvt.rn.satfinite.e4m3x2.f32 %rs0, 0f43E00000, 0f3F800000;", 0x7e38u},
      {"cvt.rn.satfinite.e4m3x2.f32 %rs0, 0f447A0000, 0fBF800000;", 0x7eb8u},
      {"cvt.rn.satfinite.e4m3x2.f32 %rs0, 0f3F880000, 0f3F980000;", 0x383au},
      {"cvt.rn.satfinite.e4m3x2.f32 %rs0, 0f3C000000, 0f7FC00000;", 0x047fu},
   };
   for (auto &c : cases) {
      Shader s(entry_src(kDemoParams, (std::string(c.body) + "\nst.global.b16 [%rd0], %rs0;\nret;").c_str()));
      ASSERT_NE(s.nir, nullptr) << c.body;
      uint32_t v = 0;
      ASSERT_TRUE(folded_global_store(s.nir, &v)) << c.body;
      EXPECT_EQ(v, c.expected) << c.body;
   }
}

TEST(fp8, native_ops_with_hw_support)
{
   Shader s(entry_src(kDemoParams, "cvt.rn.f16x2.e4m3x2 %r0, %rs0;\ncvt.rn.satfinite.e4m3x2.f32 %rs1, %f0, %f1;\n"
                                   "cvt.rn.satfinite.e5m2x2.f16x2 %rs2, %r1;\nret;"), "k", PTX_HW_FP8);
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_e4m3fn2f), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2e4m3fn_satfn_pk), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2e5m2_sat_pk), 1u);
}

TEST(f16x2, set_packs_two_masks)
{
   Shader s(entry_src(kDemoParams, "set.gt.u32.f16x2 %r2, %r0, %r1;\nset.lt.f16x2.f16x2 %r3, %r0, %r1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_pack_32_2x16), 2u);
}

TEST(tex, f16_destination_is_converted)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\n"
                                   "tex.base.2d.v4.f16.s32 {%rs0,%rs1,%rs2,%rs3}, [%rd0, {%r0,%r1}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f16_rtne), 1u);
}

TEST(mma, m16n8k32_fp8_software)
{
   Shader s(entry_src(kDemoParams, "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%r0, %r1}, "
                                   "{%r2, %r3, %r4, %r5}, {%r6, %r7}, {%r8, %r9};\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 32u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 128u);
}

TEST(mma, m16n8k16_f16_f32acc)
{
   Shader s(entry_src(kDemoParams, "mma.sync.aligned.m16n8k16.row.col.f32.f16.f16.f32 {%f0, %f1, %f2, %f3}, "
                                   "{%r2, %r3, %r4, %r5}, {%r6, %r7}, {%f4, %f5, %f6, %f7};\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 64u);
}

TEST(mma, dot_product_paths_with_hw_support)
{
   Shader fp8(entry_src(kDemoParams, "mma.sync.aligned.m16n8k32.row.col.f16.e4m3.e4m3.f16 {%r0, %r1}, "
                                     "{%r2, %r3, %r4, %r5}, {%r6, %r7}, {%r8, %r9};\nret;"), "k", PTX_HW_FP8_DOT4);
   ASSERT_NE(fp8.nir, nullptr);
   EXPECT_EQ(count_alu(fp8.nir, nir_op_e4m3fn_dot4_fadd), 32u);
   EXPECT_EQ(count_alu(fp8.nir, nir_op_ffma), 0u);
   Shader f16(entry_src(kDemoParams, "mma.sync.aligned.m16n8k16.row.col.f16.f16.f16.f16 {%r0, %r1}, "
                                     "{%r2, %r3, %r4, %r5}, {%r6, %r7}, {%r8, %r9};\nret;"), "k", PTX_HW_F16_DOT2);
   ASSERT_NE(f16.nir, nullptr);
   EXPECT_EQ(count_alu(f16.nir, nir_op_f16dot2_fadd), 32u);
   EXPECT_EQ(count_alu(f16.nir, nir_op_ffma), 0u);
}

TEST(mma, movmatrix_transposes_with_two_shuffles)
{
   Shader s(entry_src(kDemoParams, "movmatrix.sync.aligned.m8n8.trans.b16 %r1, %r0;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 2u);
}

TEST(mma, m16n8k8_f16)
{
   Shader s(entry_src(kDemoParams, "mma.sync.aligned.m16n8k8.row.col.f16.f16.f16.f16 {%r0, %r1}, {%r2, %r3}, "
                                   "{%r6}, {%r8, %r9};\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 32u);
}

TEST(mma, wmma_m16n16k16_is_two_mma)
{
   Shader s(entry_src(kDemoParams, "wmma.mma.sync.aligned.row.col.m16n16k16.f16.f16 {%r0, %r1, %r2, %r3}, "
                                   "{%r4, %r5, %r6, %r7, %r8, %r9, %r10, %r11}, "
                                   "{%r12, %r13, %r14, %r15, %r16, %r17, %r18, %r19}, {%r20, %r21, %r22, %r23};\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ffma), 128u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 64u);
}

TEST(mma, ldmatrix_x4_and_trans)
{
   Shader s(entry_src(kDemoParams, "ldmatrix.sync.aligned.m8n8.x4.shared.b16 {%r0, %r1, %r2, %r3}, [%r10];\n"
                                   "ldmatrix.sync.aligned.m8n8.x2.trans.shared.b16 {%r4, %r5}, [%r10+16];\n"
                                   "ldmatrix.sync.aligned.m8n8.x1.shared.b16 %r6, [%r10];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_shuffle), 9u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_shared), 9u);
}

TEST(mem, cp_async_is_a_synchronous_copy)
{
   Shader s(entry_src(kDemoParams, "cp.async.cg.shared.global [%r0], [%rd0], 16, %r1;\n"
                                   "cp.async.ca.shared.global [%r0+16], [%rd0+16], 8;\ncp.async.commit_group;\n"
                                   "cp.async.wait_group 0;\nbar.warp.sync -1;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_global), 2u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_store_shared), 2u);
}

static nir_def *
test_byte_perm(nir_builder *b, nir_def *hi, nir_def *lo, nir_def *sel)
{
   return nir_ixor(b, hi, lo);
}

TEST(alu, prmt_generic_and_byte_perm)
{
   struct {
      const char *body;
      uint32_t expected;
   } cases[] = {
      {"prmt.b32 %r0, 0x44332211, 0x88776655, 0x4431;", 0x55554422u},
      {"prmt.b32 %r0, 0x44332211, 0x88776655, 0x3424;", 0x44553355u},
      {"prmt.b32 %r0, 0x44332211, 0x88776655, 0xff80;", 0xffff0011u},
   };
   for (auto &c : cases) {
      Shader s(entry_src(kDemoParams, (std::string(c.body) + "\nst.global.b32 [%rd0], %r0;\nret;").c_str()));
      ASSERT_NE(s.nir, nullptr) << c.body;
      uint32_t v = 0;
      ASSERT_TRUE(folded_global_store(s.nir, &v)) << c.body;
      EXPECT_EQ(v, c.expected) << c.body;
   }
   Shader hw(entry_src(kDemoParams, "prmt.b32 %r0, %r1, %r2, 0x4431;\nprmt.b32 %r3, %r1, %r2, 0x8431;\nret;"), "k", 0,
             test_byte_perm);
   ASSERT_NE(hw.nir, nullptr);
   EXPECT_EQ(count_alu(hw.nir, nir_op_ixor), 1u);
}

TEST(alu, dp2a_dp4a)
{
   struct {
      const char *body;
      uint32_t expected;
   } cases[] = {
      {"dp2a.lo.u32.u32 %r0, 0x00030002, 0x00000405, 10;", 10u + 2 * 5 + 3 * 4},
      {"dp2a.hi.s32.s32 %r0, 0xfffe0002, 0xfe030000, 0;", (uint32_t)(2 * 3 + (-2) * (-2))},
      {"dp4a.u32.u32 %r0, 0x01020304, 0x01010101, 0;", 10u},
      {"dp4a.s32.u32 %r0, 0xff020304, 0x01010101, 0;", (uint32_t)(-1 + 2 + 3 + 4)},
   };
   for (auto &c : cases) {
      Shader s(entry_src(kDemoParams, (std::string(c.body) + "\nst.global.b32 [%rd0], %r0;\nret;").c_str()));
      ASSERT_NE(s.nir, nullptr) << c.body;
      uint32_t v = 0;
      ASSERT_TRUE(folded_global_store(s.nir, &v)) << c.body;
      EXPECT_EQ(v, c.expected) << c.body;
   }
   Shader hw(entry_src(kDemoParams, "dp4a.u32.u32 %r0, %r1, %r2, %r3;\ndp2a.lo.s32.s32 %r4, %r1, %r2, %r3;\nret;"), "k",
             PTX_HW_DOT4_8BIT | PTX_HW_DOT2_16BIT);
   ASSERT_NE(hw.nir, nullptr);
   EXPECT_EQ(count_alu(hw.nir, nir_op_udot_4x8_uadd), 1u);
   EXPECT_EQ(count_alu(hw.nir, nir_op_sdot_2x16_iadd), 1u);
}

TEST(alu, bfe_and_bfi)
{
   Shader s(entry_src(kDemoParams, "bfe.u32 %r1, %r0, 4, 8;\nbfe.s32 %r2, %r0, %r3, %r4;\n"
                                   "bfi.b32 %r5, %r0, %r1, 8, 16;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_ubfe), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_ibfe), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_bitfield_insert), 1u);
}

TEST(parser, scoped_plain_named_registers)
{
   Shader s(entry_src(kDemoParams, "{.reg .f16 low;\ncvt.rn.f16.f32 low, %f1;\nmov.b32 %r1, {low,low};}\n"
                                   "{.reg.b32 f, C;\n.reg.b16 h;\nmov.b16 h, %rs1;\ncvt.f32.f16 f, h;\n"
                                   "mov.b32 C, 0x3fb8aa3bU;\nmul.f32 f, f, C;\nmov.b32 %r2, f;}\n"
                                   "{.reg.b32 f;\nmov.b32 f, 7;\nmov.b32 %r3, f;}\nret;"));
   ASSERT_NE(s.nir, nullptr);
}

TEST(alu, set_produces_mask_or_one)
{
   Shader s(entry_src(kDemoParams, "set.eq.f16.f16 %rs2, %rs0, %rs1;\nset.lt.u32.f32 %r1, %f0, %f1;\n"
                                   "set.gt.f32.s32 %f2, %r0, %r2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_bcsel), 3u);
}

TEST(tex, tld4_is_a_gather)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\n"
                                   "tld4.g.2d.v4.f32.f32 {%f0,%f1,%f2,%f3}, [%rd0, {%f4,%f5}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_tex_instr *tex = find_tex(s.nir);
   ASSERT_NE(tex, nullptr);
   EXPECT_EQ(tex->op, nir_texop_tg4);
   EXPECT_EQ(tex->component, 1u);
}

/* An unformatted store writes its 8 bytes across texels of the raw view: one store per texel
 * for each possible texel size (8 + 4 + 2 + 1); an unformatted load converts the texel. */
TEST(surf, unformatted_b16_store_writes_raw_texels)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\n"
                                   "sust.b.2d.v4.b16.zero [%rd0, {%r0,%r1}], {%rs0,%rs1,%rs2,%rs3};\n"
                                   "suld.b.2d.v4.b16.zero {%rs4,%rs5,%rs6,%rs7}, [%rd0, {%r0,%r1}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_store), 15u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_load), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_ptx_surface_raw_handle), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f32), 0u);
   EXPECT_EQ(count_alu(s.nir, nir_op_f2f16_rtne), 1u);
}

TEST(parser, maxntid_is_recorded)
{
   std::string src = std::string(kHeader) + ".visible .entry k()\n.maxntid 128, 2, 1\n.minnctapersm 4\n{\nret;\n}\n"
                     ".visible .entry j()\n{\nret;\n}\n";
   Module m(src);
   ASSERT_NE(m.mod, nullptr);
   uint32_t t[3] = {0, 0, 0};
   EXPECT_TRUE(ptx_entry_max_threads(m.mod, 0, t));
   EXPECT_EQ(t[0], 128u);
   EXPECT_EQ(t[1], 2u);
   EXPECT_EQ(t[2], 1u);
   EXPECT_FALSE(ptx_entry_max_threads(m.mod, 1, t));
}

TEST(parser, debug_sections_are_skipped)
{
   std::string src = std::string(kHeader) + ".visible .entry k()\n{\nret;\n}\n"
                     ".section .debug_str\n{\n$L__info_string0:\n.b8 0x4e, 0x56, 0\n$L__info_string1:\n.b8 0\n}\n"
                     ".section .debug_abbrev\n{\n.b8 1, 17\n}\n";
   Module m(src);
   ASSERT_NE(m.mod, nullptr);
   EXPECT_EQ(ptx_module_num_entries(m.mod), 1u);
}

TEST(parser, global_initializers)
{
   std::string src = std::string(kHeader) + ".global .align 2 .u16 HALF_ONE_HEX = 15360;\n"
                     ".global .align 4 .f32 NEG = -1.5;\n.global .align 4 .b32 ARR[3] = {1, 2, 3};\n"
                     ".visible .entry k()\n{\nret;\n}\n";
   Shader s(src);
   ASSERT_NE(s.nir, nullptr);
}

TEST(tex, integer_coords_use_txf)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\n"
                                   "tex.base.2d.v4.f32.s32 {%f0,%f1,%f2,%f3}, [%rd0, {%r0,%r1}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_tex_instr *tex = find_tex(s.nir);
   ASSERT_NE(tex, nullptr);
   EXPECT_EQ(tex->op, nir_texop_txf);
   EXPECT_LT(nir_tex_instr_src_index(tex, nir_tex_src_sampler_handle), 0);
}

namespace {

static const char kTexLine[] = "tex.level.2d.v4.f32.f32 {%f1, %f2, %f3, %f4}, [%rd2, {%f5, %f6}], %f7;\n";
static const char kSustLine[] = "sust.p.2d.v4.b32.trap [%rd1, {%r1, %r2}], {%r3, %r4, %r5, %r6};\n";

} // namespace

TEST(tex, level_2d)
{
   Shader s(entry_src("", (std::string(kTexLine) + "ret;").c_str()));
   ASSERT_NE(s.nir, nullptr);
   nir_tex_instr *tex = find_tex(s.nir);
   ASSERT_NE(tex, nullptr);
   EXPECT_EQ(tex->op, nir_texop_txl);
   EXPECT_EQ(tex->sampler_dim, GLSL_SAMPLER_DIM_2D);
   EXPECT_EQ(tex->coord_components, 2u);
   int th = nir_tex_instr_src_index(tex, nir_tex_src_texture_handle);
   ASSERT_GE(th, 0);
   EXPECT_EQ(tex->src[th].src.ssa->bit_size, 64u);
   EXPECT_GE(nir_tex_instr_src_index(tex, nir_tex_src_sampler_handle), 0);
   EXPECT_GE(nir_tex_instr_src_index(tex, nir_tex_src_lod), 0);
   EXPECT_TRUE(tex->texture_non_uniform);
   EXPECT_TRUE(tex->sampler_non_uniform);
}

TEST(tex, no_level_uses_lod0)
{
   Shader s(entry_src("", "tex.2d.v4.f32.f32 {%f1, %f2, %f3, %f4}, [%rd2, {%f5, %f6}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_tex_instr *tex = find_tex(s.nir);
   ASSERT_NE(tex, nullptr);
   EXPECT_EQ(tex->op, nir_texop_txl);
   int lod = nir_tex_instr_src_index(tex, nir_tex_src_lod);
   ASSERT_GE(lod, 0);
   ASSERT_TRUE(nir_src_is_const(tex->src[lod].src));
   EXPECT_EQ(nir_src_as_float(tex->src[lod].src), 0.0f);
}

TEST(tex, array_2d)
{
   Shader s(entry_src("", "tex.a2d.v4.f32.f32 {%f1, %f2, %f3, %f4}, [%rd2, {%r0, %f5, %f6, %f7}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_tex_instr *tex = find_tex(s.nir);
   ASSERT_NE(tex, nullptr);
   EXPECT_TRUE(tex->is_array);
   EXPECT_EQ(tex->coord_components, 3u);
}

TEST(tex, f16_coords_rejected)
{
   Shader s(entry_src("", "tex.2d.v4.f32.f16 {%f1, %f2, %f3, %f4}, [%rd2, {%rs1, %rs2}];\nret;"));
   EXPECT_EQ(s.nir, nullptr);
}

TEST(surf, sust_p_2d)
{
   Shader s(entry_src("", (std::string(kSustLine) + "ret;").c_str()));
   ASSERT_NE(s.nir, nullptr);
   nir_intrinsic_instr *st = find_intrinsic(s.nir, nir_intrinsic_bindless_image_store);
   ASSERT_NE(st, nullptr);
   EXPECT_EQ(nir_intrinsic_image_dim(st), GLSL_SAMPLER_DIM_2D);
   EXPECT_EQ(st->src[0].ssa->bit_size, 64u);
   EXPECT_EQ(st->src[3].ssa->num_components, 4u);
   EXPECT_TRUE(nir_intrinsic_access(st) & ACCESS_NON_UNIFORM);
}

TEST(surf, suld_p_2d)
{
   Shader s(entry_src("", "suld.p.2d.v4.b32.trap {%r1, %r2, %r3, %r4}, [%rd1, {%r5, %r6}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   nir_intrinsic_instr *ld = find_intrinsic(s.nir, nir_intrinsic_bindless_image_load);
   ASSERT_NE(ld, nullptr);
   EXPECT_EQ(ld->num_components, 4u);
}

TEST(surf, scalar_and_v2_formatted)
{
   Shader s(entry_src(kDemoParams, "ld.param.u64 %rd0, [k_param_0];\nsust.p.2d.b32.zero [%rd0, {%r0,%r1}], {%f1};\n"
                                   "suld.p.2d.v2.b32.zero {%f2, %f3}, [%rd0, {%r0,%r1}];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_store), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_load), 1u);
}

TEST(surf, sust_b8_writes_raw_texels)
{
   Shader s(entry_src("", "sust.b.2d.v4.b8.trap [%rd1, {%r1, %r2}], {%r3, %r4, %r5, %r6};\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_store), 7u);
}

TEST(tex, full_demo_entry)
{
   Shader s(kDemoPtx, "add_frog_to_image");
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_tex(s.nir), 1u);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_bindless_image_store), 1u);
   unsigned ifs, loops;
   count_structure(s.nir, &ifs, &loops);
   EXPECT_EQ(ifs, 1u);
}

TEST(fatbin, raw_text_with_nul_terminator)
{
   const char src[] = ".version 8.0\n.target sm_80\n";
   Extracted r = extract(src, sizeof(src));
   EXPECT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, std::string(src));
}

TEST(parser, ptr_align_does_not_change_layout)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".visible .entry k(.param .u32 n, .param .u64 .ptr .global .align 1 p)\n{\nret;\n}\n");
   ASSERT_NE(m.mod, nullptr);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 1)->offset, 8u);
   EXPECT_EQ(ptx_entry_param(m.mod, 0, 1)->align, 8u);
}

TEST(parser, launch_bounds_directives_skipped)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".visible .entry k()\n.maxntid 256, 1, 1\n.minnctapersm 2\n{\nret;\n}\n");
   ASSERT_NE(m.mod, nullptr);
   EXPECT_EQ(ptx_module_num_entries(m.mod), 1u);
}

TEST(parser, extern_shared_unsized_is_dynamic)
{
   Module m(".version 8.0\n.target sm_80\n.address_size 64\n"
            ".extern .shared .align 16 .b8 smem[];\n"
            ".visible .entry k()\n{\n.shared .align 4 .b8 a[8];\nret;\n}\n");
   ASSERT_NE(m.mod, nullptr);
   ASSERT_EQ(m.mod->num_globals, 1u);
   EXPECT_EQ(m.mod->globals[0].array_len, 0u);
   EXPECT_EQ(m.mod->globals[0].offset, 0u);
   EXPECT_EQ(m.mod->entries[0].shared_size, 8u);
}

TEST(to_nir, decimal_float_literal_is_converted)
{
   Shader s(entry_src("", "mov.f32 %f1, 1.5;\nadd.f64 %fd1, %fd2, 1.5;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   bool saw32 = false, saw64 = false;
   nir_foreach_block(block, nir_shader_get_entrypoint(s.nir)) {
      nir_foreach_instr(instr, block) {
         if (instr->type != nir_instr_type_load_const)
            continue;
         nir_load_const_instr *lc = nir_instr_as_load_const(instr);
         if (lc->def.bit_size == 32 && lc->value[0].u32 == 0x3FC00000u)
            saw32 = true;
         if (lc->def.bit_size == 64 && lc->value[0].u64 == 0x3FF8000000000000ull)
            saw64 = true;
      }
   }
   EXPECT_TRUE(saw32);
   EXPECT_TRUE(saw64);
}

TEST(alu, shift_amount_clamps)
{
   Shader s(entry_src("", "shl.b32 %r1, %r2, %r3;\nshr.s32 %r4, %r2, %r3;\nshr.u32 %r5, %r2, %r3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_bcsel), 3u);
   EXPECT_EQ(count_alu(s.nir, nir_op_uge), 3u);
}

TEST(alu, setp_ne_is_ordered)
{
   Shader s(entry_src("", "setp.ne.f32 %p1, %f1, %f2;\nsetp.neu.f32 %p2, %f1, %f2;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_fneo), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_fneu), 1u);
}

TEST(alu, int_sat_add_sub)
{
   Shader s(entry_src("", "add.sat.s32 %r1, %r2, %r3;\nsub.sat.s32 %r4, %r2, %r3;\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_iadd_sat), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_isub_sat), 1u);
   EXPECT_EQ(count_alu(s.nir, nir_op_iadd), 0u);
}

TEST(mem, signed_load_sign_extends_to_register)
{
   Shader s(entry_src("", "ld.global.s32 %rd1, [%rd2];\nld.global.s8 %rd3, [%rd2];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_alu(s.nir, nir_op_i2i64), 2u);
   EXPECT_EQ(count_alu(s.nir, nir_op_u2u64), 0u);
}

TEST(to_nir, vector_param_loads)
{
   Shader s(entry_src(".param .align 8 .b8 p[16], .param .v2 .f32 q",
                      "ld.param.v2.u32 {%r1, %r2}, [p+8];\nld.param.v2.f32 {%f1, %f2}, [q];\nret;"));
   ASSERT_NE(s.nir, nullptr);
   EXPECT_EQ(count_intrinsics(s.nir, nir_intrinsic_load_deref), 2u);
   nir_intrinsic_instr *ld = find_intrinsic(s.nir, nir_intrinsic_load_deref);
   ASSERT_NE(ld, nullptr);
   EXPECT_EQ(ld->num_components, 2u);
}
