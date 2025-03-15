/*
 * Copyright © 2022 Collabora Ltd. and Red Hat Inc.
 * SPDX-License-Identifier: MIT
 */
#include "compiler/libcl/libcl_vk.h"
#include "nvk_push_constants.h"
#include "nvk_query.h"

void
nvk_copy_queries()
{
   struct nvk_copy_query_push params;
   load_push_constants(&params, sizeof(params));

   uint i = get_sub_group_local_id() + cl_group_id.x * 32;
   if (i >= params.query_count)
      return;

   uint query = params.first_query + i;
   global uint *available_arr = (global uint *)params.pool_addr;
   bool available = available_arr[query] != 0;
   bool write_results = available ||
                        (params.flags & VK_QUERY_RESULT_PARTIAL_BIT);

   uint64_t report_offs = params.query_start +
                          (uint64_t)query * (uint64_t)params.query_stride;
   global struct nvk_query_report *report =
      (global void *)(params.pool_addr + report_offs);

   uint64_t dst_offset = params.dst_stride * (uint64_t)i;
   uint num_reports = 1;

   if (params.query_stride == sizeof(struct nvk_query_report)) {
      /* Timestamp queries are the only ones use a single report */
      if (write_results) {
         vk_write_query(params.dst_addr + dst_offset, 0,
                        params.flags, report->timestamp);
      }
   } else {
      /* Everything that isn't a timestamp has the invariant that the
       * number of destination entries is equal to the query stride divided
       * by the size of two reports.
       */
      num_reports = params.query_stride /
                    (2 * sizeof(struct nvk_query_report));

      if (write_results) {
         for (uint r = 0; r < num_reports; ++r) {
            uint delta = report[(r * 2) + 1].value - report[r * 2].value;

            vk_write_query(params.dst_addr + dst_offset, r,
                           params.flags, delta);
         }
      }
   }

   if (params.flags & VK_QUERY_RESULT_WITH_AVAILABILITY_BIT) {
      vk_write_query(params.dst_addr + dst_offset, num_reports,
                     params.flags, available);
   }
}
