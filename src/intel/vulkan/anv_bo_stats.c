/* Copyright © 2026 Intel Corporation
 * SPDX-License-Identifier: MIT
 */

#include "anv_bo_stats.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "util/os_file.h"
#include "util/os_misc.h"
#include "util/os_time.h"
#include "util/ralloc.h"
#include "util/u_debug.h"
#include "util/u_process.h"

/* Output file options, the handling is derived from the mda.tar archives
 * (src/intel/mda/debug_archiver.c).
 */
DEBUG_GET_ONCE_OPTION(bo_stats_prefix, "ANV_BO_STATS_PREFIX", NULL)
DEBUG_GET_ONCE_OPTION(bo_stats_filter, "ANV_BO_STATS_FILTER", NULL)

#define ANV_BO_STATS_NAME "anv-bo-stats"

/* Minimum time between 2 CSV rows. Changes in between are folded into the
 * next row.
 */
#define ANV_BO_STATS_PERIOD_NS (10ull * 1000 * 1000)

/* Only the sizes are reported, the counts are kept for consistency checks */
struct anv_bo_stats_counter {
   int64_t count;
   int64_t size;
};

struct anv_bo_stats {
   simple_mtx_t mutex;

   /** Output file */
   FILE *file;

   uint64_t last_row_ns;

   /** Whether something changed since the last row */
   bool dirty;

   /** BOs not used as suballocator parents */
   struct anv_bo_stats_counter device_mem;
   struct anv_bo_stats_counter system_mem;

   /** Suballocated BOs, per bucket */
   struct anv_bo_stats_counter heap_allocs[ANV_BO_HEAP_NOT_SUPPORTED];

   /** ANV_BO_ALLOC_HEAP parent BOs, per bucket */
   struct anv_bo_stats_counter heap_parents[ANV_BO_HEAP_NOT_SUPPORTED];
};

const char *
anv_bo_heap_name(enum anv_bo_heap heap)
{
   switch (heap) {
   case ANV_BO_HEAP_CACHED_COHERENT_CAPTURE: return "cached-coherent-capture";
   case ANV_BO_HEAP_DYNAMIC_VISIBLE_POOL:    return "dynamic-visible-pool";
   case ANV_BO_HEAP_DESCRIPTOR_POOL:         return "descriptor-pool";
   case ANV_BO_HEAP_SMEM_CACHED_COHERENT:    return "smem-cached-coherent";
   case ANV_BO_HEAP_SMEM_CACHED_INCOHERENT:  return "smem-cached-incoherent";
   case ANV_BO_HEAP_SMEM_COHERENT:           return "smem-coherent";
   case ANV_BO_HEAP_COMPRESSED:              return "compressed";
   case ANV_BO_HEAP_LMEM_SMEM:               return "lmem-smem";
   case ANV_BO_HEAP_LMEM_ONLY:               return "lmem-only";
   default:                                  return "unknown";
   }
}

static void
emit_line(struct anv_bo_stats *stats, const char *line)
{
   fprintf(stats->file, "%s\n", line);
}

static void
emit_header(struct anv_bo_stats *stats)
{
   char line[4096];
   int n = snprintf(line, sizeof(line),
                    "timestamp_ns,device_size,system_size");

   for (unsigned h = 0; h < ANV_BO_HEAP_NOT_SUPPORTED; h++) {
      const char *name = anv_bo_heap_name(h);
      n += snprintf(line + n, sizeof(line) - n,
                    ",%s_size,%s_parent_size,%s_usage_pct",
                    name, name, name);
   }
   assert(n < (int)sizeof(line));

   emit_line(stats, line);
}

static void
emit_row_locked(struct anv_bo_stats *stats, uint64_t now)
{
   char line[4096];
   int n = snprintf(line, sizeof(line),
                    "%" PRIu64 ",%" PRId64 ",%" PRId64,
                    now, stats->device_mem.size, stats->system_mem.size);

   for (unsigned h = 0; h < ANV_BO_HEAP_NOT_SUPPORTED; h++) {
      /* How much of the parent BOs memory is handed out */
      const double usage_pct = stats->heap_parents[h].size > 0 ?
         100.0 * stats->heap_allocs[h].size / stats->heap_parents[h].size : 0.0;

      n += snprintf(line + n, sizeof(line) - n,
                    ",%" PRId64 ",%" PRId64 ",%.2f",
                    stats->heap_allocs[h].size, stats->heap_parents[h].size,
                    usage_pct);
   }
   assert(n < (int)sizeof(line));

   emit_line(stats, line);

   stats->last_row_ns = now;
   stats->dirty = false;
}

static void
update_locked(struct anv_bo_stats *stats,
              struct anv_bo_stats_counter *counter,
              int64_t count, int64_t size)
{
   counter->count += count;
   counter->size += size;
   assert(counter->count >= 0 && counter->size >= 0);

   stats->dirty = true;

   const uint64_t now = os_time_get_nano();
   if (now - stats->last_row_ns >= ANV_BO_STATS_PERIOD_NS)
      emit_row_locked(stats, now);
}

