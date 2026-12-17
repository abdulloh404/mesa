#include "intel_measure.h"

void
intel_measure_init(struct intel_measure_device *device)
{
}

const char *
intel_measure_snapshot_string(enum intel_measure_snapshot_type type)
{
   return NULL;
}

bool
intel_measure_state_changed(const struct intel_measure_batch *batch,
                            uint32_t vs, uint32_t tcs, uint32_t tes,
                            uint32_t gs, uint32_t fs, uint32_t cs,
                            uint32_t ms, uint32_t ts)
{
   return false;
}

void
intel_measure_frame_transition(unsigned frame)
{
}

bool
intel_measure_ready(struct intel_measure_batch *batch)
{
   return false;
}

void
intel_measure_print_cpu_result(unsigned int frame,
                               unsigned int batch_count,
                               uint64_t batch_size,
                               unsigned int event_index,
                               unsigned int event_count,
                               unsigned int count,
                               const char* event_name)
{
}

void
intel_measure_gather(struct intel_measure_device *device,
                     const struct intel_device_info *info)
{
}
