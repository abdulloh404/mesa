/*
 * Copyright © 2026 Mesa contributors
 * SPDX-License-Identifier: MIT
 */

#include <stdlib.h>
#include <string.h>

#ifdef HAVE_ZSTD
#include <zstd.h>
#endif
#ifdef HAVE_LZ4
#include <lz4.h>
#endif

#include "util/macros.h"

#include "ptx_private.h"

#define ELF64_EI_CLASS      4
#define ELF64_EI_DATA       5
#define ELF64_E_SHOFF       0x28
#define ELF64_E_SHENTSIZE   0x3a
#define ELF64_E_SHNUM       0x3c
#define ELF64_E_SHSTRNDX    0x3e
#define ELF64_EHDR_SIZE     64
#define ELF64_SH_NAME       0x00
#define ELF64_SH_OFFSET     0x18
#define ELF64_SH_SIZE       0x20
#define ELF64_SHDR_SIZE     64
#define ELFCLASS64          2
#define ELFDATA2LSB         1

#define FATBIN_HEADER_SIZE          6
#define FATBIN_BODY_SIZE            8
#define FATBIN_HEADER_MIN           16
#define FATBIN_OBJ_KIND             0
#define FATBIN_OBJ_HEADER_SIZE      4
#define FATBIN_OBJ_SIZE             8
#define FATBIN_OBJ_PAYLOAD_SIZE     16
#define FATBIN_OBJ_SM               28
#define FATBIN_OBJ_FLAGS            40
#define FATBIN_OBJ_UNCOMPRESSED     56
#define FATBIN_OBJ_HEADER_MIN       64

struct fatbin_object {
   const uint8_t *data;
   uint64_t size;
   uint32_t payload_size;
   uint32_t uncompressed_size;
   uint32_t sm;
   uint32_t flags;
};

static uint16_t
rd_u16(const uint8_t *p)
{
   uint16_t v;
   memcpy(&v, p, sizeof(v));
   return v;
}

static uint32_t
rd_u32(const uint8_t *p)
{
   uint32_t v;
   memcpy(&v, p, sizeof(v));
   return v;
}

static uint64_t
rd_u64(const uint8_t *p)
{
   uint64_t v;
   memcpy(&v, p, sizeof(v));
   return v;
}

static bool
looks_like_ptx_text(const uint8_t *data, size_t size)
{
   size_t i = 0;
   while (i < size && (data[i] == ' ' || data[i] == '\t' || data[i] == '\r' || data[i] == '\n'))
      i++;
   if (i + 2 <= size && data[i] == '/' && data[i + 1] == '/')
      return true;
   return i + 8 <= size && memcmp(data + i, ".version", 8) == 0;
}

static enum ptx_fatbin_status
finish_text(char *text, size_t len, bool trim_newlines, char **out_text, size_t *out_len)
{
   while (len > 0 && (text[len - 1] == '\0' || (trim_newlines && text[len - 1] == '\n')))
      len--;
   text[len] = '\0';
   *out_text = text;
   *out_len = len;
   return PTX_FATBIN_OK;
}

static enum ptx_fatbin_status
copy_text(const uint8_t *data, size_t size, char **out_text, size_t *out_len)
{
   char *text = malloc(size + 1);
   if (!text)
      return PTX_FATBIN_OUT_OF_MEMORY;
   memcpy(text, data, size);
   return finish_text(text, size, false, out_text, out_len);
}

static enum ptx_fatbin_status
extract_cubin_ptx(const uint8_t *data, size_t size, char **out_text, size_t *out_len)
{
   if (data[ELF64_EI_CLASS] != ELFCLASS64 || data[ELF64_EI_DATA] != ELFDATA2LSB)
      return PTX_FATBIN_NO_PTX;
   const uint64_t shoff = rd_u64(data + ELF64_E_SHOFF);
   const uint16_t shentsize = rd_u16(data + ELF64_E_SHENTSIZE);
   const uint16_t shnum = rd_u16(data + ELF64_E_SHNUM);
   const uint16_t shstrndx = rd_u16(data + ELF64_E_SHSTRNDX);
   if (shentsize < ELF64_SHDR_SIZE || shnum == 0 || shstrndx >= shnum || shoff > size ||
       (uint64_t)shnum * shentsize > size - shoff)
      return PTX_FATBIN_CORRUPT;

   const uint8_t *shstr_hdr = data + shoff + (uint64_t)shstrndx * shentsize;
   const uint64_t shstr_off = rd_u64(shstr_hdr + ELF64_SH_OFFSET);
   const uint64_t shstr_size = rd_u64(shstr_hdr + ELF64_SH_SIZE);
   if (shstr_off > size || shstr_size > size - shstr_off)
      return PTX_FATBIN_CORRUPT;

   for (uint16_t i = 0; i < shnum; i++) {
      const uint8_t *sh = data + shoff + (uint64_t)i * shentsize;
      const uint32_t name_off = rd_u32(sh + ELF64_SH_NAME);
      if (name_off >= shstr_size)
         continue;
      const char *name = (const char *)data + shstr_off + name_off;
      size_t max_name = shstr_size - name_off;
      if (strnlen(name, max_name) == max_name || strcmp(name, ".nv_debug_ptx_txt") != 0)
         continue;
      const uint64_t off = rd_u64(sh + ELF64_SH_OFFSET);
      const uint64_t len = rd_u64(sh + ELF64_SH_SIZE);
      if (off > size || len > size - off)
         return PTX_FATBIN_CORRUPT;
      char *text = malloc(len + 1);
      if (!text)
         return PTX_FATBIN_OUT_OF_MEMORY;
      /* The section holds one NUL-terminated string per source line. */
      for (uint64_t j = 0; j < len; j++)
         text[j] = data[off + j] ? (char)data[off + j] : '\n';
      return finish_text(text, len, true, out_text, out_len);
   }
   return PTX_FATBIN_NO_PTX;
}

