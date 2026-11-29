/*
 * Copyright 2026 Sercan Firat, Nivogli
 * SPDX-License-Identifier: MIT
 *
 * Pure C11 macOS 26.0+ MTLB v2.8 (.metallib) container writer.
 */

#include "kk_air_metallib.h"
#include "kk_air_types.h"

#include <CommonCrypto/CommonDigest.h>
#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

struct __attribute__((packed)) kk_mtlb_header_raw {
   char     magic[4];
   uint16_t platform;
   uint16_t format_major;
   uint16_t format_minor;
   uint8_t  library_type;
   uint8_t  target_os;
   uint16_t os_major;
   uint16_t os_minor;
   uint64_t file_size;
   uint64_t func_list_offset;
   uint64_t func_list_size;
   uint64_t pub_meta_offset;
   uint64_t pub_meta_size;
   uint64_t priv_meta_offset;
   uint64_t priv_meta_size;
   uint64_t bitcode_offset;
   uint64_t bitcode_size;
};

_Static_assert(sizeof(struct kk_mtlb_header_raw) == 88,
               "MTLB v2.8 header must be 88 bytes");

static uint8_t *
emit_tag(uint8_t *p, const char tag[4], const void *payload, uint16_t len)
{
   memcpy(p, tag, 4);
   memcpy(p + 4, &len, 2);
   memcpy(p + 6, payload, len);
   return p + 6 + len;
}

