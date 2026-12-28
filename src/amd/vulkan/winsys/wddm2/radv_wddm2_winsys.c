/*
 * Copyright © 2020 Valve Corporation
 *
 * based on amdgpu winsys.
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 * Copyright © 2022 Collabora, Ltd
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

/* Windows headers conflict with Wayland and XLib headers */
#undef VK_USE_PLATFORM_WAYLAND_KHR
#undef VK_USE_PLATFORM_XLIB_KHR
#undef VK_USE_PLATFORM_XLIB_XRANDR_EXT

#include <stdint.h>
#include <wchar.h>

#include "radv_wddm2_winsys.h"

#include "addrlib/src/amdgpu_asic_addr.h"
#include "common/ac_linux_drm.h"
#include "common/amd_family.h"
#include "util/macros.h"
#include "radv_wddm2_bo.h"
#include "radv_wddm2_cs.h"
#include "radv_wddm2_winsys_public.h"
#include "radv_wddm2_wsi.h"
#include "vk_dxcore.h"
#include "vk_wddm2_dispatch_table.h"

/* Xlib headers conflict with DXGI headers */
#ifdef Status
#undef Status
#endif

/* Windows headers need to be included dead last because they have lots of
 * #defines which may mess with other included headers.
 */
#include "wsl/winadapter.h"
#include "d3dkmthk.h"

#ifndef STATUS_NOT_SUPPORTED
#define STATUS_NOT_SUPPORTED ((NTSTATUS)0xC00000BBL)
#endif

/* AMD's KMD returns a different KMTQAITYPE_UMDRIVERPRIVATE blob depending on the requested
 * size. Known request sizes are 2400 (the header alone), 2912, 2915, 2915, 3008 and 17248 bytes,
 * with header.type 0, 0, 3, 3, 0 and 0. Only the 3008-byte (basic properties) and 17248-byte
 * (GPU properties) blobs are used. The layouts are reverse-engineered; the meaning of the unk*
 * fields is unknown.
 */
struct PACKED radv_wddm2_umd_private_header {
   uint32_t flags[3];
   uint32_t vendor_id;
   uint32_t unk0;
   uint32_t pci_id;
   uint32_t unk1[9];
   uint16_t registry_path[100];
   uint32_t padding[490];
   uint32_t type;
   uint32_t unk2;
   uint32_t unk3[42];
   uint32_t size;
};

struct PACKED radv_wddm2_umd_basic_props {
   struct radv_wddm2_umd_private_header header;
   uint32_t unk0[11];
   uint32_t device_id;
   uint32_t family_id;
   uint32_t chip_external_rev;
   uint32_t subsystem_id;
   uint32_t unk1[6];
   uint32_t vram_type;
   uint32_t vram_bit_width;
   uint32_t unk2[43];
   char umd_registry_path[256];
   uint32_t unk3[18];
   uint32_t num_rb_pipes;
   uint32_t num_enabled_rb_pipes;
   uint32_t enabled_rb_pipes_mask;
   uint32_t enabled_rb_pipes_mask_hi;
};

struct PACKED radv_wddm2_umd_gpu_props {
   struct radv_wddm2_umd_private_header header;
   uint32_t unk0[550];
   uint32_t num_engines;
   char engines[64];
   uint32_t unk1[5];
   uint32_t me_fw_version;
   uint32_t mec_fw_version;
   uint32_t pfp_fw_version;
   uint32_t unk3[65];
   uint32_t device_id;
   uint32_t family_id;
   uint32_t chip_external_rev;
   uint32_t chip_rev;
   uint32_t gfx_engine_id;
   uint32_t unk4[4];
   uint32_t clock_crystal_freq_hz;
   uint32_t unk5;
   uint32_t unk6;
   uint64_t vram_vis_size;
   uint64_t vram_inv_size;
   uint32_t unk7[4];
   uint32_t max_engine_clock_khz;
   uint32_t max_memory_clock_khz;
   uint32_t unk8[106];
   uint32_t gb_addr_cfg;
   uint32_t unk9[21];
   uint32_t num_shader_visible_vgprs;
   uint32_t wave_front_size;
   uint32_t num_shader_engines;
   uint32_t num_active_rb_per_se;
   uint32_t num_shader_arrays_per_engine;
   uint32_t unk10[2];
   uint32_t num_tcc_blocks;
   uint32_t max_gs_waves_per_vgt;
   uint32_t unk11;
   uint32_t gs_vgt_table_depth;
   uint32_t gs_prim_buffer_depth;
   uint32_t unk12[23];
   uint32_t num_cu_per_wgp;
   uint32_t unk13[7];
   uint16_t wgp_bitmap[6][2];
   uint16_t wgp_ao_bitmap[6][2];
   uint32_t unk14[10];
   uint32_t num_sqc_per_wgp;
   uint32_t sqc_inst_cache_size;
   uint32_t sqc_data_cache_size;
   uint32_t gl1c_cache_size;
   uint32_t unk15;
   uint32_t gl2c_cache_size;
   uint32_t unk16[4];
   uint32_t mall_size_mb;
   uint32_t unk17[1824];
   uint64_t va_start;
   uint64_t va_end;
   uint32_t unk18[256];
   uint32_t large_page;
   uint32_t unk19[220];
   struct {
      uint32_t start;
      uint32_t size;
   } ib_alignments[8];
   uint32_t unk20[525];
};

