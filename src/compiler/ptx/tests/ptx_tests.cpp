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

TEST(fatbin, raw_text_with_nul_terminator)
{
   const char src[] = ".version 8.0\n.target sm_80\n";
   Extracted r = extract(src, sizeof(src));
   EXPECT_EQ(r.status, PTX_FATBIN_OK);
   EXPECT_EQ(r.text, std::string(src));
}