void
anv_bo_stats_record_bo(struct anv_device *device,
                       const struct anv_bo *bo, bool alloc)
{
   struct anv_bo_stats *stats = device->bo_stats;

   /* Same placement logic as anv_device_alloc_bo(), BOs that may spill to
    * system memory are counted as device memory.
    */
   const bool device_mem = !bo->from_host_ptr &&
                           anv_physical_device_has_vram(device->physical) &&
                           !(bo->alloc_flags & ANV_BO_ALLOC_NO_LOCAL_MEM);
   const int64_t sign = alloc ? 1 : -1;

   simple_mtx_lock(&stats->mutex);
   update_locked(stats, device_mem ? &stats->device_mem : &stats->system_mem,
                 sign, sign * (int64_t)bo->actual_size);
   simple_mtx_unlock(&stats->mutex);
}

void
anv_bo_stats_record_heap(struct anv_device *device,
                         enum anv_bo_heap heap, bool parent,
                         int64_t count, int64_t size)
{
   struct anv_bo_stats *stats = device->bo_stats;

   assert(heap < ANV_BO_HEAP_NOT_SUPPORTED);

   simple_mtx_lock(&stats->mutex);
   update_locked(stats,
                 parent ? &stats->heap_parents[heap] : &stats->heap_allocs[heap],
                 count, size);
   simple_mtx_unlock(&stats->mutex);
}

/* ANV_BO_STATS_FILTER is a comma separated list of substrings, statistics
 * are only written for processes which name contains one of them.
 */
static bool
process_matches_filter(void)
{
   const char *filter = debug_get_option_bo_stats_filter();
   if (filter == NULL || *filter == '\0')
      return true;

   const char *name = util_get_process_name();
   if (name == NULL)
      name = "";

   const size_t name_len = strlen(name);
   while (*filter) {
      const char *end = strchr(filter, ',');
      const size_t len = end ? (size_t)(end - filter) : strlen(filter);

      for (size_t i = 0; len > 0 && i + len <= name_len; i++) {
         if (strncmp(name + i, filter, len) == 0)
            return true;
      }

      if (end == NULL)
         break;
      filter = end + 1;
   }

   return false;
}

/* ANV_BO_STATS_PREFIX, "timestamp" being replaced by the current
 * date/time.
 */
static const char *
output_prefix(void *mem_ctx)
{
   const char *prefix = debug_get_option_bo_stats_prefix();
   if (prefix == NULL)
      return NULL;

   if (!strcmp(prefix, "timestamp")) {
      struct tm tm_buf;
      time_t now = time(NULL);
      struct tm *tm_info = os_localtime(&now, &tm_buf);

      if (tm_info) {
         prefix = ralloc_asprintf(mem_ctx, "%04d%02d%02d-%02d%02d%02d",
                                  tm_info->tm_year + 1900,
                                  tm_info->tm_mon + 1,
                                  tm_info->tm_mday,
                                  tm_info->tm_hour,
                                  tm_info->tm_min,
                                  tm_info->tm_sec);
      }
   }

   return prefix;
}

/* Create a new "[<prefix>.]anv-bo-stats[-<n>].csv" file. An existing file is
 * never modified, a numbered suffix is added until an unused name is found.
 */
static FILE *
create_output_file(void *mem_ctx, const char **path_out)
{
   const char *prefix = output_prefix(mem_ctx);
   const char *name = prefix ? prefix : ANV_BO_STATS_NAME;

   const char *path = NULL;
   int fd = -1;
   for (unsigned i = 0; i < 10000; i++) {
      path = i == 0 ?
         ralloc_asprintf(mem_ctx, "%s.csv", name) :
         ralloc_asprintf(mem_ctx, "%s-%u.csv", name, i);

      fd = open(path, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0666);
      if (fd >= 0 || errno != EEXIST)
         break;
   }

   *path_out = path;
   if (fd < 0)
      return NULL;

   FILE *file = fdopen(fd, "w");
   if (file == NULL) {
      close(fd);
      unlink(path);
   }

   return file;
}

bool
anv_bo_stats_init(struct anv_device *device)
{
   device->bo_stats = NULL;

   if (!ANV_DEBUG(BO_STATS))
      return true;

   if (!process_matches_filter())
      return true;

   struct anv_bo_stats *stats = calloc(1, sizeof(*stats));
   if (!stats)
      return false;

   /* Each device gets a new file */
   void *tmp_ctx = ralloc_context(NULL);
   const char *path;
   stats->file = create_output_file(tmp_ctx, &path);
   if (stats->file == NULL) {
      mesa_loge("ANV_DEBUG=bo-stats: failed to create %s: %s",
                path, strerror(errno));
      ralloc_free(tmp_ctx);
      free(stats);
      return true;
   }

   mesa_logi("ANV_DEBUG=bo-stats: writing to %s", path);
   ralloc_free(tmp_ctx);

   simple_mtx_init(&stats->mutex, mtx_plain);

   emit_header(stats);
   emit_row_locked(stats, os_time_get_nano());

   device->bo_stats = stats;

   return true;
}

void
anv_bo_stats_finish(struct anv_device *device)
{
   struct anv_bo_stats *stats = device->bo_stats;
   if (stats == NULL)
      return;

   /* Last row, with whatever changed since the previous one */
   if (stats->dirty)
      emit_row_locked(stats, os_time_get_nano());

   fclose(stats->file);
   simple_mtx_destroy(&stats->mutex);
   free(stats);

   device->bo_stats = NULL;
}
