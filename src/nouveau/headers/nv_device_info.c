#include "nv_device_info.h"

static const struct {
   uint16_t chipset;
   uint8_t sm;
} nv_chips[] = {
   {
      .chipset = 0x050,
      .sm = 10,
   },
   {
      .chipset = 0x084,
      .sm = 11,
   },
   {
      .chipset = 0x086,
      .sm = 11,
   },
   {
      .chipset = 0x092,
      .sm = 11,
   },
   {
      .chipset = 0x094,
      .sm = 11,
   },
   {
      .chipset = 0x096,
      .sm = 11,
   },
   {
      .chipset = 0x098,
      .sm = 11,
   },
   {
      .chipset = 0x0a0,
      .sm = 13,
   },
   {
      .chipset = 0x0a3,
      .sm = 12,
   },
   {
      .chipset = 0x0a5,
      .sm = 12,
   },
   {
      .chipset = 0x0a8,
      .sm = 12,
   },
   {
      .chipset = 0x0aa,
      .sm = 12,
   },
   {
      .chipset = 0x0ac,
      .sm = 12,
   },
   {
      .chipset = 0x0af,
      .sm = 12,
   },
   {
      .chipset = 0x0c0,
      .sm = 20,
   },
   {
      .chipset = 0x0c1,
      .sm = 21,
   },
   {
      .chipset = 0x0c3,
      .sm = 21,
   },
   {
      .chipset = 0x0c4,
      .sm = 21,
   },
   {
      .chipset = 0x0c8,
      .sm = 20,
   },
   {
      .chipset = 0x0ce,
      .sm = 21,
   },
   {
      .chipset = 0x0cf,
      .sm = 21,
   },
   {
      .chipset = 0x0d7,
      .sm = 21,
   },
   {
      .chipset = 0x0d9,
      .sm = 21,
   },
   {
      .chipset = 0x0e4,
      .sm = 30,
   },
   {
      .chipset = 0x0e6,
      .sm = 30,
   },
   {
      .chipset = 0x0e7,
      .sm = 30,
   },
   {
      .chipset = 0x0ea,
      .sm = 32,
   },
   {
      .chipset = 0x0f0,
      .sm = 35,
   },
   {
      .chipset = 0x0f1,
      .sm = 35,
   },
   {
      .chipset = 0x106,
      .sm = 35,
   },
   {
      .chipset = 0x108,
      .sm = 35,
   },
   {
      .chipset = 0x117,
      .sm = 50,
   },
   {
      .chipset = 0x118,
      .sm = 50,
   },
   {
      .chipset = 0x120,
      .sm = 52,
   },
   {
      .chipset = 0x124,
      .sm = 52,
   },
   {
      .chipset = 0x126,
      .sm = 52,
   },
   {
      .chipset = 0x12b,
      .sm = 53,
   },
   {
      .chipset = 0x130,
      .sm = 60,
   },
   {
      .chipset = 0x132,
      .sm = 61,
   },
   {
      .chipset = 0x134,
      .sm = 61,
   },
   {
      .chipset = 0x136,
      .sm = 61,
   },
   {
      .chipset = 0x137,
      .sm = 61,
   },
   {
      .chipset = 0x138,
      .sm = 61,
   },
   {
      .chipset = 0x13b,
      .sm = 62,
   },
   {
      .chipset = 0x140,
      .sm = 70,
   },
   {
      .chipset = 0x14b,
      .sm = 72,
   },
   {
      .chipset = 0x162,
      .sm = 75,
   },
   {
      .chipset = 0x164,
      .sm = 75,
   },
   {
      .chipset = 0x166,
      .sm = 75,
   },
   {
      .chipset = 0x167,
      .sm = 75,
   },
   {
      .chipset = 0x168,
      .sm = 75,
   },
   {
      .chipset = 0x170,
      .sm = 80,
   },
   {
      .chipset = 0x172,
      .sm = 86,
   },
   {
      .chipset = 0x173,
      .sm = 86,
   },
   {
      .chipset = 0x174,
      .sm = 86,
   },
   {
      .chipset = 0x176,
      .sm = 86,
   },
   {
      .chipset = 0x177,
      .sm = 86,
   },
   {
      .chipset = 0x17b,
      .sm = 87,
   },
   {
      .chipset = 0x180,
      .sm = 90,
   },
   {
      .chipset = 0x192,
      .sm = 89,
   },
   {
      .chipset = 0x193,
      .sm = 89,
   },
   {
      .chipset = 0x194,
      .sm = 89,
   },
   {
      .chipset = 0x196,
      .sm = 89,
   },
   {
      .chipset = 0x197,
      .sm = 89,
   },
   {
      .chipset = 0x1a0,
      .sm = 100,
   },
   {
      .chipset = 0x1a2,
      .sm = 100,
   },
   {
      .chipset = 0x1b2,
      .sm = 120,
   },
   {
      .chipset = 0x1b3,
      .sm = 120,
   },
   {
      .chipset = 0x1b5,
      .sm = 120,
   },
   {
      .chipset = 0x1b6,
      .sm = 120,
   },
   {
      .chipset = 0x1b7,
      .sm = 120,
   },
};

uint8_t
nv_device_info_sm_for_chipset(uint16_t chipset)
{
   for (unsigned i = 0; i < ARRAY_SIZE(nv_chips); i++) {
      if (nv_chips[i].chipset == chipset)
         return nv_chips[i].sm;
   }
   return 0;
}
