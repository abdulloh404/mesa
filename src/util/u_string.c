/*
 * Copyright 2022 Yonggang Luo
 * SPDX-License-Identifier: MIT
 *
 * String utils
 */

#include <errno.h>
#include <stdint.h>

#include "util/u_string.h"
#include "util/u_memory.h"

#if DETECT_OS_WINDOWS
#include <windows.h>
#endif

int
wstr_to_utf8(const wchar_t *src, char *dst, size_t dst_size)
{
   int ret = 0;

   if (dst_size == 0)
      return -ENOSPC;

#if DETECT_OS_WINDOWS
   if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, src, -1,
                            dst, (int)MIN2(dst_size, INT_MAX), NULL, NULL)) {
      ret = GetLastError() == ERROR_INSUFFICIENT_BUFFER ? -ENOSPC : -EINVAL;
   }
#elif DETECT_OS_LINUX
   /* Encoded by hand, as a UTF-8 locale is not guaranteed to be available.
    * See https://www.rfc-editor.org/rfc/rfc3629#section-3
    */
   STATIC_ASSERT(sizeof(wchar_t) == 4);
   size_t len = 0;
   for (; *src; src++) {
      uint32_t c = *src;
      if ((c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) {
         ret = -EINVAL;
         break;
      }

      const size_t n = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4;
      if (n >= dst_size - len) {
         ret = -ENOSPC;
         break;
      }

      /* Written from the last byte to the first, 6 bits at a time */
      static const uint8_t prefix[] = { 0x00, 0xc0, 0xe0, 0xf0 };
      for (size_t j = n - 1; j > 0; j--) {
         dst[len + j] = 0x80 | (c & 0x3f);
         c >>= 6;
      }
      dst[len] = prefix[n - 1] | c;
      len += n;
   }
   dst[len] = '\0';
#else
   (void)src;
   (void)dst;
   (void)dst_size;
   ret = -ENOSYS;
#endif

   if (ret != 0)
      dst[0] = '\0';
   return ret;
}

size_t
util_utf8_truncate_length(const char *str, size_t max_bytes)
{
   size_t len = strlen(str);
   if (len <= max_bytes)
      return len;

   len = max_bytes;
   while (len > 0 && ((unsigned char)str[len] & 0xc0) == 0x80)
      len--;
   return len;
}

#if DETECT_OS_WINDOWS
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

   if (wstr_to_utf8(wstr, multi_byte, multi_byte_length) != 0) {
      FREE(multi_byte);
      return NULL;
   }

   return multi_byte;
}
#endif
