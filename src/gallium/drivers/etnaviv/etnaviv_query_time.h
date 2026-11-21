/*
 * Copyright © 2026 Mecha Systems Pvt Ltd
 * SPDX-License-Identifier: MIT
 */

#ifndef H_ETNAVIV_QUERY_TIME
#define H_ETNAVIV_QUERY_TIME

#include "etnaviv_query.h"

struct etna_query *
etna_time_create_query(struct etna_context *ctx, unsigned query_type);

#endif
