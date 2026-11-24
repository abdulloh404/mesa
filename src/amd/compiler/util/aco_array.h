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

/* Similar to std::array, but with bounds checking. */
template <typename T, size_t N> class array : public std::array<T, N> {
private:
   using parent = std::array<T, N>;

public:
   using parent::at;

   typename parent::iterator operator+(size_t amount) { return after_begin(*this, amount); }

   typename parent::const_iterator operator+(size_t amount) const
   {
      return after_cbegin(*this, amount);
   }

   typename parent::reference operator[](typename parent::size_type pos) { return at(pos); }

   typename parent::const_reference operator[](typename parent::size_type pos) const
   {
      return at(pos);
   }
};

} // namespace aco

#endif // ACO_ARRAY_H
