
#include "freedreno_perfcntr_priv.h"

#include "util/hash_table.h"
#include "util/ralloc.h"

#define __user
#include "kgsl/msm_kgsl.h"
#include "a5xx_perfcntrs.json.kgsl.h"
#include "a6xx_perfcntrs.json.kgsl.h"
#include "a7xx_perfcntrs.json.kgsl.h"
#include "a8xx_perfcntrs.json.kgsl.h"

#include <sys/ioctl.h>

struct fd_perfcntr_state_kgsl {
   struct fd_perfcntr_state base;

   simple_mtx_t lock;
   /* maps counter to fd_perfcntr_counter_state: */
   struct hash_table *counter_state;
};

static unsigned
kgsl_perfcntr_group_for_group_index(const struct fd_dev_id *id, int group_idx)
{
   switch (fd_dev_gen(id)) {
   case 5:
      return a5xx_perfcntr_kgsl_groups_map[group_idx];
   case 6:
      return a6xx_perfcntr_kgsl_groups_map[group_idx];
   case 7:
      return a7xx_perfcntr_kgsl_groups_map[group_idx];
   case 8:
      return a8xx_perfcntr_kgsl_groups_map[group_idx];
   default:
      break;
   }

   return 0xffff;
}

static inline int
kgsl_perfcounter_ioctl(int fd, unsigned long op, void *data)
{
   int ret;
   do {
      ret = ioctl(fd, op, data);
   } while (ret < 0 && errno == EINTR);
   return ret;
}

static inline int
kgsl_perfcounter_get_ioctl(int fd, struct kgsl_perfcounter_get *get)
{
   return kgsl_perfcounter_ioctl(fd, IOCTL_KGSL_PERFCOUNTER_GET, get);
}

static inline int
kgsl_perfcounter_put_ioctl(int fd, struct kgsl_perfcounter_put *put)
{
   return kgsl_perfcounter_ioctl(fd, IOCTL_KGSL_PERFCOUNTER_PUT, put);
}

static struct fd_perfcntr_state *
fd_perfcntr_state_kgsl_alloc(const struct fd_perfcntr_state_iface *iface,
                             const struct fd_dev_id *id, int fd)
{
   const struct fd_perfcntr_group *groups;
   unsigned nr_groups;

   groups = fd_perfcntrs(id, &nr_groups);
   if (!groups)
      return NULL;

   struct fd_perfcntr_state_kgsl *perfcntrs = rzalloc(NULL, struct fd_perfcntr_state_kgsl);
   if (!perfcntrs)
      return NULL;

   perfcntrs->base.iface = iface;
   perfcntrs->base.fd = fd;
   perfcntrs->base.id = id;
   perfcntrs->base.nr_groups = nr_groups;
   perfcntrs->base.groups = groups;

   simple_mtx_init(&perfcntrs->lock, mtx_plain);
   perfcntrs->counter_state = _mesa_pointer_hash_table_create(perfcntrs);
   if (!perfcntrs->counter_state) {
      ralloc_free(perfcntrs);
      return NULL;
   }

   return &perfcntrs->base;
}

static void
fd_perfcntr_state_kgsl_free(struct fd_perfcntr_state *_perfcntrs)
{
   struct fd_perfcntr_state_kgsl *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_kgsl, base);

   hash_table_foreach(perfcntrs->counter_state, entry) {
      struct fd_perfcntr_counter_state *state = entry->data;
      struct kgsl_perfcounter_put put = {
         .groupid = kgsl_perfcntr_group_for_group_index(perfcntrs->base.id, state->group),
         .countable = state->countable,
      };

      kgsl_perfcounter_put_ioctl(perfcntrs->base.fd, &put);
   }

   ralloc_free(perfcntrs);
}

static bool
fd_perfcntr_state_kgsl_has_reservation(struct fd_perfcntr_state *perfcntrs)
{
   return false;
}

