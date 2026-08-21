/*
 * Copyright © 2024 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

/**
 * \file pco_constreg_imms.c
 *
 * \brief PCO constant register immediate lowering helpers.
 */

#include "pco.h"
#include "pco_builder.h"
#include "pco_internal.h"
#include "util/macros.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

/** Entry for mapping a constant register value to its index and modifiers. */
typedef struct PACKED _constreg_entry {
   uint32_t val;

   uint8_t idx;

   bool fflr : 1;
   bool fneg : 1;
   bool ineg : 1;
   uint8_t _pad : 5;

   uint16_t __pad : 16;
} constreg_entry;
static_assert(sizeof(constreg_entry) == 8, "sizeof(constreg_entry) != 8");

/** Table of constreg_entry for Rogue (sorted for bsearch). */
static const constreg_entry rogue_constreg_table[] = {
   { .val = 0x00000000u, .idx = 0u },
   { .val = 0x00000001u, .idx = 1u },
   { .val = 0x00000002u, .idx = 2u },
   { .val = 0x00000003u, .idx = 3u },
   { .val = 0x00000004u, .idx = 4u },
   { .val = 0x00000005u, .idx = 5u },
   { .val = 0x00000006u, .idx = 6u },
   { .val = 0x00000007u, .idx = 7u },
   { .val = 0x00000008u, .idx = 8u },
   { .val = 0x00000009u, .idx = 9u },
   { .val = 0x0000000au, .idx = 10u },
   { .val = 0x0000000bu, .idx = 11u },
   { .val = 0x0000000cu, .idx = 12u },
   { .val = 0x0000000du, .idx = 13u },
   { .val = 0x0000000eu, .idx = 14u },
   { .val = 0x0000000fu, .idx = 15u },
   { .val = 0x00000010u, .idx = 16u },
   { .val = 0x00000011u, .idx = 17u },
   { .val = 0x00000012u, .idx = 18u },
   { .val = 0x00000013u, .idx = 19u },
   { .val = 0x00000014u, .idx = 20u },
   { .val = 0x00000015u, .idx = 21u },
   { .val = 0x00000016u, .idx = 22u },
   { .val = 0x00000017u, .idx = 23u },
   { .val = 0x00000018u, .idx = 24u },
   { .val = 0x00000019u, .idx = 25u },
   { .val = 0x0000001au, .idx = 26u },
   { .val = 0x0000001bu, .idx = 27u },
   { .val = 0x0000001cu, .idx = 28u },
   { .val = 0x0000001du, .idx = 29u },
   { .val = 0x0000001eu, .idx = 30u },
   { .val = 0x0000001fu, .idx = 31u },
   { .val = 0x0000007fu, .idx = 147u },
   { .val = 0x37800000u, .idx = 134u },
   { .val = 0x38000000u, .idx = 135u },
   { .val = 0x38800000u, .idx = 88u },
   { .val = 0x39000000u, .idx = 87u },
   { .val = 0x39800000u, .idx = 86u },
   { .val = 0x3a000000u, .idx = 85u },
   { .val = 0x3a800000u, .idx = 84u },
   { .val = 0x3b000000u, .idx = 83u },
   { .val = 0x3b4d2e1cu, .idx = 136u },
   { .val = 0x3b800000u, .idx = 82u },
   { .val = 0x3c000000u, .idx = 81u },
   { .val = 0x3c800000u, .idx = 80u },
   { .val = 0x3d000000u, .idx = 79u },
   { .val = 0x3d25aee6u, .idx = 156u },
   { .val = 0x3d6147aeu, .idx = 140u },
   { .val = 0x3d800000u, .idx = 78u },
   { .val = 0x3d9e8391u, .idx = 157u },
   { .val = 0x3e000000u, .idx = 77u },
   { .val = 0x3e2aaaabu, .idx = 153u },
   { .val = 0x3e800000u, .idx = 76u },
   { .val = 0x3e9a209bu, .idx = 145u },
   { .val = 0x3ea2f983u, .idx = 128u },
   { .val = 0x3eaaaaabu, .idx = 152u },
   { .val = 0x3ebc5ab2u, .idx = 90u },
   { .val = 0x3ed55555u, .idx = 138u },
   { .val = 0x3f000000u, .idx = 75u },
   { .val = 0x3f22f983u, .idx = 129u },
   { .val = 0x3f317218u, .idx = 146u },
   { .val = 0x3f3504f3u, .idx = 92u },
   { .val = 0x3f490fdbu, .idx = 93u },
   { .val = 0x3f72a76fu, .idx = 158u },
   { .val = 0x3f800000u, .idx = 64u },
   { .val = 0x3f860a92u, .idx = 151u },
   { .val = 0x3f870a3du, .idx = 139u },
   { .val = 0x3fa2f983u, .idx = 130u },
   { .val = 0x3fb504f3u, .idx = 91u },
   { .val = 0x3fb8aa3bu, .idx = 155u },
   { .val = 0x3fc90fdbu, .idx = 94u },
   { .val = 0x40000000u, .idx = 65u },
   { .val = 0x4019999au, .idx = 159u },
   { .val = 0x402df854u, .idx = 89u },
   { .val = 0x40400000u, .idx = 95u, .fflr = true },
   { .val = 0x40490fdbu, .idx = 95u },
   { .val = 0x40549a78u, .idx = 154u },
   { .val = 0x40800000u, .idx = 66u },
   { .val = 0x40c00000u, .idx = 131u, .fflr = true },
   { .val = 0x40c90fdbu, .idx = 131u },
   { .val = 0x41000000u, .idx = 67u },
   { .val = 0x41400000u, .idx = 132u, .fflr = true },
   { .val = 0x41490fdbu, .idx = 132u },
   { .val = 0x414eb852u, .idx = 137u },
   { .val = 0x41800000u, .idx = 68u },
   { .val = 0x41c80000u, .idx = 133u, .fflr = true },
   { .val = 0x41c90fdbu, .idx = 133u },
   { .val = 0x42000000u, .idx = 69u },
   { .val = 0x42800000u, .idx = 70u },
   { .val = 0x43000000u, .idx = 71u },
   { .val = 0x43800000u, .idx = 72u },
   { .val = 0x44000000u, .idx = 73u },
   { .val = 0x44800000u, .idx = 74u },
   { .val = 0x4b000000u, .idx = 149u },
   { .val = 0x4b800000u, .idx = 150u },
   { .val = 0x7f7fffffu, .idx = 148u },
   { .val = 0x7f800000u, .idx = 142u },
   { .val = 0x7fff7fffu, .idx = 144u },
   { .val = 0x7fffffffu, .idx = 143u, .fneg = true },
   { .val = 0x80000000u, .idx = 141u },
   { .val = 0x80000001u, .idx = 1u, .fneg = true },
   { .val = 0x80000002u, .idx = 2u, .fneg = true },
   { .val = 0x80000003u, .idx = 3u, .fneg = true },
   { .val = 0x80000004u, .idx = 4u, .fneg = true },
   { .val = 0x80000005u, .idx = 5u, .fneg = true },
   { .val = 0x80000006u, .idx = 6u, .fneg = true },
   { .val = 0x80000007u, .idx = 7u, .fneg = true },
   { .val = 0x80000008u, .idx = 8u, .fneg = true },
   { .val = 0x80000009u, .idx = 9u, .fneg = true },
   { .val = 0x8000000au, .idx = 10u, .fneg = true },
   { .val = 0x8000000bu, .idx = 11u, .fneg = true },
   { .val = 0x8000000cu, .idx = 12u, .fneg = true },
   { .val = 0x8000000du, .idx = 13u, .fneg = true },
   { .val = 0x8000000eu, .idx = 14u, .fneg = true },
   { .val = 0x8000000fu, .idx = 15u, .fneg = true },
   { .val = 0x80000010u, .idx = 16u, .fneg = true },
   { .val = 0x80000011u, .idx = 17u, .fneg = true },
   { .val = 0x80000012u, .idx = 18u, .fneg = true },
   { .val = 0x80000013u, .idx = 19u, .fneg = true },
   { .val = 0x80000014u, .idx = 20u, .fneg = true },
   { .val = 0x80000015u, .idx = 21u, .fneg = true },
   { .val = 0x80000016u, .idx = 22u, .fneg = true },
   { .val = 0x80000017u, .idx = 23u, .fneg = true },
   { .val = 0x80000018u, .idx = 24u, .fneg = true },
   { .val = 0x80000019u, .idx = 25u, .fneg = true },
   { .val = 0x8000001au, .idx = 26u, .fneg = true },
   { .val = 0x8000001bu, .idx = 27u, .fneg = true },
   { .val = 0x8000001cu, .idx = 28u, .fneg = true },
   { .val = 0x8000001du, .idx = 29u, .fneg = true },
   { .val = 0x8000001eu, .idx = 30u, .fneg = true },
   { .val = 0x8000001fu, .idx = 31u, .fneg = true },
   { .val = 0x8000007fu, .idx = 147u, .fneg = true },
   { .val = 0x80008001u, .idx = 144u, .ineg = true },
   { .val = 0x80800000u, .idx = 142u, .ineg = true },
   { .val = 0x80800001u, .idx = 148u, .ineg = true },
   { .val = 0xb4800000u, .idx = 150u, .ineg = true },
   { .val = 0xb5000000u, .idx = 149u, .ineg = true },
   { .val = 0xb7800000u, .idx = 134u, .fneg = true },
   { .val = 0xb8000000u, .idx = 135u, .fneg = true },
   { .val = 0xb8800000u, .idx = 88u, .fneg = true },
   { .val = 0xb9000000u, .idx = 87u, .fneg = true },
   { .val = 0xb9800000u, .idx = 86u, .fneg = true },
   { .val = 0xba000000u, .idx = 85u, .fneg = true },
   { .val = 0xba800000u, .idx = 84u, .fneg = true },
   { .val = 0xbb000000u, .idx = 83u, .fneg = true },
   { .val = 0xbb4d2e1cu, .idx = 136u, .fneg = true },
   { .val = 0xbb800000u, .idx = 82u, .fneg = true },
   { .val = 0xbb800000u, .idx = 74u, .ineg = true },
   { .val = 0xbc000000u, .idx = 81u, .fneg = true },
   { .val = 0xbc000000u, .idx = 73u, .ineg = true },
   { .val = 0xbc800000u, .idx = 80u, .fneg = true },
   { .val = 0xbc800000u, .idx = 72u, .ineg = true },
   { .val = 0xbd000000u, .idx = 79u, .fneg = true },
   { .val = 0xbd000000u, .idx = 71u, .ineg = true },
   { .val = 0xbd25aee6u, .idx = 156u, .fneg = true },
   { .val = 0xbd6147aeu, .idx = 140u, .fneg = true },
   { .val = 0xbd800000u, .idx = 78u, .fneg = true },
   { .val = 0xbd800000u, .idx = 70u, .ineg = true },
   { .val = 0xbd9e8391u, .idx = 157u, .fneg = true },
   { .val = 0xbe000000u, .idx = 77u, .fneg = true },
   { .val = 0xbe000000u, .idx = 69u, .ineg = true },
   { .val = 0xbe2aaaabu, .idx = 153u, .fneg = true },
   { .val = 0xbe36f025u, .idx = 133u, .ineg = true },
   { .val = 0xbe800000u, .idx = 76u, .fneg = true },
   { .val = 0xbe800000u, .idx = 68u, .ineg = true },
   { .val = 0xbe9a209bu, .idx = 145u, .fneg = true },
   { .val = 0xbea2f983u, .idx = 128u, .fneg = true },
   { .val = 0xbeaaaaabu, .idx = 152u, .fneg = true },
   { .val = 0xbeb147aeu, .idx = 137u, .ineg = true },
   { .val = 0xbeb6f025u, .idx = 132u, .ineg = true },
   { .val = 0xbebc5ab2u, .idx = 90u, .fneg = true },
   { .val = 0xbed55555u, .idx = 138u, .fneg = true },
   { .val = 0xbf000000u, .idx = 75u, .fneg = true },
   { .val = 0xbf000000u, .idx = 67u, .ineg = true },
   { .val = 0xbf22f983u, .idx = 129u, .fneg = true },
   { .val = 0xbf317218u, .idx = 146u, .fneg = true },
   { .val = 0xbf3504f3u, .idx = 92u, .fneg = true },
   { .val = 0xbf36f025u, .idx = 131u, .ineg = true },
   { .val = 0xbf490fdbu, .idx = 93u, .fneg = true },
   { .val = 0xbf72a76fu, .idx = 158u, .fneg = true },
   { .val = 0xbf800000u, .idx = 64u, .fneg = true },
   { .val = 0xbf800000u, .idx = 66u, .ineg = true },
   { .val = 0xbf860a92u, .idx = 151u, .fneg = true },
   { .val = 0xbf870a3du, .idx = 139u, .fneg = true },
   { .val = 0xbfa2f983u, .idx = 130u, .fneg = true },
   { .val = 0xbfab6588u, .idx = 154u, .ineg = true },
   { .val = 0xbfb504f3u, .idx = 91u, .fneg = true },
   { .val = 0xbfb6f025u, .idx = 95u, .ineg = true },
   { .val = 0xbfb8aa3bu, .idx = 155u, .fneg = true },
   { .val = 0xbfc90fdbu, .idx = 94u, .fneg = true },
   { .val = 0xbfd207acu, .idx = 89u, .ineg = true },
   { .val = 0xbfe66666u, .idx = 159u, .ineg = true },
   { .val = 0xc0000000u, .idx = 65u, .fneg = true },
   { .val = 0xc0000000u, .idx = 65u, .ineg = true },
   { .val = 0xc019999au, .idx = 159u, .fneg = true },
   { .val = 0xc02df854u, .idx = 89u, .fneg = true },
   { .val = 0xc036f025u, .idx = 94u, .ineg = true },
   { .val = 0xc0400000u, .idx = 95u, .fflr = true, .fneg = true },
   { .val = 0xc04755c5u, .idx = 155u, .ineg = true },
   { .val = 0xc0490fdbu, .idx = 95u, .fneg = true },
   { .val = 0xc04afb0du, .idx = 91u, .ineg = true },
   { .val = 0xc0549a78u, .idx = 154u, .fneg = true },
   { .val = 0xc05d067du, .idx = 130u, .ineg = true },
   { .val = 0xc078f5c3u, .idx = 139u, .ineg = true },
   { .val = 0xc079f56eu, .idx = 151u, .ineg = true },
   { .val = 0xc0800000u, .idx = 66u, .fneg = true },
   { .val = 0xc0800000u, .idx = 64u, .ineg = true },
   { .val = 0xc08d5891u, .idx = 158u, .ineg = true },
   { .val = 0xc0b6f025u, .idx = 93u, .ineg = true },
   { .val = 0xc0c00000u, .idx = 131u, .fflr = true, .fneg = true },
   { .val = 0xc0c90fdbu, .idx = 131u, .fneg = true },
   { .val = 0xc0cafb0du, .idx = 92u, .ineg = true },
   { .val = 0xc0ce8de8u, .idx = 146u, .ineg = true },
   { .val = 0xc0dd067du, .idx = 129u, .ineg = true },
   { .val = 0xc1000000u, .idx = 67u, .fneg = true },
   { .val = 0xc1000000u, .idx = 75u, .ineg = true },
   { .val = 0xc12aaaabu, .idx = 138u, .ineg = true },
   { .val = 0xc1400000u, .idx = 132u, .fflr = true, .fneg = true },
   { .val = 0xc143a54eu, .idx = 90u, .ineg = true },
   { .val = 0xc1490fdbu, .idx = 132u, .fneg = true },
   { .val = 0xc14eb852u, .idx = 137u, .fneg = true },
   { .val = 0xc1555555u, .idx = 152u, .ineg = true },
   { .val = 0xc15d067du, .idx = 128u, .ineg = true },
   { .val = 0xc165df65u, .idx = 145u, .ineg = true },
   { .val = 0xc1800000u, .idx = 68u, .fneg = true },
   { .val = 0xc1800000u, .idx = 76u, .ineg = true },
   { .val = 0xc1c80000u, .idx = 133u, .fflr = true, .fneg = true },
   { .val = 0xc1c90fdbu, .idx = 133u, .fneg = true },
   { .val = 0xc1d55555u, .idx = 153u, .ineg = true },
   { .val = 0xc2000000u, .idx = 69u, .fneg = true },
   { .val = 0xc2000000u, .idx = 77u, .ineg = true },
   { .val = 0xc2617c6fu, .idx = 157u, .ineg = true },
   { .val = 0xc2800000u, .idx = 70u, .fneg = true },
   { .val = 0xc2800000u, .idx = 78u, .ineg = true },
   { .val = 0xc29eb852u, .idx = 140u, .ineg = true },
   { .val = 0xc2da511au, .idx = 156u, .ineg = true },
   { .val = 0xc3000000u, .idx = 71u, .fneg = true },
   { .val = 0xc3000000u, .idx = 79u, .ineg = true },
   { .val = 0xc3800000u, .idx = 72u, .fneg = true },
   { .val = 0xc3800000u, .idx = 80u, .ineg = true },
   { .val = 0xc4000000u, .idx = 73u, .fneg = true },
   { .val = 0xc4000000u, .idx = 81u, .ineg = true },
   { .val = 0xc4800000u, .idx = 74u, .fneg = true },
   { .val = 0xc4800000u, .idx = 82u, .ineg = true },
   { .val = 0xc4b2d1e4u, .idx = 136u, .ineg = true },
   { .val = 0xc5000000u, .idx = 83u, .ineg = true },
   { .val = 0xc5800000u, .idx = 84u, .ineg = true },
   { .val = 0xc6000000u, .idx = 85u, .ineg = true },
   { .val = 0xc6800000u, .idx = 86u, .ineg = true },
   { .val = 0xc7000000u, .idx = 87u, .ineg = true },
   { .val = 0xc7800000u, .idx = 88u, .ineg = true },
   { .val = 0xc8000000u, .idx = 135u, .ineg = true },
   { .val = 0xc8800000u, .idx = 134u, .ineg = true },
   { .val = 0xcb000000u, .idx = 149u, .fneg = true },
   { .val = 0xcb800000u, .idx = 150u, .fneg = true },
   { .val = 0xff7fffffu, .idx = 148u, .fneg = true },
   { .val = 0xff800000u, .idx = 142u, .fneg = true },
   { .val = 0xffff7fffu, .idx = 144u, .fneg = true },
   { .val = 0xffffff81u, .idx = 147u, .ineg = true },
   { .val = 0xffffffe1u, .idx = 31u, .ineg = true },
   { .val = 0xffffffe2u, .idx = 30u, .ineg = true },
   { .val = 0xffffffe3u, .idx = 29u, .ineg = true },
   { .val = 0xffffffe4u, .idx = 28u, .ineg = true },
   { .val = 0xffffffe5u, .idx = 27u, .ineg = true },
   { .val = 0xffffffe6u, .idx = 26u, .ineg = true },
   { .val = 0xffffffe7u, .idx = 25u, .ineg = true },
   { .val = 0xffffffe8u, .idx = 24u, .ineg = true },
   { .val = 0xffffffe9u, .idx = 23u, .ineg = true },
   { .val = 0xffffffeau, .idx = 22u, .ineg = true },
   { .val = 0xffffffebu, .idx = 21u, .ineg = true },
   { .val = 0xffffffecu, .idx = 20u, .ineg = true },
   { .val = 0xffffffedu, .idx = 19u, .ineg = true },
   { .val = 0xffffffeeu, .idx = 18u, .ineg = true },
   { .val = 0xffffffefu, .idx = 17u, .ineg = true },
   { .val = 0xfffffff0u, .idx = 16u, .ineg = true },
   { .val = 0xfffffff1u, .idx = 15u, .ineg = true },
   { .val = 0xfffffff2u, .idx = 14u, .ineg = true },
   { .val = 0xfffffff3u, .idx = 13u, .ineg = true },
   { .val = 0xfffffff4u, .idx = 12u, .ineg = true },
   { .val = 0xfffffff5u, .idx = 11u, .ineg = true },
   { .val = 0xfffffff6u, .idx = 10u, .ineg = true },
   { .val = 0xfffffff7u, .idx = 9u, .ineg = true },
   { .val = 0xfffffff8u, .idx = 8u, .ineg = true },
   { .val = 0xfffffff9u, .idx = 7u, .ineg = true },
   { .val = 0xfffffffau, .idx = 6u, .ineg = true },
   { .val = 0xfffffffbu, .idx = 5u, .ineg = true },
   { .val = 0xfffffffcu, .idx = 4u, .ineg = true },
   { .val = 0xfffffffdu, .idx = 3u, .ineg = true },
   { .val = 0xfffffffeu, .idx = 2u, .ineg = true },
   { .val = 0xffffffffu, .idx = 143u },
};

