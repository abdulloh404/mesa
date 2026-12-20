/*
 * Copyright © 2026 Rusi Genev
 * SPDX-License-Identifier: MIT
 */

/*
 * Shared UUID helpers for the v3d Gallium driver and the v3dv Vulkan driver.
 *
 * GL_EXT_memory_object / GL_EXT_semaphore interop between the two drivers
 * requires that both report the same driver and device UUIDs
 * (GL_DEVICE_UUID_EXT/GL_DRIVER_UUID_EXT vs
 * VkPhysicalDeviceIDProperties::deviceUUID/driverUUID), so the values are
 * computed in a single place here.
 */

#include "v3d_uuid.h"

#include <string.h>

#include "git_sha1.h"
#include "util/mesa-blake3.h"
#include "util/u_debug.h"

/* (Re)define UUID_SIZE to avoid including vulkan.h (or p_defines.h) here. */
#define UUID_SIZE 16

uint32_t
v3d_vendor_id(void)
{
   return 0x14E4; /* Broadcom */
}

uint32_t
v3d_device_id_from_version(uint8_t ver)
{
   switch (ver) {
   case 42:
      return 0xBE485FD3; /* Broadcom deviceID for 2711 */
   case 71:
      return 0x55701C33; /* Broadcom deviceID for 2712 */
   default:
      UNREACHABLE("Unsupported V3D version");
      return 0;
   }
}

void
v3d_get_driver_uuid(void *uuid)
{
   const char *driver_id = PACKAGE_VERSION MESA_GIT_SHA1;

   /* The driver UUID is used for determining sharability of images and
    * memory between two Vulkan instances in separate processes, but also
    * to determine memory object and image sharability between the Vulkan
    * and OpenGL drivers. People who want to share memory need to also
    * check the device UUID.
    */
   blake3_hasher blake3_ctx;
   uint8_t blake3[BLAKE3_KEY_LEN];

   _mesa_blake3_init(&blake3_ctx);
   _mesa_blake3_update(&blake3_ctx, driver_id, strlen(driver_id));
   _mesa_blake3_final(&blake3_ctx, blake3);

   STATIC_ASSERT(BLAKE3_KEY_LEN >= UUID_SIZE);
   memcpy(uuid, blake3, UUID_SIZE);
}

void
v3d_get_device_uuid(void *uuid, const struct v3d_device_info *devinfo)
{
   /* The device UUID uniquely identifies the given device within the
    * machine. Since we never have more than one device, this doesn't need
    * to be a real UUID.
    */
   uint32_t vendor_id = v3d_vendor_id();
   uint32_t device_id = v3d_device_id_from_version(devinfo->ver);

   blake3_hasher blake3_ctx;
   uint8_t blake3[BLAKE3_KEY_LEN];

   _mesa_blake3_init(&blake3_ctx);
   _mesa_blake3_update(&blake3_ctx, &vendor_id, sizeof(vendor_id));
   _mesa_blake3_update(&blake3_ctx, &device_id, sizeof(device_id));
   _mesa_blake3_final(&blake3_ctx, blake3);

   memcpy(uuid, blake3, UUID_SIZE);
}
