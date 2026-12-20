#ifndef AC_VIRTIO_WDDM_H
#define AC_VIRTIO_WDDM_H

#include "ac_linux_drm.h"
#include "util/u_sync_provider.h"
#include "util/wddm/wddm.h"

#ifndef HAVE_AMDGPU_VIRTIO
#error "VirtIO WDDM needs vDRM"
#endif

#include "virtio/amdgpu_virtio.h"

struct ac_drm_device {
   amdvgpu_device_handle vdev;
   struct util_sync_provider *p;
   struct wddm_device *wddm;
   uint32_t major_version;
   uint32_t minor_version;
};

int ac_virtio_wddm_device_initialize(struct wddm_device *device,
                                     ac_drm_device **device_handle);

int ac_virtio_wddm_transfer_many(ac_drm_device *dev, enum amd_ip_type ip_type, int queue_idx,
                                 uint32_t *dst_handles, uint64_t *dst_points, uint32_t num_dst_handles,
                                 uint32_t *src_handles, uint64_t *src_points, uint32_t num_src_handles);

#endif
