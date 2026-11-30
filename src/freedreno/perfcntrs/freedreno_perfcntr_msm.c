
#include "freedreno_perfcntr_priv.h"

#include "util/hash_table.h"
#include "util/libdrm.h"
#include "util/ralloc.h"

#include "drm-uapi/msm_drm.h"
#include "freedreno_common.h"

#define MAX_COUNTERS_PER_GROUP 32
typedef BITSET_DECLARE(assigned_counters_t, MAX_COUNTERS_PER_GROUP);

struct fd_perfcntr_state_msm {
   struct fd_perfcntr_state base;

   simple_mtx_t lock;

   struct drm_msm_perfcntr_group *group_configs;
   struct drm_msm_perfcntr_config config;

   /* bitmask of assigned counters per group: */
   assigned_counters_t *assigned_counters;

   /* maps counter to fd_perfcntr_counter_state: */
   struct hash_table *counter_state;
};

static int
update_reserved_counters(struct fd_perfcntr_state_msm *perfcntrs)
{
#ifdef HAVE_LIBDRM
   /* If no kernel support, just carry on and assume we can use all counters: */
   if (perfcntrs->base.fd < 0)
      return 0;

   return drmIoctl(perfcntrs->base.fd, DRM_IOCTL_MSM_PERFCNTR_CONFIG, &perfcntrs->config);
#else
   return 0;
#endif
}

static int
update_group_counters(struct fd_perfcntr_state_msm *perfcntrs, int group_idx)
{
   int ret = 0;

   /* Update reserved config with kernel if it changes.  We might not
    * be assiging/releasing the last counter (and we cannot feasibly
    * re-map existing assigned counters to compact away gaps in the
    * used counters, as cmdstream might already
    * be built encoding the other assigned counters), but if we do
    * let the kernel know:
    */
   unsigned nr = BITSET_LAST_BIT(perfcntrs->assigned_counters[group_idx]);
   if (nr != perfcntrs->group_configs[group_idx].nr_countables) {
      perfcntrs->group_configs[group_idx].nr_countables = nr;
      ret = update_reserved_counters(perfcntrs);
   }

   return ret;
}

static struct fd_perfcntr_state *
fd_perfcntr_state_msm_alloc(const struct fd_perfcntr_state_iface *iface,
                            const struct fd_dev_id *id, int fd)
{
   const struct fd_perfcntr_group *groups;
   unsigned nr_groups;

   groups = fd_perfcntrs(id, &nr_groups);
   if (!groups)
      return NULL;

   struct fd_perfcntr_state_msm *perfcntrs = rzalloc(NULL, struct fd_perfcntr_state_msm);
   if (!perfcntrs)
      return NULL;

   perfcntrs->base.iface = iface;
   perfcntrs->base.fd = fd;
   perfcntrs->base.id = id;
   perfcntrs->base.nr_groups = nr_groups;
   perfcntrs->base.groups = groups;

   simple_mtx_init(&perfcntrs->lock, mtx_plain);

   perfcntrs->group_configs =
      rzalloc_array(perfcntrs, struct drm_msm_perfcntr_group, nr_groups);
   if (!perfcntrs->group_configs) {
      ralloc_free(perfcntrs);
      return NULL;
   }

   for (unsigned i = 0; i < nr_groups; i++) {
      assert(strlen(groups[i].name) < sizeof(perfcntrs->group_configs[i].group_name));
      strcpy(perfcntrs->group_configs[i].group_name, groups[i].name);
   }

   perfcntrs->config = (struct drm_msm_perfcntr_config) {
      .nr_groups = nr_groups,
      .groups = VOID2U64(perfcntrs->group_configs),
      .group_stride = sizeof(struct drm_msm_perfcntr_group),
   };

   perfcntrs->assigned_counters = rzalloc_array(perfcntrs, assigned_counters_t, nr_groups);
   if (!perfcntrs->assigned_counters) {
      ralloc_free(perfcntrs);
      return NULL;
   }

   perfcntrs->counter_state = _mesa_pointer_hash_table_create(perfcntrs);
   if (!perfcntrs->counter_state) {
      ralloc_free(perfcntrs);
      return NULL;
   }

   /* Probe for kernel PERFCNTR_CONFIG support with empty config: */
   if (update_reserved_counters(perfcntrs))
      perfcntrs->base.fd = -1;

   return &perfcntrs->base;
}