uint8_t *
kk_air_build_metallib_ex(const struct kk_air_bitstream *bs,
                         const char *entry_name,
                         enum kk_air_shader_stage stage,
                         uint8_t layr_flags,
                         size_t *out_metallib_size)
{
   size_t mdsz = 0;
   uint8_t *wrapped_bc = kk_air_wrap_bitcode(bs, &mdsz);
   if (!wrapped_bc) {
      *out_metallib_size = 0;
      return NULL;
   }

   /* Compute SHA-256 over the entire 16-byte-padded wrapped bitcode [0..MDSZ] */
   uint8_t sha256[CC_SHA256_DIGEST_LENGTH];
   CC_SHA256(wrapped_bc, (CC_LONG)mdsz, sha256);

   uint16_t name_len = (uint16_t)(strlen(entry_name) + 1u);

   /*
    * Calculate function list entry size:
    *   4 (entry_size)
    * + (6 + name_len)  [NAME]
    * + (6 + 1)         [TYPE]
    * + (6 + 32)        [HASH]
    * + (6 + 24)        [OFFT]
    * + (6 + 8)         [VERS]
    * + (6 + 8)         [MDSZ]
    * + 4               [ENDT]
    */
   uint32_t layr_tag_size = layr_flags ? 7u : 0u;
   uint32_t entry_size = 4u + (6u + name_len) + 7u + 38u + 30u + 14u + 14u +
                         layr_tag_size + 4u;
   uint64_t func_list_offset = KK_MTLB_HEADER_SIZE; /* 88 */

   /* Apple's MTLB header field func_list_size at offset 0x20 stores the sum of
    * entry sizes (tot_entry_sz), excluding the 4-byte nfuncs count.
    * Physical cursor advance to entries end is (func_list_offset + 4 + entry_size).
    */
   uint64_t entries_size     = entry_size;
   uint64_t entries_end_off  = func_list_offset + 4u + entries_size;

   /* 4-byte "ENDT" extension footer between function entries and pub_meta */
   uint64_t ext_footer_size  = 4u;
   uint64_t pub_meta_offset  = entries_end_off + ext_footer_size;
   uint64_t pub_meta_size    = 8u;
   uint64_t priv_meta_offset = pub_meta_offset + pub_meta_size;
   uint64_t priv_meta_size   = 8u;
   uint64_t bitcode_offset   = priv_meta_offset + priv_meta_size;
   uint64_t bitcode_size     = mdsz;
   uint64_t total_size       = bitcode_offset + bitcode_size;

   uint8_t *out = calloc(1, total_size);
   if (!out) {
      free(wrapped_bc);
      *out_metallib_size = 0;
      return NULL;
   }

   /* 1. 88-byte MTLB header */
   struct kk_mtlb_header_raw hdr = {
      .magic            = { 'M', 'T', 'L', 'B' },
      .platform         = KK_MTLB_PLATFORM_MACOS64,
      .format_major     = KK_MTLB_FORMAT_MAJOR,
      .format_minor     = KK_MTLB_FORMAT_MINOR,
      .library_type     = KK_MTLB_LIB_EXECUTABLE,
      .target_os        = KK_MTLB_TARGET_OS_MACOS,
      .os_major         = KK_MTLB_OS_MAJOR,
      .os_minor         = KK_MTLB_OS_MINOR,
      .file_size        = total_size,
      .func_list_offset = func_list_offset,
      .func_list_size   = entries_size, /* Apple convention: entries size only */
      .pub_meta_offset  = pub_meta_offset,
      .pub_meta_size    = pub_meta_size,
      .priv_meta_offset = priv_meta_offset,
      .priv_meta_size   = priv_meta_size,
      .bitcode_offset   = bitcode_offset,
      .bitcode_size     = bitcode_size,
   };
   memcpy(out, &hdr, sizeof(hdr));

   /* 2. Function list section */
   uint8_t *p = out + func_list_offset;
   uint32_t nfuncs = 1u;
   memcpy(p, &nfuncs, 4);
   p += 4;
   memcpy(p, &entry_size, 4);
   p += 4;

   uint8_t stage_u8 = (uint8_t)stage;
   uint64_t mdsz_u64 = (uint64_t)mdsz;
   uint64_t offt_u64[3] = { 0, 0, 0 };
   uint16_t vers_u16[4] = {
      KK_AIR_MAJOR_VERSION,
      KK_AIR_MINOR_VERSION,
      KK_MSL_MAJOR_VERSION,
      KK_MSL_MINOR_VERSION,
   };

   /* Apple system metallib tag order: NAME, TYPE, HASH, OFFT, VERS, MDSZ, ENDT */
   p = emit_tag(p, "NAME", entry_name, name_len);
   p = emit_tag(p, "TYPE", &stage_u8, 1);
   p = emit_tag(p, "HASH", sha256, 32);
   p = emit_tag(p, "OFFT", offt_u64, 24);
   p = emit_tag(p, "VERS", vers_u16, 8);
   p = emit_tag(p, "MDSZ", &mdsz_u64, 8);
   if (layr_flags)
      p = emit_tag(p, "LAYR", &layr_flags, 1);
   memcpy(p, "ENDT", 4);
   p += 4;
   assert((uint64_t)(p - out) == entries_end_off);

   /* 3. Extension footer ("ENDT") */
   memcpy(p, "ENDT", 4);
   p += 4;
   assert((uint64_t)(p - out) == pub_meta_offset);

   /* 4. Public & Private metadata sections (each 8 bytes: uint32_t(4) + "ENDT") */
   uint32_t empty_meta_len = 4u;
   memcpy(p, &empty_meta_len, 4);
   memcpy(p + 4, "ENDT", 4);
   p += 8;
   assert((uint64_t)(p - out) == priv_meta_offset);

   memcpy(p, &empty_meta_len, 4);
   memcpy(p + 4, "ENDT", 4);
   p += 8;
   assert((uint64_t)(p - out) == bitcode_offset);

   /* 5. Wrapped + 16-byte-padded bitcode section */
   memcpy(p, wrapped_bc, mdsz);
   free(wrapped_bc);

   *out_metallib_size = total_size;
   return out;
}

uint8_t *
kk_air_build_metallib(const struct kk_air_bitstream *bs,
                      const char *entry_name,
                      enum kk_air_shader_stage stage,
                      size_t *out_metallib_size)
{
   return kk_air_build_metallib_ex(bs, entry_name, stage, 0u,
                                   out_metallib_size);
}
