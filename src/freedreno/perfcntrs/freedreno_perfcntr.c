/*
 * Copyright © 2019 Rob Clark <robclark@freedesktop.org>
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Rob Clark <robclark@freedesktop.org>
 */

#include <stddef.h>

#include "util/hash_table.h"
#include "util/libdrm.h"
#include "util/ralloc.h"

#include "freedreno_common.h"
#include "freedreno_perfcntr_priv.h"

extern const struct fd_perfcntr_group a2xx_perfcntr_groups[];
extern const unsigned a2xx_num_perfcntr_groups;

extern const struct fd_perfcntr_group a5xx_perfcntr_groups[];
extern const unsigned a5xx_num_perfcntr_groups;

extern const struct fd_perfcntr_group a6xx_perfcntr_groups[];
extern const unsigned a6xx_num_perfcntr_groups;

extern const struct fd_perfcntr_group a7xx_perfcntr_groups[];
extern const unsigned a7xx_num_perfcntr_groups;

extern const struct fd_perfcntr_group a8xx_perfcntr_groups[];
extern const unsigned a8xx_num_perfcntr_groups;

const struct fd_perfcntr_group *
fd_perfcntrs(const struct fd_dev_id *id, unsigned *count)
{
   switch (fd_dev_gen(id)) {
   case 2:
      *count = a2xx_num_perfcntr_groups;
      return a2xx_perfcntr_groups;
   case 5:
      *count = a5xx_num_perfcntr_groups;
      return a5xx_perfcntr_groups;
   case 6:
      *count = a6xx_num_perfcntr_groups;
      return a6xx_perfcntr_groups;
   case 7:
      *count = a7xx_num_perfcntr_groups;
      return a7xx_perfcntr_groups;
   case 8:
      *count = a8xx_num_perfcntr_groups;
      return a8xx_perfcntr_groups;
   default:
      *count = 0;
      return NULL;
   }
}

#ifdef FD_PERFCNTR_MSM
extern const struct fd_perfcntr_state_iface fd_perfcntr_state_msm_iface;
#endif
#ifdef FD_PERFCNTR_KGSL
extern const struct fd_perfcntr_state_iface fd_perfcntr_state_kgsl_iface;
#endif

struct fd_perfcntr_state *
fd_perfcntr_state_alloc(const struct fd_dev_id *id, int fd,
                        enum fd_perfcntr_state_backend_type backend_type)
{
   const struct fd_perfcntr_state_iface *iface = NULL;
   switch (backend_type) {
#ifdef FD_PERFCNTR_MSM
   case fd_perfcntr_state_backend_msm:
      iface = &fd_perfcntr_state_msm_iface;
      break;
#endif
#ifdef FD_PERFCNTR_KGSL
   case fd_perfcntr_state_backend_kgsl:
      iface = &fd_perfcntr_state_kgsl_iface;
      break;
#endif
   default:
      return NULL;
   }

   return iface->alloc(iface, id, fd);
}

void
fd_perfcntr_state_free(struct fd_perfcntr_state *perfcntrs)
{
   if (!perfcntrs)
      return;

   perfcntrs->iface->free(perfcntrs);
}

/**
 * Does KMD support perfcntr reservation (ie. PERFCNTR_CONFIG)
 */
bool
fd_perfcntr_has_reservation(struct fd_perfcntr_state *perfcntrs)
{
   return perfcntrs->iface->has_reservation(perfcntrs);
}

const struct fd_perfcntr_counter *
fd_perfcntr_reserve(struct fd_perfcntr_state *perfcntrs,
                    const struct fd_perfcntr_group *group,
                    const struct fd_perfcntr_countable *countable)
{
   return perfcntrs->iface->reserve(perfcntrs, group, countable);
}

void
fd_perfcntr_release(struct fd_perfcntr_state *perfcntrs,
                    const struct fd_perfcntr_counter *counter)
{
   if (!counter)
      return;

   perfcntrs->iface->release(perfcntrs, counter);
}

extern const struct fd_derived_counter_perfcntr a7xx_derived_counter_perfcntrs[];
extern const struct fd_derived_counter *a7xx_derived_counters[];
extern const unsigned a7xx_num_derived_counters;

const struct fd_derived_counter **
fd_derived_counters(const struct fd_dev_id *id, unsigned *count)
{
   switch (fd_dev_gen(id)) {
   case 7:
      *count = a7xx_num_derived_counters;
      return a7xx_derived_counters;
   default:
      *count = 0;
      return NULL;
   }
}

void
fd_reserve_derived_counter_collection(struct fd_perfcntr_state *perfcntrs, struct fd_derived_counter_collection *collection)
{
   const struct fd_derived_counter_perfcntr *derived_counter_perfcntrs = NULL;
   const struct fd_dev_id *id = perfcntrs->id;

   switch (fd_dev_gen(id)) {
   case 7:
      derived_counter_perfcntrs = a7xx_derived_counter_perfcntrs;
      break;
   default:
      return;
   }

   /* The provided collection should already specify the derived counters that will be measured.
    * This function will set up enabled_perfcntrs_map and enabled_perfcntrs array so that each
    * used DERIVED_COUNTER_PERFCNTR_* enum value will map to the corresponding index in the
    * array where the relevant fd_perfcntr_counter and fd_perfcntr_countable are stored.
    */

   collection->num_enabled_perfcntrs = 0;
   memset(collection->enabled_perfcntrs_map, 0xff, ARRAY_SIZE(collection->enabled_perfcntrs_map));

   for (unsigned i = 0; i < collection->num_counters; ++i) {
      const struct fd_derived_counter *counter = collection->counters[i];

      for (unsigned j = 0; j < counter->num_perfcntrs; ++j) {
         uint8_t perfcntr = counter->perfcntrs[j];
         collection->enabled_perfcntrs_map[perfcntr] = 0x00;
      }
   }

   /* Note if CP_ALWAYS_COUNT is enabled. This is the zero-index perfcntr. */
   collection->cp_always_count_enabled = !collection->enabled_perfcntrs_map[0];

   for (unsigned i = 0; i < ARRAY_SIZE(collection->enabled_perfcntrs_map); ++i) {
      if (collection->enabled_perfcntrs_map[i] == 0xff)
         continue;

      uint8_t enabled_perfcntr_index = collection->num_enabled_perfcntrs++;
      collection->enabled_perfcntrs_map[i] = enabled_perfcntr_index;

      const struct fd_perfcntr_group *group =
         fd_perfcntrs_group(perfcntrs->id, derived_counter_perfcntrs[i].group);
      const struct fd_perfcntr_countable *countable =
         fd_perfcntrs_countable(group, derived_counter_perfcntrs[i].countable);
      const struct fd_perfcntr_counter *counter =
         fd_perfcntr_reserve(perfcntrs, group, countable);

      collection->enabled_perfcntrs[enabled_perfcntr_index].counter = counter;
      collection->enabled_perfcntrs[enabled_perfcntr_index].countable = countable->selector;
   }

   const struct fd_dev_info *info = fd_dev_info_raw(id);
   switch (fd_dev_gen(id)) {
   case 7:
      collection->derivation_context.a7xx.number_of_usptp = info->num_sp_cores * 2;
      collection->derivation_context.a7xx.number_of_alus_per_usptp = 128;
      break;
   default:
      break;
   }
}

void
fd_release_derived_counter_collection(struct fd_perfcntr_state *perfcntrs, struct fd_derived_counter_collection *collection)
{
   for (unsigned i = 0; i < collection->num_enabled_perfcntrs; i++)
      fd_perfcntr_release(perfcntrs, collection->enabled_perfcntrs[i].counter);
}