/**
 * \brief Comparison function for bsearch() to support constreg_entry.
 *
 * \param[in] lhs The left hand side of the comparison.
 * \param[in] rhs The right hand side of the comparison.
 * \return 0 if (lhs == rhs), -1 if (lhs < rhs), 1 if (lhs > rhs).
 */
static int constreg_cmp(const void *lhs, const void *rhs)
{
   const constreg_entry *l = lhs;
   const constreg_entry *r = rhs;

   if (l->val < r->val)
      return -1;
   else if (l->val > r->val)
      return 1;

   return 0;
}

/**
 * \brief Helper function to select a constreg table depending on the GPU
 *        architecture.
 *
 * \param[in] ctx The compiler context.
 * \param[out] constreg_table The constreg table for the given arch.
 * \param[out] constreg_table_count The constreg table size for the given arch.
 */
static
void select_constreg_table(pco_ctx *ctx,
                           const constreg_entry **constreg_table,
                           unsigned *constreg_table_count)
{
   *constreg_table = NULL;
   *constreg_table_count = 0;

   switch (ctx->dev_info->ident.arch) {
   case PVR_DEVICE_ARCH_ROGUE:
      *constreg_table = rogue_constreg_table;
      *constreg_table_count = ARRAY_SIZE(rogue_constreg_table);
      return;

   default:
      break;
   }

   UNREACHABLE("Unsupported arch.");
}

