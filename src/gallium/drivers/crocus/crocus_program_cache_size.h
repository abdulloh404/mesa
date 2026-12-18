/*
 * Copyright © 2026 Passengera s.r.o.
 * SPDX-License-Identifier: MIT
 */

#ifndef CROCUS_PROGRAM_CACHE_SIZE_H
#define CROCUS_PROGRAM_CACHE_SIZE_H

#include <stdbool.h>
#include <stdint.h>

/** Smallest size of the program cache BO. */
#define CROCUS_PROGRAM_CACHE_MIN_SIZE 16384u

/**
 * Size of the program cache BO after a compaction, from its current size,
 * the live assembly (\p live bytes, 64-byte aligned) and the assembly about
 * to be added (\p need bytes).
 *
 * Doubles while live + need take more than half of it and halves while
 * they fit in a quarter, never below CROCUS_PROGRAM_CACHE_MIN_SIZE.  After
 * a compaction the BO is 25-50 % full, so at least half of it is appended
 * before the next one: copying stays amortized O(1) per appended byte, and
 * the BO stays within about four times the live assembly.
 */
static inline uint32_t
crocus_program_cache_next_size(uint32_t size, uint32_t live, uint32_t need)
{
   const uint64_t used = (uint64_t)live + need;
   uint64_t next = size < CROCUS_PROGRAM_CACHE_MIN_SIZE ?
                   CROCUS_PROGRAM_CACHE_MIN_SIZE : size;

   while (used > next / 2)
      next *= 2;
   while (next > CROCUS_PROGRAM_CACHE_MIN_SIZE && used <= next / 4)
      next /= 2;

   return (uint32_t)next;
}

/**
 * Size of the program cache BO when an upload finds it full: doubled until
 * the used part (\p used bytes, everything up to the append offset) and the
 * new assembly (\p need bytes) fit.  An upload copies the BO keeping every
 * offset - offsets handed out (blorp keeps several in one operation) stay
 * valid; only a compaction moves them.
 */
static inline uint32_t
crocus_program_cache_grow_size(uint32_t size, uint32_t used, uint32_t need)
{
   uint64_t next = size;
   while ((uint64_t)used + need > next)
      next *= 2;
   return (uint32_t)next;
}

/**
 * Whether to compact at a safe point (the start of a draw or a dispatch,
 * before any shader is looked up): when the live assembly would fit a
 * smaller BO, or when more than half of the BO is dead (\p used bytes up to
 * the append offset, \p live of them live).
 */
static inline bool
crocus_program_cache_should_compact(uint32_t size, uint32_t live,
                                    uint32_t used)
{
   return crocus_program_cache_next_size(size, live, 0) < size ||
          used - live > size / 2;
}

#endif