static enum ptx_fatbin_status
decompress(const struct fatbin_object *obj, char **out_text, size_t *out_len)
{
   if (obj->payload_size > obj->size || obj->uncompressed_size > INT32_MAX)
      return PTX_FATBIN_CORRUPT;
   char *text = malloc((size_t)obj->uncompressed_size + 1);
   if (!text)
      return PTX_FATBIN_OUT_OF_MEMORY;

   size_t n;
   if (obj->flags & PTX_FATBIN_FLAG_ZSTD) {
#ifdef HAVE_ZSTD
      n = ZSTD_decompress(text, obj->uncompressed_size, obj->data, obj->payload_size);
      if (ZSTD_isError(n)) {
         free(text);
         return PTX_FATBIN_CORRUPT;
      }
#else
      free(text);
      return PTX_FATBIN_UNSUPPORTED_COMPRESSION;
#endif
   } else {
#ifdef HAVE_LZ4
      int r = LZ4_decompress_safe((const char *)obj->data, text, obj->payload_size, obj->uncompressed_size);
      if (r < 0) {
         free(text);
         return PTX_FATBIN_CORRUPT;
      }
      n = r;
#else
      free(text);
      return PTX_FATBIN_UNSUPPORTED_COMPRESSION;
#endif
   }
   return finish_text(text, n, false, out_text, out_len);
}

const char *
ptx_fatbin_status_string(enum ptx_fatbin_status status)
{
   switch (status) {
   case PTX_FATBIN_OK:
      return "ok";
   case PTX_FATBIN_NOT_FATBIN:
      return "not a fatbin";
   case PTX_FATBIN_NO_PTX:
      return "no PTX object in fatbin";
   case PTX_FATBIN_UNSUPPORTED_COMPRESSION:
      return "unsupported fatbin compression";
   case PTX_FATBIN_CORRUPT:
      return "corrupt fatbin";
   case PTX_FATBIN_OUT_OF_MEMORY:
      return "out of memory";
   }
   return "unknown";
}

enum ptx_fatbin_status
ptx_fatbin_extract(const void *vdata, size_t size, char **out_text, size_t *out_len, uint32_t *out_sm)
{
   const uint8_t *data = vdata;

   *out_text = NULL;
   *out_len = 0;
   *out_sm = 0;

   if (looks_like_ptx_text(data, size))
      return copy_text(data, size, out_text, out_len);

   if (size >= ELF64_EHDR_SIZE && memcmp(data, "\x7f" "ELF", 4) == 0)
      return extract_cubin_ptx(data, size, out_text, out_len);

   if (size < FATBIN_HEADER_MIN || rd_u32(data) != PTX_FATBIN_MAGIC)
      return PTX_FATBIN_NOT_FATBIN;

   const uint16_t header_size = rd_u16(data + FATBIN_HEADER_SIZE);
   const uint64_t body_size = rd_u64(data + FATBIN_BODY_SIZE);
   if (header_size < FATBIN_HEADER_MIN || header_size > size || body_size > size - header_size)
      return PTX_FATBIN_CORRUPT;

   const uint8_t *ptr = data + header_size;
   const uint8_t *end = ptr + body_size;
   struct fatbin_object best = {0};

   while (ptr < end) {
      if ((size_t)(end - ptr) < FATBIN_OBJ_HEADER_MIN)
         return PTX_FATBIN_CORRUPT;

      const uint16_t kind = rd_u16(ptr + FATBIN_OBJ_KIND);
      const uint32_t obj_header_size = rd_u32(ptr + FATBIN_OBJ_HEADER_SIZE);
      const uint64_t obj_size = rd_u64(ptr + FATBIN_OBJ_SIZE);
      if (obj_header_size < FATBIN_OBJ_HEADER_MIN || obj_header_size > (size_t)(end - ptr) ||
          obj_size > (size_t)(end - ptr) - obj_header_size)
         return PTX_FATBIN_CORRUPT;

      const uint32_t sm = rd_u32(ptr + FATBIN_OBJ_SM);
      if (kind == PTX_FATBIN_KIND_PTX && (!best.data || sm > best.sm)) {
         best.data = ptr + obj_header_size;
         best.size = obj_size;
         best.payload_size = rd_u32(ptr + FATBIN_OBJ_PAYLOAD_SIZE);
         best.uncompressed_size = rd_u32(ptr + FATBIN_OBJ_UNCOMPRESSED);
         best.sm = sm;
         best.flags = rd_u32(ptr + FATBIN_OBJ_FLAGS);
      }

      ptr += obj_header_size + obj_size;
   }

   if (!best.data)
      return PTX_FATBIN_NO_PTX;

   *out_sm = best.sm;

   if (best.flags & (PTX_FATBIN_FLAG_LZ4 | PTX_FATBIN_FLAG_ZSTD))
      return decompress(&best, out_text, out_len);

   size_t len = best.payload_size ? MIN2((size_t)best.payload_size, (size_t)best.size) : (size_t)best.size;
   return copy_text(best.data, len, out_text, out_len);
}
