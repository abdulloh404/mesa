/*
 * Copyright 2025 Schrödinger, Inc.
 * SPDX-License-Identifier: MIT
 */

#ifndef KK_ACCELERATION_STRUCTURE
#define KK_ACCELERATION_STRUCTURE 1

#include "kosmickrisp/bridge/mtl_acceleration_structure.h"
#include "kosmickrisp/bridge/mtl_format.h"
#include "kosmickrisp/bridge/mtl_types.h"

#include "kk_private.h"

#include "util/u_dynarray.h"
#include "vk_acceleration_structure.h"

struct kk_cmd_buffer;

struct acceleration_structure_header {
   /* Metal runtime fields - do not modify */
   uint64_t acceleration_structure_resource_id;
   uint64_t address_of_instance_contributions;
   uint64_t pad0[4]; /* Reserved by Metal */
   uint32_t dispatch_thread_groups_indirect_arguments[3];

   /* Extra data for Vulkan features not in Metal */
   uint32_t padding_for_alignment; /* Just in case -- padding to next 64 bits */
   uint64_t sbt_offsets_buffer_address; /* GPU address of SBT offsets buffer
                                           (uint32_t array) - TLAS only */
   uint32_t instance_count;             /* Number of instances in TLAS */
   uint32_t geometry_count;             /* Number of geometries in BLAS */
   uint64_t
      geometry_flags_buffer_address; /* GPU address of geometry flags buffer
                                        (uint8_t array) - BLAS only */
   uint64_t
      instance_geom_flags_buffers_address; /* GPU address of per-instance
                                              geometry flags buffers (uint64_t
                                              array) - TLAS only */
   uint64_t instance_flags_address; /* GPU address of instance opacity flags
                                       (uint8_t array: bit0=FORCE_OPAQUE,
                                       bit1=FORCE_NON_OPAQUE) - TLAS only */
};

struct kk_acceleration_structure {
   struct vk_acceleration_structure vk;

   /* MTL handle for AS */
   mtl_acceleration_structure *mtl_handle;

   /* Heap where AS is backed */
   mtl_heap *heap;

   /* GPU Resource ID of the Acceleration Structure */
   uint64_t gpu_resource_id;

   /* Side-buffer for SBT offsets (indexed by instance_id) */
   /* Content: maps instance_id -> sbt_offset (uint32_t) */
   mtl_buffer *instance_sbt_offsets_buffer;

   /* [TLAS] Content: maps instance_id -> geometry_flags_buffer_address
    * (uint64_t) */
   mtl_buffer *instance_geom_flags_buffers;

   /* Content: maps instance_id -> opacity flags (uint8_t) */
   /* bit0: FORCE_OPAQUE */
   /* bit1: FORCE_NON_OPAQUE */
   mtl_buffer *instance_flags;

   uint32_t instance_count; /* Number of instances in TLAS */

   /* Content: maps instance_id -> BLAS device address (uint64_t).  This is
    * produced by the instance-conversion shader so GPU-written instance data
    * is observed at execution time. */
   mtl_buffer *instance_blas_handles_buffer;

   /* Side-buffer for geometry flags (indexed by geometry_id) - BLAS only */
   /* Content: maps geometry_id -> flags (uint8_t) */
   /* bit0: VK_GEOEMTRY_OPAQUE_BIT_KHR */
   mtl_buffer *geometry_flags_buffer;

   /* Number of geometries in BLAS */
   uint32_t geometry_count;

   /* Header buffer for bindless access */
   mtl_buffer *header_buffer;      /* Buffer containing encoded AS descriptor */
   VkDeviceAddress header_address; /* GPU Address of the header buffer */

   /* Metadata buffers may be replaced by rebuild, copy, or deserialize
    * commands while earlier recorded work can still reference them. A
    * superseded generation is handed to the command buffer that replaces it
    * and released from that submission's Metal feedback callback. Whatever is
    * still current is released when the acceleration structure is destroyed. */
   struct util_dynarray metadata_buffers;
};

void kk_acceleration_structure_track_metadata_buffer(
   struct kk_acceleration_structure *accel, mtl_buffer *buffer);

/* Hands every metadata buffer generation currently owned by accel to cmd.
 * Call before recording a command that replaces accel's side tables so the
 * old generations stop accumulating on the acceleration structure. */
void kk_acceleration_structure_retire_metadata_buffers(
   struct kk_cmd_buffer *cmd, struct kk_acceleration_structure *accel);

VK_DEFINE_NONDISP_HANDLE_CASTS(kk_acceleration_structure, vk.base,
                               VkAccelerationStructureKHR,
                               VK_OBJECT_TYPE_ACCELERATION_STRUCTURE_KHR)

#endif /* KK_ACCELERATION_STRUCTURE */
