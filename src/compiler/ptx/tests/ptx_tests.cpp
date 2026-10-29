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

} // namespace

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
