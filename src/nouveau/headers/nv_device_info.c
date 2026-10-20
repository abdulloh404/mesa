#include "nv_device_info.h"

#include "drm-uapi/nova_drm.h"

#include "nvtypes.h"
#include "cla140.h"
#include "clc597.h"
#include "clc5b5.h"
#include "clc5c0.h"
#include "clc697.h"
#include "clc6b5.h"
#include "clc6c0.h"
#include "clc797.h"
#include "clc7b5.h"
#include "clc7c0.h"
#include "clc8b5.h"
#include "clc997.h"
#include "clc9b5.h"
#include "clc9c0.h"
#include "clcab5.h"
#include "clcb97.h"
#include "clcbc0.h"
#include "clcd40.h"
#include "clcd97.h"
#include "clcdc0.h"
#include "clce97.h"
#include "clcec0.h"

static const struct nv_device_info_chip nv_chips[] = {
   /* Nouveau gets class information from the kernel and Nova doesn't support
    * older chips so no need to encode the class IDs here.
    */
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
   /* Newer chip-ids can be used by Nova which uses the class information
    * here. Nouveau continues to use the classes provided by the kernel.
    */
   {
      .chipset = 0x162,
      .nova_chipid = NOVA_DRM_CHIPID_TU102,
      .sm = 75,
      .cls_eng3d = TURING_A,
      .cls_compute = TURING_COMPUTE_A,
      .cls_copy = TURING_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x164,
      .nova_chipid = NOVA_DRM_CHIPID_TU104,
      .sm = 75,
      .cls_eng3d = TURING_A,
      .cls_compute = TURING_COMPUTE_A,
      .cls_copy = TURING_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x166,
      .nova_chipid = NOVA_DRM_CHIPID_TU106,
      .sm = 75,
      .cls_eng3d = TURING_A,
      .cls_compute = TURING_COMPUTE_A,
      .cls_copy = TURING_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x167,
      .nova_chipid = NOVA_DRM_CHIPID_TU117,
      .sm = 75,
      .cls_eng3d = TURING_A,
      .cls_compute = TURING_COMPUTE_A,
      .cls_copy = TURING_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x168,
      .nova_chipid = NOVA_DRM_CHIPID_TU116,
      .sm = 75,
      .cls_eng3d = TURING_A,
      .cls_compute = TURING_COMPUTE_A,
      .cls_copy = TURING_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x170,
      .nova_chipid = NOVA_DRM_CHIPID_GA100,
      .sm = 80,
      .cls_eng3d = AMPERE_A,
      .cls_compute = AMPERE_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x172,
      .nova_chipid = NOVA_DRM_CHIPID_GA102,
      .sm = 86,
      .cls_eng3d = AMPERE_B,
      .cls_compute = AMPERE_COMPUTE_B,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x173,
      .nova_chipid = NOVA_DRM_CHIPID_GA103,
      .sm = 86,
      .cls_eng3d = AMPERE_B,
      .cls_compute = AMPERE_COMPUTE_B,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x174,
      .nova_chipid = NOVA_DRM_CHIPID_GA104,
      .sm = 86,
      .cls_eng3d = AMPERE_B,
      .cls_compute = AMPERE_COMPUTE_B,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x176,
      .nova_chipid = NOVA_DRM_CHIPID_GA106,
      .sm = 86,
      .cls_eng3d = AMPERE_B,
      .cls_compute = AMPERE_COMPUTE_B,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x177,
      .nova_chipid = NOVA_DRM_CHIPID_GA107,
      .sm = 86,
      .cls_eng3d = AMPERE_B,
      .cls_compute = AMPERE_COMPUTE_B,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x17b,
      .sm = 87,
   },
   {
      .chipset = 0x180,
      .nova_chipid = NOVA_DRM_CHIPID_GH100,
      .sm = 90,
      .cls_eng3d = HOPPER_A,
      .cls_compute = HOPPER_COMPUTE_A,
      .cls_copy = HOPPER_DMA_COPY_A,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x192,
      .nova_chipid = NOVA_DRM_CHIPID_AD102,
      .sm = 89,
      .cls_eng3d = ADA_A,
      .cls_compute = ADA_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x193,
      .nova_chipid = NOVA_DRM_CHIPID_AD103,
      .sm = 89,
      .cls_eng3d = ADA_A,
      .cls_compute = ADA_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x194,
      .nova_chipid = NOVA_DRM_CHIPID_AD104,
      .sm = 89,
      .cls_eng3d = ADA_A,
      .cls_compute = ADA_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x196,
      .nova_chipid = NOVA_DRM_CHIPID_AD106,
      .sm = 89,
      .cls_eng3d = ADA_A,
      .cls_compute = ADA_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x197,
      .nova_chipid = NOVA_DRM_CHIPID_AD107,
      .sm = 89,
      .cls_eng3d = ADA_A,
      .cls_compute = ADA_COMPUTE_A,
      .cls_copy = AMPERE_DMA_COPY_B,
      .cls_m2mf = KEPLER_INLINE_TO_MEMORY_B,
   },
   {
      .chipset = 0x1a0,
      .nova_chipid = NOVA_DRM_CHIPID_GB100,
      .sm = 100,
      .cls_eng3d = BLACKWELL_A,
      .cls_compute = BLACKWELL_COMPUTE_A,
      .cls_copy = BLACKWELL_DMA_COPY_A,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1a2,
      .nova_chipid = NOVA_DRM_CHIPID_GB102,
      .sm = 100,
      .cls_eng3d = BLACKWELL_A,
      .cls_compute = BLACKWELL_COMPUTE_A,
      .cls_copy = BLACKWELL_DMA_COPY_A,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1b2,
      .nova_chipid = NOVA_DRM_CHIPID_GB202,
      .sm = 120,
      .cls_eng3d = BLACKWELL_B,
      .cls_compute = BLACKWELL_COMPUTE_B,
      .cls_copy = BLACKWELL_DMA_COPY_B,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1b3,
      .nova_chipid = NOVA_DRM_CHIPID_GB203,
      .sm = 120,
      .cls_eng3d = BLACKWELL_B,
      .cls_compute = BLACKWELL_COMPUTE_B,
      .cls_copy = BLACKWELL_DMA_COPY_B,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1b5,
      .nova_chipid = NOVA_DRM_CHIPID_GB205,
      .sm = 120,
      .cls_eng3d = BLACKWELL_B,
      .cls_compute = BLACKWELL_COMPUTE_B,
      .cls_copy = BLACKWELL_DMA_COPY_B,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1b6,
      .nova_chipid = NOVA_DRM_CHIPID_GB206,
      .sm = 120,
      .cls_eng3d = BLACKWELL_B,
      .cls_compute = BLACKWELL_COMPUTE_B,
      .cls_copy = BLACKWELL_DMA_COPY_B,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
   },
   {
      .chipset = 0x1b7,
      .nova_chipid = NOVA_DRM_CHIPID_GB207,
      .sm = 120,
      .cls_eng3d = BLACKWELL_B,
      .cls_compute = BLACKWELL_COMPUTE_B,
      .cls_copy = BLACKWELL_DMA_COPY_B,
      .cls_m2mf = BLACKWELL_INLINE_TO_MEMORY_A,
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

const struct nv_device_info_chip *
nv_device_info_chip_for_nova_chipid(uint32_t chipid)
{
   for (unsigned i = 0; i < ARRAY_SIZE(nv_chips); i++) {
      if (nv_chips[i].nova_chipid != 0 && nv_chips[i].nova_chipid == chipid)
         return &nv_chips[i];
   }
   return NULL;
}