static_assert(sizeof(struct radv_wddm2_umd_private_header) == 2400, "UMD private data header size");
static_assert(sizeof(struct radv_wddm2_umd_basic_props) == 3008, "the request size selects the blob");
static_assert(sizeof(struct radv_wddm2_umd_gpu_props) == 17248, "the request size selects the blob");

static NTSTATUS
radv_wddm2_query_adapter_info(struct radv_wddm2_winsys *ws, KMTQUERYADAPTERINFOTYPE type, void *data, size_t size)
{
   D3DKMT_QUERYADAPTERINFO query = {
      .hAdapter = ws->adapter_h,
      .Type = type,
      .pPrivateDriverData = data,
      .PrivateDriverDataSize = size,
   };
   return WDDM2_DISPATCH(QueryAdapterInfo(&query));
}

static NTSTATUS
radv_wddm2_open_adapter(struct radv_wddm2_winsys *ws)
{
   D3DKMT_OPENADAPTERFROMLUID open_adapter = {
      .AdapterLuid = ws->adapter_luid,
   };
   NTSTATUS status = WDDM2_DISPATCH(OpenAdapterFromLuid(&open_adapter));
   if (NT_SUCCESS(status))
      ws->adapter_h = open_adapter.hAdapter;

   return status;
}

static void
radv_wddm2_close_adapter(struct radv_wddm2_winsys *ws)
{
   D3DKMT_CLOSEADAPTER close_adapter = {
      .hAdapter = ws->adapter_h,
   };
   ASSERTED NTSTATUS status = WDDM2_DISPATCH(CloseAdapter(&close_adapter));
   assert(NT_SUCCESS(status));
}

static void
radv_wddm2_destroy_device(struct radv_wddm2_winsys *ws)
{
   D3DKMT_DESTROYDEVICE destroy_device = {
      .hDevice = ws->device_h,
   };
   ASSERTED NTSTATUS status = WDDM2_DISPATCH(DestroyDevice(&destroy_device));
   assert(NT_SUCCESS(status));
}

static void
radv_wddm2_destroy_paging_queue(struct radv_wddm2_winsys *ws)
{
   D3DDDI_DESTROYPAGINGQUEUE destroy_paging_queue = {
      .hPagingQueue = ws->paging_queue_h,
   };
   ASSERTED NTSTATUS status = WDDM2_DISPATCH(DestroyPagingQueue(&destroy_paging_queue));
   assert(NT_SUCCESS(status));
}

/* Finds the GFX, compute and high priority compute nodes. WDDM has no compute engine type: AMD's
 * KMD reports its compute nodes as DXGK_ENGINE_TYPE_OTHER named "Compute <n>" and "High Priority
 * Compute" (an RX 6600 has 3D 0, copy 1, compute 2, compute 3, copy 4, ..., compute 8, high
 * priority compute 9, high priority 3D 10, ...). Falls back to the GFX and compute nodes of the
 * RX 6600 if the node metadata can't be queried.
 */
static void
radv_wddm2_find_nodes(struct radv_wddm2_winsys *ws, const struct vk_dx_adapter_info *adapter_info)
{
   D3DKMT_QUERYSTATISTICS stats = {
      .Type = D3DKMT_QUERYSTATISTICS_ADAPTER,
      .AdapterLuid = adapter_info->adapter_luid,
   };
   uint32_t node_count = 0;
   if (NT_SUCCESS(WDDM2_DISPATCH(QueryStatistics(&stats))))
      node_count = stats.QueryResult.AdapterInformation.NodeCount;

   bool found_gfx = false, found_compute = false;
   ws->high_priority_compute_node = UINT32_MAX;
   for (uint32_t i = 0; i < node_count; i++) {
      D3DKMT_NODEMETADATA metadata = {
         .NodeOrdinalAndAdapterIndex = MAKELONG(i, adapter_info->physical_adapter_index),
      };
      if (!NT_SUCCESS(radv_wddm2_query_adapter_info(ws, KMTQAITYPE_NODEMETADATA, &metadata, sizeof(metadata))))
         continue;

      if (!found_gfx && metadata.NodeData.EngineType == DXGK_ENGINE_TYPE_3D) {
         ws->gfx_node = i;
         found_gfx = true;
      } else if (!found_compute && metadata.NodeData.EngineType == DXGK_ENGINE_TYPE_OTHER &&
                 !wcsncmp(metadata.NodeData.FriendlyName, L"Compute ", 8)) {
         ws->compute_node = i;
         found_compute = true;
      } else if (ws->high_priority_compute_node == UINT32_MAX &&
                 metadata.NodeData.EngineType == DXGK_ENGINE_TYPE_OTHER &&
                 !wcscmp(metadata.NodeData.FriendlyName, L"High Priority Compute")) {
         ws->high_priority_compute_node = i;
      }
   }

   if (!found_gfx)
      ws->gfx_node = 0;
   if (!found_compute)
      ws->compute_node = 2;
}

/* Whether hardware GPU scheduling (HAGS) is enabled for the adapter. */
static bool
radv_wddm2_query_hw_sch_enabled(struct radv_wddm2_winsys *ws)
{
   D3DKMT_WDDM_2_7_CAPS caps = {0};
   return NT_SUCCESS(radv_wddm2_query_adapter_info(ws, KMTQAITYPE_WDDM_2_7_CAPS, &caps, sizeof(caps))) &&
          caps.HwSchEnabled;
}

