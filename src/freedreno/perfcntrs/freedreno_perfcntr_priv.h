/*
 * Copyright © 2019 Rob Clark <robclark@freedesktop.org>
 * SPDX-License-Identifier: MIT
 *
 * Authors:
 *    Rob Clark <robclark@freedesktop.org>
 */

#ifndef FREEDRENO_PERFCNTR_PRIV_H_
#define FREEDRENO_PERFCNTR_PRIV_H_

#include "freedreno_perfcntr.h"

#include "util/bitset.h"
#include "util/simple_mtx.h"

#include "drm-uapi/msm_drm.h"

struct fd_perfcntr_state_iface {
   struct fd_perfcntr_state * (*alloc)(const struct fd_perfcntr_state_iface *iface,
                                       const struct fd_dev_id *id, int fd);
   void (*free)(struct fd_perfcntr_state *perfcntrs);

   bool (*has_reservation)(struct fd_perfcntr_state *perfcntrs);
   const struct fd_perfcntr_counter * (*reserve)(struct fd_perfcntr_state *perfcntrs,
                                                 const struct fd_perfcntr_group *group,
                                                 const struct fd_perfcntr_countable *countable);
   void (*release)(struct fd_perfcntr_state *perfcntrs,
                   const struct fd_perfcntr_counter *counter);
};

/**
 * Helper to manage assigning counters, tracking if there are multiple users
 * for the same countable (to avoid assigning duplicate counters for the
 * same countable, etc)
 */
struct fd_perfcntr_state {
   const struct fd_perfcntr_state_iface *iface;

   int fd;
   const struct fd_dev_id *id;

   unsigned nr_groups;
   const struct fd_perfcntr_group *groups;
};

struct fd_perfcntr_counter_state {
   int group;
   int counter;
   int countable;
   unsigned nr_users;
};

static inline int
find_group_idx(struct fd_perfcntr_state *perfcntrs,
               const struct fd_perfcntr_group *group)
{
   for (unsigned i = 0; i < perfcntrs->nr_groups; i++)
      if (&perfcntrs->groups[i] == group)
         return i;
   UNREACHABLE("invalid group");
}

static inline int
find_countable_idx(const struct fd_perfcntr_group *group,
                   const struct fd_perfcntr_countable *countable)
{
   for (unsigned i = 0; i < group->num_countables; i++)
      if (&group->countables[i] == countable)
         return i;
   UNREACHABLE("invalid countable");
}

#endif /* FREEDRENO_PERFCNTR_PRIV_H_ */
