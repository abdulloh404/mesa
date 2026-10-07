#ifndef RADV_AMDGPU_KFD_H
#define RADV_AMDGPU_KFD_H

#include "ac_linux_drm.h"

struct radv_amdgpu_kfd;
unsigned radv_amdgpu_kfd_num_xcc(ac_drm_device *dev);
struct radv_amdgpu_kfd *radv_amdgpu_kfd_create(ac_drm_device *dev);
void radv_amdgpu_kfd_destroy(struct radv_amdgpu_kfd *queue);
bool radv_amdgpu_kfd_prepare(struct radv_amdgpu_kfd *queue, unsigned count, const uint64_t *addresses,
                             const uint32_t *sizes, const uint32_t *const *cpu, uint64_t *bridge_va,
                             uint32_t *bridge_dw);
void radv_amdgpu_kfd_abort(struct radv_amdgpu_kfd *queue);
void radv_amdgpu_kfd_commit(struct radv_amdgpu_kfd *queue);

#endif
