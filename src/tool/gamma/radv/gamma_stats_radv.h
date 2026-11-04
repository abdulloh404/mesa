/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#pragma once

#include <map>
#include <string>

std::map<std::string, double> gamma_get_bvh_stats_radv(const void *data);
