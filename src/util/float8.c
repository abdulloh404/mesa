/*
 * Copyright 2025 Valve Corporation
 * SPDX-License-Identifier: MIT
 */

#include "float8.h"
#include "float8_impl.h"

uint8_t
_mesa_float_to_e4m3fn(float val)
{
   return _mesa_float_to_e4m3fn_impl(val);
}

uint8_t
_mesa_float_to_e4m3fn_sat(float val)
{
   return _mesa_float_to_e4m3fn_sat_impl(val);
}

float
_mesa_e4m3fn_to_float(uint8_t val)
{
   return _mesa_e4m3fn_to_float_impl(val);
}

uint8_t
_mesa_float_to_e5m2(float val)
{
   return _mesa_float_to_e5m2_impl(val);
}

uint8_t
_mesa_float_to_e5m2_sat(float val)
{
   return _mesa_float_to_e5m2_sat_impl(val);
}

float
_mesa_e5m2_to_float(uint8_t val)
{
   return _mesa_e5m2_to_float_impl(val);
}
