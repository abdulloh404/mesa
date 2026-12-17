/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based in part on anv driver which is:
 * Copyright © 2015 Intel Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_SHADER_OBJECT_H
#define RADV_SHADER_OBJECT_H

#include "util/u_call_once.h"

#include "radv_shader.h"

/* Shaders retained after SPIR-V to NIR to compile shader variants on first use. */
struct radv_shader_object_retained_shaders {
   uint32_t stage_count;
   struct {
      mesa_shader_stage stage;
      mesa_shader_stage next_stage;
      void *serialized_nir;
      size_t serialized_nir_size;
      struct radv_shader_stage_key key;
      struct radv_shader_layout layout;
   } stages[];
};

struct radv_shader_object {
   struct vk_object_base base;

   mesa_shader_stage stage;

   VkShaderCodeTypeEXT code_type;

   /* Whether the fragment shader uses a VRS attachment */
   bool uses_vrs_attachment;

   /* Main shader */
   struct radv_shader *shader;

   /* Shader variants */
   /* VS before TCS */
   struct {
      struct radv_shader *shader;
   } as_ls;

   /* VS/TES before GS */
   struct {
      struct radv_shader *shader;
   } as_es;

   /* GS copy shader */
   struct {
      struct radv_shader *copy_shader;
   } gs;

   /* FS that selects advanced blend operations at run time, compiled on first use because most
    * fragment shaders are never used with advanced blending.
    */
   struct {
      struct radv_shader *shader;
      struct radv_shader_object_retained_shaders *retained_shaders;
      util_once_flag once;
   } advanced_blend;
};

VK_DEFINE_NONDISP_HANDLE_CASTS(radv_shader_object, base, VkShaderEXT, VK_OBJECT_TYPE_SHADER_EXT);

struct radv_shader *radv_shader_object_get_advanced_blend_fs(struct radv_shader_object *shader_obj);

#endif /* RADV_SHADER_OBJECT_H */
