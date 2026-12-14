/*
 * Copyright 2022 Yonggang Luo
 * SPDX-License-Identifier: MIT
 *
 * String utils
 */

#include "util/u_string.h"
#include "util/u_memory.h"

#if DETECT_OS_WINDOWS
#include <windows.h>

char *
strdup_wstr_utf8(const wchar_t *wstr)
{
   if (!wstr)
      return NULL;

   /* With cchWideChar == -1 the returned size includes the zero-terminator. */
   const int multi_byte_length =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wstr, -1, NULL, 0, NULL, NULL);
   if (multi_byte_length == 0)
      return NULL;

   char *multi_byte = MALLOC(multi_byte_length);
   if (!multi_byte)
      return NULL;

   if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wstr, -1, multi_byte,
                           multi_byte_length, NULL, NULL) == 0) {
      FREE(multi_byte);
      return NULL;
   }

   return multi_byte;
}

wchar_t *
strdup_utf8_wstr(const char *str)
{
   if (!str)
      return NULL;

   /* With cbMultiByte == -1 the returned size includes the zero-terminator. */
   const int wstr_length =
      MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str, -1, NULL, 0);
   if (wstr_length == 0)
      return NULL;

   wchar_t *wstr = MALLOC(wstr_length * sizeof(wchar_t));
   if (!wstr)
      return NULL;

   if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, str, -1, (LPWSTR) wstr,
                           wstr_length) == 0) {
      FREE(wstr);
      return NULL;
   }

   return wstr;
}

#endif