/* The known fields of the UMD private data don't include the IP discovery versions, so derive the
 * GFX IP version from the family and external revision.
 */
static bool
radv_wddm2_get_gfx_ip_version(uint32_t family, uint32_t external_rev, uint32_t *major, uint32_t *minor)
{
   switch (family) {
   case FAMILY_AI: /* Vega10 GC 9.0.1, Vega12 GC 9.2.1, Vega20 GC 9.4.0 (not the compute-only MI100+) */
      if (!ASICREV_IS(external_rev, VEGA10) && !ASICREV_IS(external_rev, VEGA12) &&
          !ASICREV_IS(external_rev, VEGA20))
         return false;
      *major = 9;
      *minor = ASICREV_IS(external_rev, VEGA10) ? 0 : ASICREV_IS(external_rev, VEGA12) ? 2 : 4;
      return true;
   case FAMILY_RV: /* Raven and Picasso GC 9.1.0, Raven2 GC 9.2.2, Renoir (Cezanne, Lucienne, Barcelo) GC 9.3.0 */
      *major = 9;
      *minor = ASICREV_IS(external_rev, RAVEN) ? 1 : ASICREV_IS(external_rev, RAVEN2) ? 2 : 3;
      return true;
   case FAMILY_NV: {
      /* Navi1x and Cyan Skillfish (GFX1013) are GC 10.1, Navi2x is GC 10.3. */
      const bool gfx10_1 = ASICREV_IS(external_rev, NAVI10) || ASICREV_IS(external_rev, NAVI12) ||
                           ASICREV_IS(external_rev, NAVI14) || ASICREV_IS(external_rev, GFX1013);
      *major = 10;
      *minor = gfx10_1 ? 1 : 3;
      return true;
   }
   case FAMILY_VGH: /* Van Gogh */
   case FAMILY_RMB: /* Rembrandt (Yellow Carp) */
   case FAMILY_RPL: /* Raphael, GC 10.3.6 */
   case FAMILY_MDN: /* Mendocino, GC 10.3.7 */
      *major = 10;
      *minor = 3;
      return true;
   case FAMILY_NV3: /* Navi3x, GC 11.0 */
   case FAMILY_PHX: /* Phoenix, GC 11.0 */
      *major = 11;
      *minor = 0;
      return true;
   case FAMILY_STX: /* Strix, GC 11.5 */
      *major = 11;
      *minor = 5;
      return true;
   case FAMILY_NV4: /* Navi4x, GC 12.0 */
      *major = 12;
      *minor = 0;
      return true;
   default:
      return false;
   }
}

/* The APUs among the families above, which the amdgpu kernel driver flags as fusion (no dedicated
 * VRAM).
 */
static bool
radv_wddm2_is_apu(uint32_t family, uint32_t external_rev)
{
   switch (family) {
   case FAMILY_NV:
      return ASICREV_IS(external_rev, GFX1013); /* Cyan Skillfish */
   case FAMILY_RV:
   case FAMILY_VGH:
   case FAMILY_RMB:
   case FAMILY_RPL:
   case FAMILY_MDN:
   case FAMILY_PHX:
   case FAMILY_STX:
      return true;
   default:
      return false;
   }
}

/* Converts radv_wddm2_umd_basic_props::vram_type to AMDGPU_VRAM_TYPE_*. Only the GDDR6 value is
 * known.
 */
static uint32_t
radv_wddm2_get_vram_type(uint32_t kmd_type, bool verbose)
{
   switch (kmd_type) {
   case 6:
      return AMDGPU_VRAM_TYPE_GDDR6;
   default:
      if (verbose)
         fprintf(stderr, "radv/wddm2: unknown KMD VRAM type %u.\n", kmd_type);
      return AMDGPU_VRAM_TYPE_UNKNOWN;
   }
}

