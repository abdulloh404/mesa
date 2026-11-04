/*
 * Copyright © 2026 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "panvk_device.h"

#include "vk_queue.h"
#include "vk_util.h"

void
panvk_device_record_fault(struct panvk_device *dev,
                          enum panvk_fault_entry entry,
                          const VkDeviceFaultInfoKHR *info)
{
   struct panvk_fault_report *report = &dev->fault.entries[entry];

   simple_mtx_lock(&dev->fault.lock);

   if (!report->occurred) {
      report->occurred = true;
      report->info = *info;
      report->info.sType = VK_STRUCTURE_TYPE_DEVICE_FAULT_INFO_KHR;
   }

   simple_mtx_unlock(&dev->fault.lock);
}

void
panvk_device_record_device_lost_fault(struct panvk_device *dev,
                                       const char *description)
{
   VkDeviceFaultInfoKHR info = {
      .flags = VK_DEVICE_FAULT_FLAG_DEVICE_LOST_KHR,
   };

   VK_COPY_STR(info.description, description);
   panvk_device_record_fault(dev, PANVK_FAULT_ENTRY_DEVICE_LOST, &info);
}

VkResult
_panvk_device_set_lost(struct panvk_device *dev, const char *file, int line,
                       const char *fmt, ...)
{
   char msg[VK_MAX_DESCRIPTION_SIZE];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(msg, sizeof(msg), fmt, ap);
   va_end(ap);

   panvk_device_record_device_lost_fault(dev, msg);

   return _vk_device_set_lost(&dev->vk, file, line, "%s", msg);
}

VkResult
_panvk_queue_set_lost(struct vk_queue *queue, const char *file, int line,
                      const char *fmt, ...)
{
   struct panvk_device *dev = to_panvk_device(queue->base.device);
   char msg[VK_MAX_DESCRIPTION_SIZE];
   va_list ap;

   va_start(ap, fmt);
   vsnprintf(msg, sizeof(msg), fmt, ap);
   va_end(ap);

   panvk_device_record_device_lost_fault(dev, msg);

   return _vk_queue_set_lost(queue, file, line, "%s", msg);
}
