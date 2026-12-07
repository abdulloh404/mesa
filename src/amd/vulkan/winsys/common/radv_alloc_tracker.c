/*
 * Copyright (C) 2016 Red Hat.
 * Copyright (C) 2016 Bas Nieuwenhuizen
 * SPDX-License-Identifier: MIT
 */

#include "radv_alloc_tracker.h"
#include "util/hash_table.h"
#include "util/simple_mtx.h"
#include <stdlib.h>

static uint32_t
tracker_key_hash(const void *key)
{
   return _mesa_hash_data(key, sizeof(struct radv_alloc_tracker_key));
}

static bool
tracker_key_equal(const void *a, const void *b)
{
   const struct radv_alloc_tracker_key *ka = a, *kb = b;
   return ka->backend == kb->backend && ka->id == kb->id;
}

static simple_mtx_t tracker_mutex = SIMPLE_MTX_INITIALIZER;
static struct hash_table *alloc_trackers = NULL;

struct radv_alloc_tracker *
radv_alloc_tracker_acquire(enum radv_alloc_tracker_backend backend, uint64_t id)
{
   struct radv_alloc_tracker *tracker = NULL;
   const struct radv_alloc_tracker_key key = {backend, id};

   simple_mtx_lock(&tracker_mutex);

   if (!alloc_trackers)
      alloc_trackers = _mesa_hash_table_create(NULL, tracker_key_hash, tracker_key_equal);
   if (!alloc_trackers) {
      simple_mtx_unlock(&tracker_mutex);
      return NULL;
   }

   struct hash_entry *entry = _mesa_hash_table_search(alloc_trackers, &key);
   if (entry) {
      tracker = entry->data;
      tracker->refcount++;
   } else {
      tracker = calloc(1, sizeof(*tracker));
      if (!tracker) {
         simple_mtx_unlock(&tracker_mutex);
         return NULL;
      }

      tracker->refcount = 1;
      tracker->key = key; /* used for release. */
      if (!_mesa_hash_table_insert(alloc_trackers, &tracker->key, tracker)) {
         free(tracker);
         simple_mtx_unlock(&tracker_mutex);
         return NULL;
      }
   }

   simple_mtx_unlock(&tracker_mutex);
   return tracker;
}

void
radv_alloc_tracker_release(struct radv_alloc_tracker *tracker)
{
   simple_mtx_lock(&tracker_mutex);

   if (!--tracker->refcount) {
      _mesa_hash_table_remove_key(alloc_trackers, &tracker->key);
      free(tracker);

      if (_mesa_hash_table_num_entries(alloc_trackers) == 0) {
         _mesa_hash_table_destroy(alloc_trackers, NULL);
         alloc_trackers = NULL;
      }
   }

   simple_mtx_unlock(&tracker_mutex);
}