static NTSTATUS
radv_wddm2_fill_gpu_info(struct radv_wddm2_winsys *ws, const struct vk_dx_adapter_info *adapter_info, bool cache_compat,
                         bool verbose)
{
   struct radeon_info *info = &ws->gpu_info;
   NTSTATUS status;

   struct drm_amdgpu_memory_info mem = {};
   /* The TCP cache size isn't known from the KMD: use a fixed value. */
   struct drm_amdgpu_info_device dev = {
      .gart_page_size = 4096,
      .tcp_cache_size = 32,
   };

   /* PCI device IDs */
   {
      D3DKMT_QUERY_DEVICE_IDS query_ids = {
         .PhysicalAdapterIndex = adapter_info->physical_adapter_index,
      };
      status = radv_wddm2_query_adapter_info(ws, KMTQAITYPE_PHYSICALADAPTERDEVICEIDS, &query_ids, sizeof(query_ids));
      if (!NT_SUCCESS(status))
         return status;

      dev.device_id = query_ids.DeviceIds.DeviceID;
      dev.pci_rev = query_ids.DeviceIds.RevisionID;
   }

   /* PCI bus address */
   {
      D3DKMT_ADAPTERADDRESS address = {};
      if (NT_SUCCESS(radv_wddm2_query_adapter_info(ws, KMTQAITYPE_ADAPTERADDRESS, &address, sizeof(address)))) {
         info->pci.domain = 0;
         info->pci.bus = address.BusNumber;
         info->pci.dev = address.DeviceNumber;
         info->pci.func = address.FunctionNumber;
         info->pci.valid = true;
      } else {
         memset(&info->pci, 0, sizeof(info->pci));
      }
   }

   info->valid_luid = true;
   memcpy(info->luid, &ws->adapter_luid, sizeof(info->luid));

   /* GTT size */
   {
      D3DKMT_SEGMENTSIZEINFO segment = {};
      if (NT_SUCCESS(radv_wddm2_query_adapter_info(ws, KMTQAITYPE_GETSEGMENTSIZE, &segment, sizeof(segment))))
         mem.gtt.total_heap_size = segment.SharedSystemMemorySize;
   }

   struct radv_wddm2_umd_basic_props basic = {0};
   struct radv_wddm2_umd_gpu_props props = {0};
   status = radv_wddm2_query_adapter_info(ws, KMTQAITYPE_UMDRIVERPRIVATE, &basic, sizeof(basic));
   if (NT_SUCCESS(status))
      status = radv_wddm2_query_adapter_info(ws, KMTQAITYPE_UMDRIVERPRIVATE, &props, sizeof(props));
   if (!NT_SUCCESS(status)) {
      if (verbose)
         fprintf(stderr, "radv/wddm2: querying the KMD's private adapter info failed (status 0x%08x).\n",
                 (unsigned)status);
      return status;
   }

   /* IP engines */
   uint32_t gfx_ip_major, gfx_ip_minor;
   if (!radv_wddm2_get_gfx_ip_version(props.family_id, props.chip_external_rev, &gfx_ip_major, &gfx_ip_minor)) {
      if (verbose)
         fprintf(stderr, "radv/wddm2: unsupported GPU family %u (external revision 0x%x).\n", props.family_id,
                 props.chip_external_rev);
      return STATUS_NOT_SUPPORTED;
   }

   struct drm_amdgpu_info_hw_ip hw_ip_gfx = {
      .hw_ip_version_major = gfx_ip_major,
      .hw_ip_version_minor = gfx_ip_minor,
      .available_rings = 0x1,
      .ib_start_alignment = props.ib_alignments[0].start,
      .ib_size_alignment = props.ib_alignments[0].size,
   };
   struct drm_amdgpu_info_hw_ip hw_ip_compute = {
      .hw_ip_version_major = gfx_ip_major,
      .hw_ip_version_minor = gfx_ip_minor,
      .available_rings = BITFIELD_MASK(RADV_WDDM2_MAX_RINGS_PER_TYPE),
      .ib_start_alignment = props.ib_alignments[1].start,
      .ib_size_alignment = props.ib_alignments[1].size,
   };

   /* Firmware versions. The feature versions aren't known from the KMD: use a fixed value. */
   info->me_fw_version = props.me_fw_version;
   info->me_fw_feature = 29;
   info->mec_fw_version = props.mec_fw_version;
   info->mec_fw_feature = 29;
   info->pfp_fw_version = props.pfp_fw_version;
   info->pfp_fw_feature = 29;

   /* Device identification. On Navi23 (RX 6600, driver 32.0.21045), the chip_rev field holds the
    * PCI subsystem ID instead. chip_rev only matters on GFX12, so ignore values that can't be a
    * revision.
    */
   dev.chip_rev = props.chip_rev <= 0xff ? props.chip_rev : 0;
   dev.external_rev = props.chip_external_rev;
   dev.family = props.family_id;
   dev.ids_flags = radv_wddm2_is_apu(props.family_id, props.chip_external_rev) ? AMDGPU_IDS_FLAGS_FUSION : 0;

   /* Max clocks in kHz. On the RX 6600, the memory clock is the one amdgpu reports (875 MHz for 14 Gbps
    * GDDR6), but the shader clock is the game clock (2044 MHz): the KMD doesn't report the boost clock.
    */
   dev.max_engine_clock = props.max_engine_clock_khz;
   dev.max_memory_clock = props.max_memory_clock_khz;

   /* Shader engines */
   dev.num_shader_engines = props.num_shader_engines;
   dev.num_shader_arrays_per_engine = props.num_shader_arrays_per_engine;
   dev.gpu_counter_freq = props.clock_crystal_freq_hz / 1000;
   dev.wave_front_size = props.wave_front_size;
   dev.num_shader_visible_vgprs = props.num_shader_visible_vgprs;
   dev.num_tcc_blocks = props.num_tcc_blocks;
   dev.num_rb_pipes = basic.num_rb_pipes;
   dev.enabled_rb_pipes_mask = basic.enabled_rb_pipes_mask;
   dev.enabled_rb_pipes_mask_hi = basic.enabled_rb_pipes_mask_hi;

   /* GS */
   dev.max_gs_waves_per_vgt = props.max_gs_waves_per_vgt;
   dev.gs_vgt_table_depth = props.gs_vgt_table_depth;
   dev.gs_prim_buffer_depth = props.gs_prim_buffer_depth;

   /* Caches */
   dev.num_sqc_per_wgp = props.num_sqc_per_wgp;
   dev.sqc_inst_cache_size = props.sqc_inst_cache_size;
   dev.sqc_data_cache_size = props.sqc_data_cache_size;
   dev.gl1c_cache_size = props.gl1c_cache_size;
   dev.gl2c_cache_size = props.gl2c_cache_size;
   dev.mall_size = (uint64_t)props.mall_size_mb * 1024 * 1024;

   /* Memory. The low 6 bits of large_page are log2 of the PTE fragment size in 4 KiB pages. */
   dev.pte_fragment_size = UINT64_C(4096) << (props.large_page & 0x3f);
   dev.vram_type = radv_wddm2_get_vram_type(basic.vram_type, verbose);
   dev.vram_bit_width = basic.vram_bit_width;
   dev.virtual_address_offset = props.va_start;
   dev.virtual_address_max = props.va_end;
   mem.vram.total_heap_size = props.vram_vis_size + props.vram_inv_size;
   mem.cpu_accessible_vram.total_heap_size = props.vram_vis_size;

   /* The KMD reports WGP masks per SE and SA: widen them to CU masks laid out like the amdgpu
    * kernel driver's cu_bitmap (SEs 4+ in columns 2 and 3).
    */
   const uint32_t num_se = MIN2(props.num_shader_engines, ARRAY_SIZE(props.wgp_bitmap));
   const uint32_t num_sa = MIN2(props.num_shader_arrays_per_engine, ARRAY_SIZE(props.wgp_bitmap[0]));
   for (uint32_t se = 0; se < num_se; se++) {
      for (uint32_t sa = 0; sa < num_sa; sa++) {
         const uint32_t idx = se / 4 * 2 + sa;
         dev.cu_bitmap[se % 4][idx] = util_widen_mask(props.wgp_bitmap[se][sa], props.num_cu_per_wgp);
         dev.cu_ao_bitmap[se % 4][idx] = util_widen_mask(props.wgp_ao_bitmap[se][sa], props.num_cu_per_wgp);
      }
   }

   /* Only gb_addr_config is known: set it and num_tile_pipes like ac_fill_tiling_info() does on GFX9+. */
   info->gb_addr_config = props.gb_addr_cfg;
   info->num_tile_pipes = 1 << G_0098F8_NUM_PIPES(info->gb_addr_config);

   /* The PCIe link isn't known from the KMD: assume PCIe 4.0 x16. */
   dev.pcie_gen = 4;
   dev.pcie_num_lanes = 16;

   info->has_timeline_syncobj = true;
   info->has_vm_always_valid = true;
   /* Enable all CUs. AMD_CU_MASK isn't supported: set_custom_cu_en_mask() is static in ac_gpu_info.c. */
   info->spi_cu_en = ~0;
   info->address32_hi = RADV_WDDM2_32BIT_HEAP_START >> 32;

   ac_fill_hw_ip_info(info, &dev, AMD_IP_GFX, &hw_ip_gfx);
   ac_fill_hw_ip_info(info, &dev, AMD_IP_COMPUTE, &hw_ip_compute);
   ac_identify_chip(info, &dev);
   ac_fill_memory_info(info, &dev, &mem);
   ac_fill_hw_info(info, &dev);
   ac_fill_feature_info(info, &dev);
   ac_fill_bug_info(info);

   /* The CP firmware versions in the KMD's private data read 0 (RX 6600, driver 32.0.21045), so
    * ac_fill_bug_info() treats every MEC firmware as one with the hang on task/mesh indirect draws
    * with a count of 0. The firmware comes with the KMD's driver package, and AMD's Vulkan driver
    * uses task shaders with it, so that hang is fixed there.
    */
   info->has_taskmesh_indirect0_bug = false;

   ac_fill_tess_info(info);
   ac_fill_compiler_info(info, &dev, cache_compat);

   /* The SMEM with NULL PRT workaround needs a VA bit that no other address has set: the heaps stay
    * below RADV_WDDM2_PRT_WA_CONTROL_BIT, and the addresses with that bit set hold the HIGH aliases
    * of sparse residency buffers. Like on amdgpu, that takes half of the sparse VA space. Without
    * enough VA space for it, the workaround is disabled.
    */
   if (info->compiler_info.has_smem_with_null_prt_bug) {
      if (info->virtual_address_max >= (2ull << RADV_WDDM2_PRT_WA_CONTROL_BIT) - 1) {
         info->address_prt_wa_control_bit = RADV_WDDM2_PRT_WA_CONTROL_BIT;
         info->sparse_va_size -= 1ull << RADV_WDDM2_PRT_WA_CONTROL_BIT;
      } else {
         info->compiler_info.has_smem_with_null_prt_bug = false;
      }
   }

   ac_get_default_max_submitted_ibs(info);
   ac_fill_attribute_ring_info(info);
   ac_fill_raster_config(info);
   ac_fill_scratch_info(info);

   return STATUS_SUCCESS;
}