/**
 * \brief Looks up an immediate in constant registers.
 *
 * \param[in] ctx The compiler context.
 * \param[in] imm The immediate to lookup.
 * \return A pointer to the constant register table entry,
 *         or NULL if no constant register was found.
 */
static const constreg_entry *constreg_lookup(pco_ctx *ctx, uint32_t imm)
{
   const constreg_entry *constreg_table;
   unsigned constreg_table_count;
   select_constreg_table(ctx, &constreg_table, &constreg_table_count);

   return bsearch(&(constreg_entry){ .val = imm },
                  constreg_table,
                  constreg_table_count,
                  sizeof(*constreg_table),
                  constreg_cmp);
}

/**
 * \brief Looks up and returns a constreg_entry variant, if there is one.
 *
 * Some values are present more than once in the constreg_entry table,
 * because they can either be obtained via float mods, or via int mods.
 * Where present, they are next to each other (due to the table being sorted by
 * values).
 *
 * This function enables variants to be looked up so that, if present, they
 * can be used when copy-propagating to operations with the required float/int
 * modifier type.
 *
 * This function must only be called with a value previously returned by
 * constreg_lookup.
 *
 * \param[in] ctx The compiler context.
 * \param[in] entry A pointer to an existing constreg table entry.
 * \return A pointer to the constant register entry variant,
 *         or NULL if no variant exists.
 */
