/*
 * Copyright 2026 anonymix007
 * SPDX-License-Identifier: MIT
 */

#ifndef WDDM_SYNC_PROVIDER_H
#define WDDM_SYNC_PROVIDER_H

#include "util/u_sync_provider.h"

struct wddm_sync_provider {
   struct util_sync_provider base;
   struct wddm_device *device;
};

struct util_sync_provider *util_sync_provider_wddm(struct wddm_device *device);
bool util_sync_is_wddm(struct util_sync_provider *sync);

static inline struct wddm_sync_provider *
to_wddm_sync_provider(struct util_sync_provider *p) {
   if (!util_sync_is_wddm(p)) return NULL;
   return container_of(p, struct wddm_sync_provider, base);
}

bool wddm_sync_transfer_many(
   struct util_sync_provider *p,
   uint32_t *dst_handles, uint64_t *dst_points, uint32_t num_dst_handles,
   uint32_t *src_handles, uint64_t *src_points, uint32_t num_src_handles);

#endif /* WDDM_SYNC_PROVIDER_H */