static void
fd_perfcntr_state_msm_free(struct fd_perfcntr_state *_perfcntrs)
{
   struct fd_perfcntr_state_msm *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_msm, base);
   perfcntrs->config.nr_groups = 0;
   update_reserved_counters(perfcntrs);
   ralloc_free(perfcntrs);
}

static bool
fd_perfcntr_state_msm_has_reservation(struct fd_perfcntr_state *perfcntrs)
{
   return perfcntrs->fd >= 0;
}

static const struct fd_perfcntr_counter *
fd_perfcntr_state_msm_reserve(struct fd_perfcntr_state *_perfcntrs,
                              const struct fd_perfcntr_group *group,
                              const struct fd_perfcntr_countable *countable)
{
   struct fd_perfcntr_state_msm *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_msm, base);
   struct fd_perfcntr_counter_state *state = NULL;
   int c, g = find_group_idx(&perfcntrs->base, group);

   simple_mtx_lock(&perfcntrs->lock);

   /* Check if requested countable is already configured: */
   if (countable) {
      BITSET_FOREACH_SET (c, perfcntrs->assigned_counters[g],
                          MAX_COUNTERS_PER_GROUP) {
         struct hash_entry *e =
            _mesa_hash_table_search(perfcntrs->counter_state, &group->counters[c]);

         assert(e);
         struct fd_perfcntr_counter_state *s = e->data;

         if (s->countable >= 0 &&
             &group->countables[s->countable] == countable) {
            state = s;
            break;
         }
      }
   }

   /* If we didn't find a counter assigned to this countable, assign a new one: */
   if (!state) {
      assigned_counters_t *assigned_counters = &perfcntrs->assigned_counters[g];

      /* Pick lowest #ed unassigned counter: */
      assigned_counters_t free_counters;
      memcpy(free_counters, *assigned_counters, sizeof(free_counters));
      BITSET_NOT(free_counters);

      c = BITSET_FFS(free_counters) - 1;
      assert(c >= 0);

      if (c < group->num_counters) {
         state = rzalloc(perfcntrs, struct fd_perfcntr_counter_state);
         state->group = g;
         state->counter = c;
         state->countable = countable ? find_countable_idx(group, countable) : -1;

         assert(!BITSET_TEST(*assigned_counters, state->counter));

         BITSET_SET(*assigned_counters, state->counter);

         if (update_group_counters(perfcntrs, state->group)) {
            BITSET_CLEAR(*assigned_counters, state->counter);
            ralloc_free(state);
            state = NULL;
         } else {
            _mesa_hash_table_insert(perfcntrs->counter_state,
                                    &group->counters[state->counter],
                                    state);
         }
      }
   }

   if (state)
      state->nr_users++;

   simple_mtx_unlock(&perfcntrs->lock);

   if (!state)
      return NULL;

   return &group->counters[state->counter];
}

static void
fd_perfcntr_state_msm_release(struct fd_perfcntr_state *_perfcntrs,
                              const struct fd_perfcntr_counter *counter)
{
   struct fd_perfcntr_state_msm *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_msm, base);

   simple_mtx_lock(&perfcntrs->lock);
   struct hash_entry *e = _mesa_hash_table_search(perfcntrs->counter_state, counter);
   if (e) {
      struct fd_perfcntr_counter_state *state = e->data;

      assert(state->nr_users > 0);

      if (--state->nr_users == 0) {
         /* dropping last user of the counter: */
         _mesa_hash_table_remove(perfcntrs->counter_state, e);

         assigned_counters_t *assigned_counters =
            &perfcntrs->assigned_counters[state->group];

         assert(BITSET_TEST(*assigned_counters, state->counter));

         BITSET_CLEAR(*assigned_counters, state->counter);
         update_group_counters(perfcntrs, state->group);

         ralloc_free(state);
      }
   }
   simple_mtx_unlock(&perfcntrs->lock);
}

const struct fd_perfcntr_state_iface fd_perfcntr_state_msm_iface = {
   .alloc = fd_perfcntr_state_msm_alloc,
   .free = fd_perfcntr_state_msm_free,
   .has_reservation = fd_perfcntr_state_msm_has_reservation,
   .reserve = fd_perfcntr_state_msm_reserve,
   .release = fd_perfcntr_state_msm_release,
};