static NTSTATUS
radv_wddm2_query_marketing_name(struct radv_wddm2_winsys *ws, char *name, size_t name_len)
{
   D3DKMT_ADAPTERREGISTRYINFO registry = {};
   NTSTATUS status =
      radv_wddm2_query_adapter_info(ws, KMTQAITYPE_ADAPTERREGISTRYINFO_RENDER, &registry, sizeof(registry));
   if (!NT_SUCCESS(status))
      return status;

   /* Converts the whole string, terminator included, or fails if it doesn't fit. */
   if (!WideCharToMultiByte(CP_UTF8, 0, registry.AdapterString, -1, name, (int)name_len, NULL, NULL))
      return STATUS_INVALID_PARAMETER;

   return STATUS_SUCCESS;
}

static uint64_t
radv_wddm2_winsys_query_value(struct radeon_winsys *rws, enum radeon_value_id value)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(rws);

   switch (value) {
   case RADEON_ALLOCATED_VRAM:
      return ws->alloc_tracker->allocated_vram;
   case RADEON_ALLOCATED_VRAM_VIS:
      return ws->alloc_tracker->allocated_vram_vis;
   case RADEON_ALLOCATED_GTT:
      return ws->alloc_tracker->allocated_gtt;
   case RADEON_VRAM_USAGE:
   case RADEON_VRAM_VIS_USAGE:
   case RADEON_GTT_USAGE: {
      D3DKMT_QUERYVIDEOMEMORYINFO mem_info = {
         .hAdapter = ws->adapter_h,
         .MemorySegmentGroup =
            value == RADEON_GTT_USAGE ? D3DKMT_MEMORY_SEGMENT_GROUP_NON_LOCAL : D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL,
      };
      if (!NT_SUCCESS(WDDM2_DISPATCH(QueryVideoMemoryInfo(&mem_info))))
         return 0;
      return mem_info.CurrentUsage;
   }

   case RADEON_TIMESTAMP: {
      /* The GPU clock counter of the GFX node. Timestamps the GPU writes count the crystal clock
       * (clock_crystal_freq), so convert the counter if the KMD reports another frequency for it.
       */
      D3DKMT_QUERYCLOCKCALIBRATION calibration = {
         .hAdapter = ws->adapter_h,
         .NodeOrdinal = ws->gfx_node,
      };
      if (!NT_SUCCESS(WDDM2_DISPATCH(QueryClockCalibration(&calibration))))
         return 0;

      const uint64_t counter = calibration.ClockData.GpuClockCounter;
      const uint64_t counter_freq = calibration.ClockData.GpuFrequency;
      const uint64_t freq = ws->gpu_info.clock_crystal_freq * 1000ull;
      if (!counter_freq || counter_freq == freq)
         return counter;
      return counter / counter_freq * freq + counter % counter_freq * freq / counter_freq;
   }

   default:
      /* The KMD reports none of the other values (clocks, eviction and page fault counts). */
      return 0;
   }
}

