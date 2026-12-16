#ifndef RADV_IMAGE_PROCESS_H
#define RADV_IMAGE_PROCESS_H

#include "vulkan/vulkan_core.h"
#include "vpelib.h"

struct tmlut_data {
   enum vpe_color_primaries   in_pri;
   enum vpe_color_primaries   out_pri;
   enum vpe_transfer_function in_tf;
   enum vpe_transfer_function out_tf;
   bool                       lut_ready;
   bool                       lut_fl_ready;
   uint16_t*                  lut_data;
   uint64_t                   lut_gpu_va;
};

struct radv_image_process_handle {
   uint8_t                 log_bits;

   enum vpe_version        vpe_ip_version;
   enum amd_gfx_level      gfx_level;

   struct vpe*             vpe_handle;
   struct vpe_build_param* vpe_build_param;
   struct vpe_build_bufs*  vpe_build_bufs;

   void*                   tm_handle;
   struct tmlut_data*      tm_lutdata;
};

struct radv_image_process_handle* radv_create_image_process_handle(struct radv_device *device);
void radv_destroy_image_process_handle(struct radv_device *device);
void radv_probe_vpe(struct radv_physical_device *pdev);

#endif