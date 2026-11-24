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

/* Similar to std::vector, but with bounds checking. */
template <typename T, typename Allocator = std::allocator<T>>
class vector : public std::vector<T, Allocator> {
private:
   using parent = std::vector<T, Allocator>;

public:
   using parent::at;
   using parent::begin;
   using parent::cbegin;
   using parent::cend;
   using parent::empty;
   using parent::end;
   using parent::parent;
   using parent::size;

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

   typename parent::reference front()
   {
      OUT_OF_RANGE(empty());
      return parent::front();
   }

   typename parent::const_reference front() const
   {
      OUT_OF_RANGE(empty());
      return parent::front();
   }

   typename parent::reference back()
   {
      OUT_OF_RANGE(empty());
      return parent::back();
   }

   typename parent::const_reference back() const
   {
      OUT_OF_RANGE(empty());
      return parent::back();
   }

   typename parent::iterator insert(typename parent::const_iterator pos, const T& value)
   {
      OUT_OF_RANGE(pos > end());
      return parent::insert(pos, value);
   }

   typename parent::iterator insert(typename parent::const_iterator pos, T&& value)
   {
      OUT_OF_RANGE(pos > end());
      return parent::insert(pos, std::forward<T>(value));
   }

   typename parent::iterator insert(typename parent::const_iterator pos,
                                    typename parent::size_type count, const T& value)
   {
      OUT_OF_RANGE(pos > end());
      return parent::insert(pos, count, value);
   }

   template <typename InputIt>
   typename parent::iterator insert(typename parent::const_iterator pos, InputIt first,
                                    InputIt last)
   {
      OUT_OF_RANGE(pos > end());
      return parent::insert(pos, first, last);
   }

   typename parent::iterator insert(typename parent::const_iterator pos,
                                    std::initializer_list<T> ilist)
   {
      OUT_OF_RANGE((size_t)(pos - begin()) > size());
      return parent::insert(pos, ilist);
   }

   template <typename... Args>
   typename parent::iterator emplace(typename parent::const_iterator pos, Args&&... args)
   {
      OUT_OF_RANGE((size_t)(pos - begin()) > size());
      return parent::emplace(pos, std::forward<Args>(args)...);
   }

   typename parent::iterator erase(typename parent::iterator pos)
   {
      OUT_OF_RANGE((size_t)(pos - begin()) >= size());
      return parent::erase(pos);
   }

   typename parent::iterator erase(typename parent::const_iterator pos)
   {
      return erase((typename parent::iterator)pos);
   }

   typename parent::iterator erase(typename parent::iterator first, typename parent::iterator last)
   {
      OUT_OF_RANGE((size_t)(last - begin()) > size() || (size_t)(first - begin()) > size() ||
                   first > last);
      return parent::erase(first, last);
   }

   typename parent::iterator erase(typename parent::const_iterator first,
                                   typename parent::const_iterator last)
   {
      return erase((typename parent::iterator)first, (typename parent::iterator)last);
   }

   void pop_back()
   {
      OUT_OF_RANGE(empty());
      parent::pop_back();
   }
};

} // namespace aco

#endif // ACO_VECTOR_H
