/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ACO_ARRAY_H
#define ACO_ARRAY_H

#include "aco_helpers.h"

#include <array>
#include <stddef.h>

namespace aco {

template <typename T, size_t N> class array : public std::array<T, N> {
private:
   using parent = std::array<T, N>;

public:
   typename parent::iterator operator+(size_t amount) { return after_begin(*this, amount); }

   typename parent::const_iterator operator+(size_t amount) const
   {
      return after_cbegin(*this, amount);
   }
};

} // namespace aco

#endif // ACO_ARRAY_H
