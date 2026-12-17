/*
 * Copyright © 2026 Passengera s.r.o.
 * SPDX-License-Identifier: MIT
 */

#include <gtest/gtest.h>

#include "crocus_program_cache_size.h"

/* Size of the program cache BO after a compaction: grow while the live
 * assembly and the new one take more than half of it, shrink while they
 * fit in a quarter, never below 16 KiB.
 */
TEST(crocus_program_cache_size, keeps_the_minimum)
{
   EXPECT_EQ(crocus_program_cache_next_size(16384, 0, 64), 16384u);
}

TEST(crocus_program_cache_size, grows_over_half)
{
   EXPECT_EQ(crocus_program_cache_next_size(16384, 9000, 64), 32768u);
}

TEST(crocus_program_cache_size, shrinks_to_the_minimum)
{
   EXPECT_EQ(crocus_program_cache_next_size(262144, 4000, 64), 16384u);
}

TEST(crocus_program_cache_size, shrinks_while_a_quarter_fits)
{
   EXPECT_EQ(crocus_program_cache_next_size(262144, 40000, 64), 131072u);
}

TEST(crocus_program_cache_size, keeps_between_quarter_and_half)
{
   EXPECT_EQ(crocus_program_cache_next_size(65536, 20000, 64), 65536u);
}

TEST(crocus_program_cache_size, at_least_twice_the_needed_space)
{
   for (uint32_t size = 16384; size <= (1u << 26); size *= 2) {
      for (uint32_t live = 0; live < (1u << 24); live = live * 3 + 4096) {
         for (uint32_t need : {64u, 4096u, 65536u}) {
            uint32_t next = crocus_program_cache_next_size(size, live, need);
            EXPECT_GE(next, 16384u);
            EXPECT_GE((uint64_t)next, 2ull * (live + need));
         }
      }
   }
}

/* An upload never moves offsets: a full BO grows, keeping them; doubling
 * until the used part and the new assembly fit.
 */
TEST(crocus_program_cache_grow_size, doubles_until_it_fits)
{
   EXPECT_EQ(crocus_program_cache_grow_size(16384, 16000, 512), 32768u);
   EXPECT_EQ(crocus_program_cache_grow_size(16384, 16000, 70000), 131072u);
   EXPECT_EQ(crocus_program_cache_grow_size(65536, 1000, 512), 65536u);
}

/* Compaction happens only at the safe point (start of a draw or a dispatch):
 * when it would shrink the BO or when more than half of it is dead.
 */
TEST(crocus_program_cache_should_compact, empty_minimum_cache)
{
   EXPECT_FALSE(crocus_program_cache_should_compact(16384, 0, 0));
}

TEST(crocus_program_cache_should_compact, when_it_would_shrink)
{
   EXPECT_TRUE(crocus_program_cache_should_compact(262144, 4000, 200000));
}

TEST(crocus_program_cache_should_compact, not_while_dead_is_at_most_half)
{
   EXPECT_FALSE(crocus_program_cache_should_compact(65536, 20000, 40000));
}

TEST(crocus_program_cache_should_compact, when_over_half_is_dead)
{
   EXPECT_TRUE(crocus_program_cache_should_compact(65536, 20000, 60000));
}

/* A size that does not fit 32 bits is reported as 0, not wrapped, and is
 * no reason to compact.
 */
TEST(crocus_program_cache_next_size, too_big)
{
   EXPECT_EQ(crocus_program_cache_next_size(1u << 31, 1u << 30, 0), 1u << 31);
   EXPECT_EQ(crocus_program_cache_next_size(1u << 31, (1u << 30) + 64, 0), 0u);
}

TEST(crocus_program_cache_grow_size, too_big)
{
   EXPECT_EQ(crocus_program_cache_grow_size(1u << 30, 1u << 30, 64), 1u << 31);
   EXPECT_EQ(crocus_program_cache_grow_size(1u << 31, 1u << 31, 64), 0u);
   /* UINT32_MAX bytes of assembly, aligned to 64 */
   EXPECT_EQ(crocus_program_cache_grow_size(16384, 64, 1ull << 32), 0u);
}

TEST(crocus_program_cache_should_compact, not_when_too_big)
{
   EXPECT_FALSE(crocus_program_cache_should_compact(1u << 31, (1u << 30) + 64,
                                                    (1u << 30) + 64));
}
