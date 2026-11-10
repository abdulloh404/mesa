/* SPDX-License-Identifier: MIT */

#include <cstdio>
#include <cstring>
#include <string>
#include <gtest/gtest.h>

extern "C" {
#include "../codegen.h"
}

static void
check_disassembly(const uint32_t *words, size_t count, const char *expected)
{
   uint32_t instr[16] = {};
   ASSERT_LE(count, std::size(instr));
   memcpy(instr, words, count * sizeof(*words));

   FILE *fp = tmpfile();
   ASSERT_NE(fp, nullptr);
   ppir_disassemble_instr(instr, 0, fp);
   rewind(fp);

   std::string output;
   char buffer[256];
   while (fgets(buffer, sizeof(buffer), fp))
      output += buffer;
   EXPECT_EQ(ferror(fp), 0);
   fclose(fp);
   EXPECT_EQ(output, expected);
}

TEST(lima_pp_disasm, sum2add_pipeline)
{
   const uint32_t words[] = {0x00001023, 0x12abc540, 0x00000c81};
   check_disassembly(words, std::size(words),
                     "sum2add.v1 $1.x ^v0.xyyy ^uniform.zzzz, stop\n");
}

TEST(lima_pp_disasm, sum2add_modifiers)
{
   const uint32_t words[] = {0x00001023, 0x386f7e42, 0x0000049a};
   check_disassembly(words, std::size(words),
                     "sum2add.sat.v1 $3.yw -abs($2) -^const1.wzyx, stop\n");
}

TEST(lima_pp_disasm, sum3_stays_single_source)
{
   const uint32_t words[] = {0x00001023, 0x12abc540, 0x00000c01};
   check_disassembly(words, std::size(words),
                     "sum3.v1 $1.x ^v0.xyyy, stop\n");
}

TEST(lima_pp_disasm, sum4_stays_single_source)
{
   const uint32_t words[] = {0x00001023, 0x12abc540, 0x00000c41};
   check_disassembly(words, std::size(words),
                     "sum4.v1 $1.x ^v0.xyyy, stop\n");
}

TEST(lima_pp_disasm, sum2add_after_unaligned_fields)
{
   const uint32_t words[] = {
      0x02381687, 0x30003c20, 0x20002000, 0x802a7800,
      0x5000000a, 0x2044aaf1, 0x00000003,
   };
   check_disassembly(words, std::size(words),
                     "load.v $0.xy 0.xy, load.u 4, "
                     "mul.v0 ^uniform.xyyy $0.xyyy, "
                     "sum2add.v1 $1.x ^v0.xyyy ^uniform.zzzz\n");
}