static const struct fd_perfcntr_counter *
fd_perfcntr_state_kgsl_reserve(struct fd_perfcntr_state *_perfcntrs,
                               const struct fd_perfcntr_group *group,
                               const struct fd_perfcntr_countable *countable)
{
   struct fd_perfcntr_state_kgsl *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_kgsl, base);
   int group_idx = find_group_idx(&perfcntrs->base, group);
   int countable_idx = find_countable_idx(group, countable);

   simple_mtx_lock(&perfcntrs->lock);

   const struct fd_perfcntr_counter *counter = NULL;
   for (unsigned i = 0; i < group->num_counters; ++i) {
      struct hash_entry *e = _mesa_hash_table_search(perfcntrs->counter_state, &group->counters[i]);
      if (!e)
         continue;

      struct fd_perfcntr_counter_state *state = e->data;
      if (state->group == group_idx && state->countable == countable_idx) {
         ++state->nr_users;
         counter = &group->counters[i];
         break;
      }
   }

   if (counter) {
      simple_mtx_unlock(&perfcntrs->lock);
      return counter;
   }

   struct kgsl_perfcounter_get get = {
      .groupid = kgsl_perfcntr_group_for_group_index(perfcntrs->base.id, group_idx),
      .countable = countable_idx,
   };

   int ret = kgsl_perfcounter_get_ioctl(perfcntrs->base.fd, &get);
   if (ret) {
      simple_mtx_unlock(&perfcntrs->lock);
      return NULL;
   }

   int counter_idx;
   for (unsigned i = 0; i < group->num_counters; ++i) {
      if (group->counters[i].counter_reg_lo == get.offset &&
         group->counters[i].counter_reg_hi == get.offset_hi) {
         counter = &group->counters[i];
         counter_idx = i;
         break;
      }
   }

   if (!counter) {
      struct kgsl_perfcounter_put put = {
         .groupid = get.groupid,
         .countable = get.countable,
      };
      kgsl_perfcounter_put_ioctl(perfcntrs->base.fd, &put);

      simple_mtx_unlock(&perfcntrs->lock);
      return NULL;
   }

   struct fd_perfcntr_counter_state *state = rzalloc(perfcntrs, struct fd_perfcntr_counter_state);
   state->group = group_idx;
   state->counter = counter_idx;
   state->countable = countable_idx;
   _mesa_hash_table_insert(perfcntrs->counter_state, counter, state);

   state->nr_users++;

   simple_mtx_unlock(&perfcntrs->lock);
   return counter;
}

static void
fd_perfcntr_state_kgsl_release(struct fd_perfcntr_state *_perfcntrs,
                               const struct fd_perfcntr_counter *counter)
{
   if (!counter)
      return;

   struct fd_perfcntr_state_kgsl *perfcntrs = container_of(_perfcntrs, struct fd_perfcntr_state_kgsl, base);

   simple_mtx_lock(&perfcntrs->lock);
   struct hash_entry *e = _mesa_hash_table_search(perfcntrs->counter_state, counter);
   if (!e) {
      simple_mtx_unlock(&perfcntrs->lock);
      return;
   }

   struct fd_perfcntr_counter_state *state = e->data;
   assert(state->nr_users > 0);
   if (--state->nr_users == 0) {
      struct kgsl_perfcounter_put put = {
         .groupid = kgsl_perfcntr_group_for_group_index(perfcntrs->base.id, state->group),
         .countable = state->countable,
      };

      _mesa_hash_table_remove(perfcntrs->counter_state, e);
      ralloc_free(state);

      kgsl_perfcounter_put_ioctl(perfcntrs->base.fd, &put);
   }

   simple_mtx_unlock(&perfcntrs->lock);
}

const struct fd_perfcntr_state_iface fd_perfcntr_state_kgsl_iface = {
   .alloc = fd_perfcntr_state_kgsl_alloc,
   .free = fd_perfcntr_state_kgsl_free,
   .has_reservation = fd_perfcntr_state_kgsl_has_reservation,
   .reserve = fd_perfcntr_state_kgsl_reserve,
   .release = fd_perfcntr_state_kgsl_release,
};
