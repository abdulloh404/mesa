/*
 * Copyright © 2026 Google LLC
 * SPDX-License-Identifier: MIT
 */

#include "panvk_device.h"
#include "panvk_entrypoints.h"

#include "util/os_time.h"
#include "vk_queue.h"
#include "vk_util.h"

#define PANVK_FAULT_POLL_INTERVAL_US 10000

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

static void
record_runtime_lost_fault(struct panvk_device *dev)
{
   vk_foreach_queue(queue, &dev->vk) {
      if (vk_queue_is_lost(queue)) {
         panvk_device_record_device_lost_fault(dev, queue->_lost.error_msg);
         return;
      }
   }

   panvk_device_record_device_lost_fault(dev, "device lost");
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_GetDeviceFaultReportsKHR(VkDevice _device, uint64_t timeout,
                               uint32_t *pFaultCounts,
                               VkDeviceFaultInfoKHR *pFaultInfo)
{
   VK_FROM_HANDLE(panvk_device, dev, _device);
   VK_OUTARRAY_MAKE_TYPED(VkDeviceFaultInfoKHR, out, pFaultInfo, pFaultCounts);
   const uint64_t abs_timeout = os_time_get_absolute_timeout(timeout);

   while (true) {
      const bool lost =
         vk_device_check_status(&dev->vk) == VK_ERROR_DEVICE_LOST;

      if (lost)
         record_runtime_lost_fault(dev);

      simple_mtx_lock(&dev->fault.lock);
      for (uint32_t i = 0; i < PANVK_FAULT_ENTRY_COUNT; i++) {
         struct panvk_fault_report *report = &dev->fault.entries[i];

         if (!report->occurred || report->reported)
            continue;

         vk_outarray_append_typed(VkDeviceFaultInfoKHR, &out, elem) {
            *elem = report->info;
            report->reported = true;
         }
      }
      simple_mtx_unlock(&dev->fault.lock);

      const VkResult status = vk_outarray_status(&out);

      if (*pFaultCounts || status == VK_INCOMPLETE)
         return status;

      const uint64_t now = os_time_get_nano();

      if (now >= abs_timeout)
         return VK_TIMEOUT;

      const uint64_t remaining_us = (abs_timeout - now) / 1000;

      os_time_sleep(lost ? remaining_us
                         : MIN2(remaining_us, PANVK_FAULT_POLL_INTERVAL_US));
   }
}

VKAPI_ATTR VkResult VKAPI_CALL
panvk_GetDeviceFaultDebugInfoKHR(UNUSED VkDevice _device,
                                 VkDeviceFaultDebugInfoKHR *pDebugInfo)
{
   pDebugInfo->vendorBinarySize = 0;

   return VK_SUCCESS;
}
