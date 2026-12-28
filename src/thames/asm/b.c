/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

// B encoder.

#include "b.h"
#include "c7x_encoder.h"

enum b_unit {
   B_B1 = 0,
};

/* Predicate encoding: code = 2*(reg+1) + neg.
 * A0–A5 are valid, except [!A3] which has no encoding. */
static uint32_t
b_predicate_code(thames_pred pred)
{
   if (pred.bank != BANK_A || pred.num > 5u)
      return 0xffffffffu;
   return 2u * (pred.num + 1u) + pred.neg;
}

static uint32_t
thames_unit_to_b_unit(thames_unit tunit)
{
   switch (tunit) {
   case THAMES_UNIT_B1:
      return B_B1;
   default:
      return 0xffffffffu;
   }
}

thames_encoded
asm_B(thames_unit tunit, int32_t offset, uint32_t predicated, thames_pred pred, uint32_t packet_continue)
{
   uint32_t unit = thames_unit_to_b_unit(tunit);

   if (unit != B_B1) {
      return THAMES_ENCODING_FAIL();
   }

   if ((offset & 0x3) != 0) {
      return THAMES_ENCODING_FAIL();
   }

   int32_t off_words = offset >> 2;

   uint32_t mode = predicated ? 0x2u : 0x4u;

   uint32_t predicate = 0u;
   if (predicated) {
      if (off_words < -(1 << 18) || off_words > ((1 << 18) - 1)) {
         return THAMES_ENCODING_FAIL();
      }
      predicate = b_predicate_code(pred);
      if (predicate == 0xffffffffu) {
         return THAMES_ENCODING_FAIL();
      }
      uint32_t off_words_u = (uint32_t)(off_words & ((1 << 19) - 1));
      uint32_t op_field = (off_words_u << 3) | mode;
      return (thames_encoded){c7x_encode_b((c7x_b_fields){
                                 .predicate = predicate,
                                 .op_field = op_field,
                                 .packet_continue = packet_continue ? 1u : 0u,
                              }),
                              0};
   }

   /* Unpredicated: 24-bit signed offset in bits[31:8], mode in bits[7:5].
    * bits[31:28] are the sign extension of off_words_24, not a predicate. */
   if (off_words < -(1 << 23) || off_words > ((1 << 23) - 1)) {
      return THAMES_ENCODING_FAIL();
   }
   uint32_t off_words_u24 = (uint32_t)(off_words) & 0xFFFFFFu;
   uint32_t word = 0x1eu | (packet_continue ? 1u : 0u) | (mode << 5) | (off_words_u24 << 8);
   return (thames_encoded){word, 0};
}