/* Debug hooks that RADV calls without checking for NULL, for features WDDM2 doesn't support: hang reports get no
 * file descriptor or registers, and SQTT captures and utrace fail cleanly.
 */
static int
radv_wddm2_winsys_get_fd(struct radeon_winsys *rws)
{
   return -1;
}

static bool
radv_wddm2_winsys_read_registers(struct radeon_winsys *rws, unsigned reg_offset, unsigned num_registers,
                                 uint32_t *out)
{
   return false;
}

static int
radv_wddm2_winsys_reserve_vmid(struct radeon_winsys *rws)
{
   return -1;
}

static void
radv_wddm2_winsys_unreserve_vmid(struct radeon_winsys *rws)
{
}

static bool
radv_wddm2_winsys_bo_wait_for_idle(struct radeon_winsys *rws, struct radeon_winsys_bo *bo)
{
   return false;
}

static simple_mtx_t alloc_trackers_lock = SIMPLE_MTX_INITIALIZER;
static struct list_head alloc_trackers = {&alloc_trackers, &alloc_trackers};

static struct radv_wddm2_alloc_tracker *
radv_wddm2_find_alloc_tracker_locked(LUID adapter_luid)
{
   list_for_each_entry (struct radv_wddm2_alloc_tracker, tracker, &alloc_trackers, link) {
      if (tracker->adapter_luid.LowPart == adapter_luid.LowPart &&
          tracker->adapter_luid.HighPart == adapter_luid.HighPart)
         return tracker;
   }
   return NULL;
}

static struct radv_wddm2_alloc_tracker *
radv_wddm2_alloc_tracker_acquire(LUID adapter_luid)
{
   simple_mtx_lock(&alloc_trackers_lock);
   struct radv_wddm2_alloc_tracker *tracker = radv_wddm2_find_alloc_tracker_locked(adapter_luid);
   if (!tracker) {
      tracker = calloc(1, sizeof(*tracker));
      if (tracker) {
         tracker->adapter_luid = adapter_luid;
         list_add(&tracker->link, &alloc_trackers);
      }
   }
   if (tracker)
      tracker->refcount++;
   simple_mtx_unlock(&alloc_trackers_lock);

   return tracker;
}

static void
radv_wddm2_alloc_tracker_release(struct radv_wddm2_alloc_tracker *tracker)
{
   simple_mtx_lock(&alloc_trackers_lock);
   if (--tracker->refcount == 0) {
      list_del(&tracker->link);
      free(tracker);
   }
   simple_mtx_unlock(&alloc_trackers_lock);
}