static
const constreg_entry *constreg_lookup_variant(pco_ctx *ctx, const constreg_entry *entry)
{
   if (!entry)
      return NULL;

   const constreg_entry *constreg_table;
   unsigned constreg_table_count;
   select_constreg_table(ctx, &constreg_table, &constreg_table_count);

   unsigned entry_idx = entry - constreg_table;

   /* If this isn't the first entry, we can check the previous one. */
   bool check_prev = entry_idx > 0;
   if (check_prev) {
      const constreg_entry *prev_entry = &constreg_table[entry_idx - 1u];
      if (entry->val == prev_entry->val)
         return prev_entry;
   }

   /* If this isn't the last entry, we can check the next one. */
   bool check_next = entry_idx < (constreg_table_count - 1);
   if (check_next) {
      const constreg_entry *next_entry = &constreg_table[entry_idx + 1u];
      if (entry->val == next_entry->val)
         return next_entry;
   }

   return NULL;
}


/**
 * \brief Looks up an immediate in constant registers, returning an equivalent
 *        pco_ref if it exists.
 *
 * \param[in] ctx The compiler context.
 * \param[in] imm The immediate to lookup.
 * \param[in] variant If true, tries to find an alternate variant.
 * \return A pco_ref referencing the constant register and any modifiers
 *         required to generate the expected value, or pco_ref_null if no
 *         constant register and modifier combination was found.
 */
pco_ref pco_constreg_lookup(pco_ctx *ctx, uint32_t imm, bool variant)
{
   const constreg_entry *entry = constreg_lookup(ctx, imm);
   if (variant)
      entry = constreg_lookup_variant(ctx, entry);

   if (!entry)
      return pco_ref_null();

   pco_ref ref = pco_ref_hwreg(entry->idx, PCO_REG_CLASS_CONST);
   ref.fflr = entry->fflr;
   ref.fneg = entry->fneg;
   ref.ineg = entry->ineg;

   return ref;
}
