/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ACO_VECTOR_H
#define ACO_VECTOR_H

#include "aco_helpers.h"

#include <vector>

namespace aco {

template <typename T, typename Allocator = std::allocator<T>>
class vector : public std::vector<T, Allocator> {
private:
   using parent = std::vector<T, Allocator>;

public:
   using parent::parent;
};

} // namespace aco

#endif // ACO_VECTOR_H
