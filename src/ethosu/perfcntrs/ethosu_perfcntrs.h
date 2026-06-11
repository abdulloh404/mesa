/*
 * Copyright © 2024 Raspberry Pi Ltd
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include "util/hash_table.h"

struct ethosu_event {
   unsigned event_id;
   const char *name;
};

struct ethosu_perfcntrs {
        int fd;
        unsigned max_perfcnt;
        struct ethosu_perfcntr_desc **perfcnt;
        struct hash_table *name_table;
};

#ifdef __cplusplus
extern "C" {
#endif

struct ethosu_perfcntrs *
ethosu_perfcntrs_init(int fd);

void
ethosu_perfcntrs_fini(struct ethosu_perfcntrs *perfcounters);

static inline const struct ethosu_event *
ethosu_perfcntrs_get_by_name(struct ethosu_perfcntrs *perfcounters, const char *name)
{
        struct hash_entry *entry = _mesa_hash_table_search(perfcounters->name_table, name);

        return entry ? (const struct ethosu_event *)entry->data : NULL;
}

#ifdef __cplusplus
}
#endif
