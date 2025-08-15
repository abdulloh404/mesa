/*
 * Copyright © 2025 Collabora, Ltd.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the next
 * paragraph) shall be included in all copies or substantial portions of the
 * Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */
#include "vk_cpu_time.h"

#include "util/macros.h"
#include "util/timespec.h"

#include <time.h>

#ifndef _WIN32
static inline VkResult
vk_time_domain_to_clockid(VkTimeDomainKHR domain, clockid_t *clockid)
{
   switch (domain) {
   case VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR:
      *clockid = CLOCK_MONOTONIC;
      return VK_SUCCESS;
   case VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR:
      /* The "RAW" clocks on Linux are called "FAST" on FreeBSD */
#if defined(CLOCK_MONOTONIC_RAW)
      *clockid = CLOCK_MONOTONIC_RAW;
      return VK_SUCCESS;
#elif defined(CLOCK_MONOTONIC_FAST)
      *clockid = CLOCK_MONOTONIC_FAST;
      return VK_SUCCESS;
#else
      return VK_ERROR_FEATURE_NOT_PRESENT;
#endif
   default:
      return VK_ERROR_FEATURE_NOT_PRESENT;
   }
}

static VkResult
get_unix_time_resolution(VkTimeDomainKHR domain, uint64_t *resolution)
{
   clockid_t clockid;
   VkResult result = vk_time_domain_to_clockid(domain, &clockid);
   if (unlikely(result != VK_SUCCESS))
      return result;

   struct timespec ts;
   if (clock_getres(clockid, &ts) < 0)
      return VK_ERROR_FEATURE_NOT_PRESENT;

   *resolution = timespec_to_nsec(&ts);

   return VK_SUCCESS;
}

static VkResult
get_unix_timestamp(VkTimeDomainKHR domain, uint64_t *timestamp)
{
   clockid_t clockid;
   VkResult result = vk_time_domain_to_clockid(domain, &clockid);
   if (unlikely(result != VK_SUCCESS))
      return result;

   struct timespec ts;
   if (clock_gettime(clockid, &ts) < 0)
      return VK_ERROR_FEATURE_NOT_PRESENT;

   *timestamp = timespec_to_nsec(&ts);

   return VK_SUCCESS;
}
#endif /* _WIN32 */

VkResult
vk_get_cpu_time_resolution(VkTimeDomainKHR domain, uint64_t *resolution)
{
#ifndef _WIN32
   return get_unix_time_resolution(domain, resolution);
#else
   return VK_ERROR_FEATURE_NOT_PRESENT;
#endif
}

VkResult
vk_get_cpu_timestamp(VkTimeDomainKHR domain, uint64_t *timestamp)
{
#ifndef _WIN32
   return get_unix_timestamp(domain, timestamp);
#else
   return VK_ERROR_FEATURE_NOT_PRESENT;
#endif
}

#include "util/timespec.h"
