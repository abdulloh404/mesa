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

   typename parent::iterator operator+(size_t amount) { return after_begin(*this, amount); }

   typename parent::const_iterator operator+(size_t amount) const
   {
      return after_cbegin(*this, amount);
   }
};

} // namespace aco

#endif // ACO_VECTOR_H