VkResult
radv_wddm2_winsys_query_heap_info(const struct vk_dx_adapter_info *adapter_info, struct radv_wddm2_heap_info *heap_info)
{
   memset(heap_info, 0, sizeof(*heap_info));

   simple_mtx_lock(&alloc_trackers_lock);
   const struct radv_wddm2_alloc_tracker *tracker = radv_wddm2_find_alloc_tracker_locked(adapter_info->adapter_luid);
   if (tracker) {
      heap_info->allocated_vram = p_atomic_read(&tracker->allocated_vram);
      heap_info->allocated_vram_vis = p_atomic_read(&tracker->allocated_vram_vis);
      heap_info->allocated_gtt = p_atomic_read(&tracker->allocated_gtt);
   }
   simple_mtx_unlock(&alloc_trackers_lock);

   D3DKMT_OPENADAPTERFROMLUID open_adapter = {
      .AdapterLuid = adapter_info->adapter_luid,
   };
   if (!NT_SUCCESS(WDDM2_DISPATCH(OpenAdapterFromLuid(&open_adapter))))
      return VK_ERROR_INITIALIZATION_FAILED;

   VkResult result = VK_SUCCESS;
   const D3DKMT_MEMORY_SEGMENT_GROUP groups[] = {D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL,
                                                 D3DKMT_MEMORY_SEGMENT_GROUP_NON_LOCAL};
   for (unsigned i = 0; i < ARRAY_SIZE(groups); i++) {
      /* hProcess is NULL: query the usage and budget of the calling process. */
      D3DKMT_QUERYVIDEOMEMORYINFO mem_info = {
         .hAdapter = open_adapter.hAdapter,
         .MemorySegmentGroup = groups[i],
         .PhysicalAdapterIndex = adapter_info->physical_adapter_index,
      };
      if (!NT_SUCCESS(WDDM2_DISPATCH(QueryVideoMemoryInfo(&mem_info)))) {
         result = VK_ERROR_INITIALIZATION_FAILED;
         break;
      }

      if (groups[i] == D3DKMT_MEMORY_SEGMENT_GROUP_LOCAL) {
         heap_info->local_usage = mem_info.CurrentUsage;
         heap_info->local_budget = mem_info.Budget;
      } else {
         heap_info->non_local_usage = mem_info.CurrentUsage;
         heap_info->non_local_budget = mem_info.Budget;
      }
   }

   const D3DKMT_CLOSEADAPTER close_adapter = {
      .hAdapter = open_adapter.hAdapter,
   };
   WDDM2_DISPATCH(CloseAdapter(&close_adapter));

   return result;
}

static void
radv_wddm2_winsys_destroy(struct radeon_winsys *rws)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(rws);

   if (ws->null_prt_bug.bo)
      ws->base.buffer_destroy(&ws->base, ws->null_prt_bug.bo);
   simple_mtx_destroy(&ws->null_prt_bug.lock);
   simple_mtx_destroy(&ws->wsi.lock);

   /* Wait for the pending allocation destructions, which free VA ranges. */
   util_queue_finish(&ws->destroy_queue);
   util_queue_destroy(&ws->destroy_queue);

   radv_wddm2_alloc_tracker_release(ws->alloc_tracker);

   radv_wddm2_destroy_paging_queue(ws);
   radv_wddm2_destroy_device(ws);
   radv_wddm2_close_adapter(ws);

   radv_winsys_bo_list_destroy(&ws->global_bo_list);
   radv_winsys_bo_log_destroy(&ws->bo_log);

   radv_wddm2_wsi_finish(ws);

   free(ws);
}

static uint32_t
radv_wddm2_winsys_get_wddm2_handle(struct radeon_winsys *rws)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(rws);

   return ws->device_h;
}

static struct util_sync_provider *
radv_wddm2_winsys_get_sync_provider(struct radeon_winsys *rws)
{
   return NULL;
}

static bool
radv_wddm2_winsys_query_gpuvm_fault(struct radeon_winsys *rws, struct radv_winsys_gpuvm_fault_info *fault_info)
{
   struct radv_wddm2_winsys *ws = radv_wddm2_winsys(rws);

   D3DKMT_GETDEVICESTATE get_state = {
      .hDevice = ws->device_h,
      .StateType = D3DKMT_DEVICESTATE_PAGE_FAULT,
   };
   if (unlikely(!NT_SUCCESS(WDDM2_DISPATCH(GetDeviceState(&get_state)))))
      return false;

   const D3DKMT_DEVICEPAGEFAULT_STATE *fault = &get_state.PageFaultState;
   if (!fault->FaultedVirtualAddress)
      return false;

   /* RADV decodes status as GCVM_L2_PROTECTION_FAULT_STATUS, which WDDM doesn't report: only set
    * its RW bit from the fault flags, and print the WDDM error code instead.
    */
   fault_info->addr = fault->FaultedVirtualAddress;
   fault_info->status = (fault->PageFaultFlags & DXGK_PAGE_FAULT_WRITE) ? S_00A130_RW(1) : 0;
   fault_info->vmhub = 0;

   fprintf(stderr, "radv/wddm2: page fault error 0x%x (device specific: 0x%x), flags 0x%x\n",
           fault->FaultErrorCode.GeneralErrorCode, fault->FaultErrorCode.DeviceSpecificCode, fault->PageFaultFlags);

   return true;
}

VkResult
radv_wddm2_winsys_query_info(const struct vk_dx_adapter_info *adapter_info, bool cache_compat, bool verbose,
                             struct radeon_info *info)
{
   VkResult result = VK_SUCCESS;

