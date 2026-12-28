/*
 * Copyright 2020 Lag Free Games, LLC
 * All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sub license, and/or sell copies of the Software, and to
 * permit persons to whom the Software is furnished to do so, subject to
 * the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT.
 * IN NO EVENT SHALL VMWARE AND/OR ITS SUPPLIERS BE LIABLE FOR
 * ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
 * TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
 * SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
 */

#include "memstream.h"

#include <stdlib.h>
#include <string.h>

#include "util/os_file.h"

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

bool
u_memstream_open(struct u_memstream *mem, char **bufp, size_t *sizep)
{
#ifdef _GAMING_XBOX
   int err = tmpfile_s(&mem->f);
   if (err == 0) {
      *bufp = NULL;
      *sizep = 0;
   }
   mem->bufp = bufp;
   mem->sizep = sizep;

   return err == 0;
#elif defined(_WIN32)
   char path[2048];
   snprintf(path, sizeof(path), "%s/memstream_XXXXXX.tmp", os_get_temp_dir());

   /* These flags tell the operating system not to flush this file to disk and
    * to delete it automatically when the last handle is closed.
    */
   int fd = os_mkostemps(path, 4, _O_NOINHERIT | _O_TEMPORARY | _O_SHORT_LIVED);
   if (fd < 0)
      return NULL;

   FILE *f = _fdopen(fd, "w+b");
   if (f) {
      *bufp = NULL;
      *sizep = 0;

      mem->f = f;
      mem->bufp = bufp;
      mem->sizep = sizep;
   } else {
      os_close(fd);
   }

   return f != NULL;
#else
   FILE *const f = open_memstream(bufp, sizep);
   mem->f = f;
   return f != NULL;
#endif
}

#ifdef _WIN32
static void
u_memstream_update_buffer(struct u_memstream *mem)
{
   FILE *const f = mem->f;
   long size = ftell(f);
   if (size > 0) {
      /* reserve space for the null terminator as well */
      if (*mem->bufp == NULL || *mem->sizep < size + 1)
         *mem->bufp = realloc(*mem->bufp, size + 1);

      fseek(f, 0, SEEK_SET);
      fread(*mem->bufp, 1, size, f);
      (*mem->bufp)[size] = '\0';
   }
   *mem->sizep = size;
}
#endif /* _WIN32 */

void
u_memstream_close(struct u_memstream *mem)
{
   FILE *const f = mem->f;

#ifdef _WIN32
   u_memstream_update_buffer(mem);
#endif

   /* The backing file is temporary: closing the stream deletes it. */
   fclose(f);
}

int
u_memstream_flush(struct u_memstream *mem)
{
#ifndef _WIN32
   return fflush(mem->f);
#else
   u_memstream_update_buffer(mem);
   return 0;
#endif /* _WIN32 */
}
