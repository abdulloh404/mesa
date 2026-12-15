/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef CTN_ASSERT_H
#define CTN_ASSERT_H

#ifdef NDEBUG
#define assert_msg(expr, message)
#else
#define assert_msg(expr, message)                                                                                          \
   do {                                                                                                                \
      if (!(expr))                                                                                                     \
         printf(message);                                                                                              \
   } while (false)
#endif

#define assert(expr) assert_msg(expr, "Assertion failed!")

#define static_assert(expr, msg)

#endif
