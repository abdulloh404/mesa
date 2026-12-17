#include "intel_perf.h"
#include "intel_perf_metrics_library.h"

void intel_perf_init_metrics(struct intel_perf_config *perf_cfg,
                             const struct intel_device_info *devinfo,
                             int drm_fd,
                             bool include_pipeline_statistics,
                             bool use_register_snapshots)
{
}

bool
intel_perf_load_metric_id(struct intel_perf_config *perf_cfg,
                          const char *guid,
                          uint64_t *metric_id)
{
   return false;
}

uint64_t
intel_perf_get_configuration_id(struct intel_perf_config *perf_cfg, const char *guid)
{
   return 0;
}

uint64_t
intel_perf_store_configuration(struct intel_perf_config *perf_cfg, int fd,
                               const struct intel_perf_registers *config,
                               const char *guid)
{
   return 0;
}

void
intel_perf_remove_configuration(struct intel_perf_config *perf_cfg, int fd,
                                uint64_t config_id)
{
}

void
intel_perf_query_result_read_frequencies(struct intel_perf_query_result *result,
                                         const struct intel_device_info *devinfo,
                                         const uint32_t *start,
                                         const uint32_t *end)
{
}

void
intel_perf_query_result_read_gt_frequency(struct intel_perf_query_result *result,
                                          const struct intel_device_info *devinfo,
                                          const uint32_t start,
                                          const uint32_t end)
{
}

void
intel_perf_query_result_read_perfcnts(struct intel_perf_query_result *result,
                                      const struct intel_perf_query_info *query,
                                      const uint64_t *start,
                                      const uint64_t *end)
{
}

void
intel_perf_query_result_accumulate(struct intel_perf_query_result *result,
                                   const struct intel_perf_query_info *query,
                                   const uint32_t *start,
                                   const uint32_t *end)
{
}

uint64_t
intel_perf_report_timestamp(const struct intel_perf_query_info *query,
                            const struct intel_device_info *devinfo,
                            const uint32_t *report)
{
   return 0;
}

void
intel_perf_query_result_accumulate_fields(struct intel_perf_query_result *result,
                                          const struct intel_perf_query_info *query,
                                          const void *start,
                                          const void *end,
                                          bool no_oa_accumulate)
{
}

void
intel_perf_eustall_accumulate_results(struct intel_perf_query_eustall_result *result,
                                      const void *start,
                                      const void *end,
                                      size_t record_size,
                                      int ver)
{
}

void
intel_perf_query_result_clear(struct intel_perf_query_result *result)
{
}

void
intel_perf_query_eustall_result_clear(struct intel_perf_query_eustall_result *result)
{
}

void
intel_perf_query_result_print_fields(const struct intel_perf_query_info *query,
                                     const void *data)
{
}

void
intel_perf_free(struct intel_perf_config *perf_cfg)
{
}

uint64_t
intel_perf_get_oa_format(struct intel_perf_config *perf_cfg)
{
   return 0;
}

uint32_t
intel_perf_get_n_passes(struct intel_perf_config *perf,
                        const uint32_t *counter_indices,
                        uint32_t counter_indices_count,
                        struct intel_perf_query_info **pass_queries)
{
   return 0;
}

void
intel_perf_get_counters_passes(struct intel_perf_config *perf,
                               const uint32_t *counter_indices,
                               uint32_t counter_indices_count,
                               struct intel_perf_counter_pass *counter_pass)
{
}

int
intel_perf_stream_open(struct intel_perf_config *perf_config, int drm_fd,
                       uint32_t ctx_id, uint64_t metrics_set_id,
                       uint64_t period_exponent, bool hold_preemption,
                       bool enable, struct intel_bind_timeline *timeline)
{
   return -1;
}

int
intel_perf_stream_read_samples(struct intel_perf_config *perf_config,
                               int perf_stream_fd, uint8_t *buffer,
                               size_t buffer_len)
{
   return -1;
}

int
intel_perf_stream_set_state(struct intel_perf_config *perf_config,
                            int perf_stream_fd, bool enable)
{
   return -1;
}

int
intel_perf_stream_set_metrics_id(struct intel_perf_config *perf_config,
                                 int drm_fd, int perf_stream_fd,
                                 uint32_t exec_queue,
                                 uint64_t metrics_set_id,
                                 struct intel_bind_timeline *timeline)
{
   return -1;
}

void *
intel_perf_stream_map_oa_buffer(struct intel_perf_config *perf_config,
                                int perf_stream_fd, uint64_t *size)
{
   return NULL;
}

void
intel_perf_stream_unmap_oa_buffer(void *map, uint64_t size)
{
}

int
intel_perf_eustall_stream_open(struct intel_device_info *devinfo, int drm_fd,
                               uint32_t sample_rate, uint32_t min_event_count)
{
   return -1;
}

int
intel_perf_eustall_stream_set_state(struct intel_device_info *devinfo,
                                    int perf_stream_fd, bool enable)
{
   return -1;
}

int
intel_perf_eustall_stream_record_size(struct intel_device_info *devinfo,
                                      int drm_fd)
{
   return -1;
}

int
intel_perf_eustall_stream_sample_rate(struct intel_device_info *devinfo,
                                      int drm_fd)
{
   return -1;
}

int
intel_perf_eustall_stream_read_samples(struct intel_device_info *devinfo,
                                       int perf_stream_fd, uint8_t *buffer,
                                       size_t buffer_len, bool *overflow)
{
   return -1;
}

bool
intel_perf_init_metrics_library(struct intel_perf_config *perf, int fd)
{
   return false;
}

bool
intel_perf_deinit_metrics_library(struct intel_perf_config *perf)
{
   return false;
}

uint64_t
intel_perf_metrics_library_create_configuration(struct intel_perf_config *perf)
{
   return 0;
}

bool
intel_perf_metrics_library_destroy_configuration(struct intel_perf_config *perf, uint64_t config_id)
{
   return false;
}

void*
intel_perf_metrics_library_create_query_pool(struct intel_perf_config *perf, uint32_t query_count)
{
   return NULL;
}

bool
intel_perf_metrics_library_destroy_query_pool(struct intel_perf_config *perf, void* query_pool)
{
   return false;
}

bool
intel_perf_metrics_library_get_query_results(struct intel_perf_config *perf, void* query_pool, void* data, uint32_t query_index, bool* write_results)
{
   return false;
}

bool
intel_perf_metrics_library_activate_configuration(struct intel_perf_config *perf, uint64_t config_id)
{
   return false;
}

bool
intel_perf_metrics_library_get_stream_marker_cmds(struct intel_perf_config *perf, uint32_t marker_value, void* cmds, uint32_t* cmds_size)
{
   return false;
}

bool
intel_perf_metrics_library_get_perf_query_cmds(struct intel_perf_config *perf, void* metrics_library_query_pool, uint64_t gpu_memory_offset, void* cpu_memory_offset, uint32_t query_index, uint64_t perf_marker, bool begin, void* cmds, uint32_t* cmds_size)
{
   return false;
}
