/*
 * Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include <gtest/gtest.h>

#include "test_common.h"

#define ANV_C_TEST(S, N, C) extern "C" void C(void); TEST(S, N) { C(); }

ANV_C_TEST(AnvBoHeap, Alignment, anv_bo_heap_alignment_test);
ANV_C_TEST(AnvBoHeap, BestFit, anv_bo_heap_best_fit_test);
ANV_C_TEST(AnvBoHeap, Coalesce, anv_bo_heap_coalesce_test);
ANV_C_TEST(AnvBoHeap, AlignedFallback, anv_bo_heap_aligned_fallback_test);
ANV_C_TEST(AnvBoHeap, ParentAllocFailure, anv_bo_heap_parent_alloc_failure_test);
ANV_C_TEST(AnvBoHeap, Random, anv_bo_heap_random_test);

extern "C" void FAIL_IN_GTEST(const char *file_path, unsigned line_number, const char *msg) {
   GTEST_FAIL_AT(file_path, line_number) << msg;
}
