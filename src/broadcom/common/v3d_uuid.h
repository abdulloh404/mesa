/*
 * Copyright © 2026 Rusi Genev
 * SPDX-License-Identifier: MIT
 */

#ifndef __V3D_UUID_H__
#define __V3D_UUID_H__

#include <stdint.h>

#include "common/v3d_device_info.h"

#ifdef __cplusplus
extern "C" {
#endif

uint32_t v3d_vendor_id(void);
uint32_t v3d_device_id_from_version(uint8_t ver);

void v3d_get_driver_uuid(void *uuid);
void v3d_get_device_uuid(void *uuid, const struct v3d_device_info *devinfo);

#ifdef __cplusplus
}
#endif

#endif /* __V3D_UUID_H__ */