   /* A temporary winsys: the queries only need the adapter handle and LUID. */
   struct radv_wddm2_winsys *ws = calloc(1, sizeof(*ws));
   if (!ws)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   ws->adapter_luid = adapter_info->adapter_luid;
   if (!NT_SUCCESS(radv_wddm2_open_adapter(ws))) {
      free(ws);
      return VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   /* An adapter whose GPU info can't be queried (e.g. an unsupported GPU) isn't an error: the runtime
    * skips adapters for which VK_ERROR_INCOMPATIBLE_DRIVER is returned.
    */
   if (NT_SUCCESS(radv_wddm2_fill_gpu_info(ws, adapter_info, cache_compat, verbose)) &&
       NT_SUCCESS(
          radv_wddm2_query_marketing_name(ws, ws->gpu_info.marketing_name, sizeof(ws->gpu_info.marketing_name)))) {
      *info = ws->gpu_info;
   } else {
      result = VK_ERROR_INCOMPATIBLE_DRIVER;
   }

   radv_wddm2_close_adapter(ws);
   free(ws);
   return result;
}

VkResult
radv_wddm2_winsys_create(const struct vk_dx_adapter_info *adapter_info, const struct radeon_info *info,
                         const struct radv_wddm2_winsys_options *options, struct radeon_winsys **winsys)
{
   struct radv_wddm2_winsys *ws;
   VkResult result;
   NTSTATUS status;

   /* Each VkDevice gets its own winsys and D3DKMT device. A D3DKMT device is lost as a whole, unlike
    * an amdgpu context, so sharing one between VkDevices would make losing one lose all of them.
    */
   ws = calloc(1, sizeof(*ws));
   if (!ws)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   ws->adapter_luid = adapter_info->adapter_luid;
   ws->gpu_info = *info;
   ws->debug_all_bos = options->debug_all_bos;
   ws->debug_log_bos = options->debug_log_bos;
   ws->dump_ibs = options->dump_ibs;
   radv_winsys_bo_list_init(&ws->global_bo_list);
   radv_winsys_bo_log_init(&ws->bo_log, options->debug_log_bos, options->dump_bo_history);

   status = radv_wddm2_open_adapter(ws);
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: failed to open the adapter with LUID %08x:%08x (status 0x%08x).\n",
              (unsigned)adapter_info->adapter_luid.HighPart, (unsigned)adapter_info->adapter_luid.LowPart,
              (unsigned)status);
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail_alloc;
   }

   ws->hw_sch_enabled = radv_wddm2_query_hw_sch_enabled(ws);
   radv_wddm2_find_nodes(ws, adapter_info);

   D3DKMT_CREATEDEVICE create_device = {
      .hAdapter = ws->adapter_h,
   };
   status = WDDM2_DISPATCH(CreateDevice(&create_device));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: failed to create a device (status 0x%08x).\n", (unsigned)status);
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail_adapter;
   }
   ws->device_h = create_device.hDevice;

   D3DKMT_CREATEPAGINGQUEUE create_paging_queue = {
      .hDevice = ws->device_h,
   };
   status = WDDM2_DISPATCH(CreatePagingQueue(&create_paging_queue));
   if (!NT_SUCCESS(status)) {
      fprintf(stderr, "radv/wddm2: failed to create the paging queue (status 0x%08x).\n", (unsigned)status);
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail_device;
   }
   ws->paging_queue_h = create_paging_queue.hPagingQueue;
   ws->paging_fence_h = create_paging_queue.hSyncObject;

   if (!util_queue_init(&ws->destroy_queue, "wddm2_free", 64, 1, UTIL_QUEUE_INIT_RESIZE_IF_FULL, NULL)) {
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail_paging_queue;
   }

   ws->alloc_tracker = radv_wddm2_alloc_tracker_acquire(ws->adapter_luid);
   if (!ws->alloc_tracker) {
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail_destroy_queue;
   }

   simple_mtx_init(&ws->null_prt_bug.lock, mtx_plain);
   simple_mtx_init(&ws->wsi.lock, mtx_plain);

   ws->base.destroy = radv_wddm2_winsys_destroy;
   ws->base.query_value = radv_wddm2_winsys_query_value;
   ws->base.get_wddm2_handle = radv_wddm2_winsys_get_wddm2_handle;
   ws->base.get_sync_provider = radv_wddm2_winsys_get_sync_provider;
   ws->base.query_gpuvm_fault = radv_wddm2_winsys_query_gpuvm_fault;
   ws->base.get_fd = radv_wddm2_winsys_get_fd;
   ws->base.read_registers = radv_wddm2_winsys_read_registers;
   ws->base.reserve_vmid = radv_wddm2_winsys_reserve_vmid;
   ws->base.unreserve_vmid = radv_wddm2_winsys_unreserve_vmid;
   ws->base.bo_wait_for_idle = radv_wddm2_winsys_bo_wait_for_idle;
   radv_wddm2_bo_init_functions(ws);
   radv_wddm2_cs_init_functions(ws);

   *winsys = &ws->base;
   return VK_SUCCESS;

fail_destroy_queue:
   util_queue_destroy(&ws->destroy_queue);
fail_paging_queue:
   radv_wddm2_destroy_paging_queue(ws);
fail_device:
   radv_wddm2_destroy_device(ws);
fail_adapter:
   radv_wddm2_close_adapter(ws);
fail_alloc:
   radv_winsys_bo_log_destroy(&ws->bo_log);
   radv_winsys_bo_list_destroy(&ws->global_bo_list);
   free(ws);
   return result;
}
