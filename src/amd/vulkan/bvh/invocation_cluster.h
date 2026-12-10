/*
 * Copyright © 2025 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_BVH_INVOCATION_CLUSTER_H
#define RADV_BVH_INVOCATION_CLUSTER_H

typedef struct radv_invocation_cluster {
   uint32_t invocation_index;
   uint32_t cluster_index;
   uint32_t cluster_size;
} radv_invocation_cluster;

/* cluster_size has to be a power of two and <32. */
void
radv_invocation_cluster_init(struct radv_invocation_cluster *cluster, uint32_t cluster_size)
{
   unsigned subgroup_invoc = load_subgroup_invocation();
   cluster->invocation_index = subgroup_invoc & (cluster_size - 1);
   cluster->cluster_index = subgroup_invoc / cluster_size;
   cluster->cluster_size = cluster_size;
}

#define radv_read_invocation(cluster, index, value)                                                                    \
   shuffle(value, ((uint32_t)load_subgroup_invocation() & (~((cluster)->cluster_size - 1))) + index)

uint32_t
radv_ballot(struct radv_invocation_cluster *cluster, bool value)
{
   unsigned subgroup_invoc = load_subgroup_invocation();
   unsigned4 ballot = ballot(value);
   uint64_t ballot64 = op_pack_64_2x32(ballot.xy);
   uint32_t cluster_shift = subgroup_invoc & (~(cluster->cluster_size - 1));
   return (uint32_t)((ballot64 >> cluster_shift) & ((1u << cluster->cluster_size) - 1));
}

uint32_t
radv_first_active_invocation(struct radv_invocation_cluster *cluster)
{
   return op_find_lsb(radv_ballot(cluster, true));
}

#endif
