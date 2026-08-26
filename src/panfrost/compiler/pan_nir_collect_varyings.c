/*
 * Copyright (c) 2022 Amazon.com, Inc. or its affiliates.
 * Copyright (C) 2019-2022,2026 Collabora, Ltd.
 * SPDX-License-Identifier: MIT
 */

#include "compiler/nir/nir.h"
#include "compiler/nir/nir_builder.h"
#include "pan_nir.h"
#include "panfrost/model/pan_model.h"

#define DEBUG_PRINT false

enum pipe_format
pan_varying_pipe_format(nir_alu_type t, unsigned ncomps)
{
   assert(ncomps >= 1 && ncomps <= 4);

#define VARYING_FORMAT(ntype, nsz, ptype, psz)                                 \
   {                                                                           \
      .type = nir_type_##ntype##nsz, .formats = {                              \
         PIPE_FORMAT_R##psz##_##ptype,                                         \
         PIPE_FORMAT_R##psz##G##psz##_##ptype,                                 \
         PIPE_FORMAT_R##psz##G##psz##B##psz##_##ptype,                         \
         PIPE_FORMAT_R##psz##G##psz##B##psz##A##psz##_##ptype,                 \
      }                                                                        \
   }

   static const struct {
      nir_alu_type type;
      enum pipe_format formats[4];
   } conv[] = {
      VARYING_FORMAT(float, 32, FLOAT, 32),
      VARYING_FORMAT(uint, 32, UINT, 32),
      VARYING_FORMAT(int, 32, SINT, 32),
      VARYING_FORMAT(float, 16, FLOAT, 16),
      VARYING_FORMAT(uint, 16, UINT, 16),
      VARYING_FORMAT(int, 16, SINT, 16),
   };
#undef VARYING_FORMAT

   assert(ncomps > 0 && ncomps <= ARRAY_SIZE(conv[0].formats));

   for (unsigned i = 0; i < ARRAY_SIZE(conv); i++) {
      if (conv[i].type == t)
         return conv[i].formats[ncomps - 1];
   }

   UNREACHABLE("Invalid type");
}

static void
pan_print_varying_layout(FILE *f, nir_shader *s,
                         const struct pan_varying_format *format,
                         const struct pan_varying_layout *layout)
{
   const char *section_name[] = {
      "POSITION",
      "ATTRIBS",
      "SPECIAL",
      "GENERIC"
   };

   fprintf(f, "Layout for %s (%s):\n", s->info.name,
           mesa_shader_stage_name(s->info.stage));
   fprintf(f, "Known:");
   if (format == NULL && layout == NULL)
      fprintf(f, " empty");
   if (format)
      fprintf(f, " format");
   if (layout)
      fprintf(f, " layout");
   fprintf(f, "\n");

   const unsigned count = format ? format->count : layout ? layout->count : 0;
   fprintf(f, "Varying count: %d\n", count);
   if (layout)
      fprintf(f, "Generic size (bytes): %x\n", layout->generic_size_B);
   for (unsigned i = 0; i < count; i++) {
      const struct pan_varying_format_slot *format_slot =
         format ? pan_varying_format_slot_at(format, i) : NULL;
      const struct pan_varying_layout_slot *layout_slot =
         layout ? pan_varying_layout_slot_at(layout, i) : NULL;
      if (format_slot == NULL)
         continue;
      const char *loc_name =
         gl_varying_slot_name_for_stage(format_slot->location, s->info.stage);
      fprintf(f, "%02d: %s alu=%x comps=%d", i, loc_name, format_slot->base_type,
              format_slot->ncomps);
      if (layout_slot)
         fprintf(f, " off=%x section=%s", layout_slot->offset_B,
                 section_name[layout_slot->section]);
      fprintf(f, "\n");
   }
}

struct slot_info {
   nir_alu_type type;
   unsigned count;
   unsigned index;
};

struct walk_varyings_data {
   struct slot_info *slots;
};

static bool
walk_varyings(UNUSED nir_builder *b, nir_instr *instr, void *data)
{
   struct walk_varyings_data *wv_data = data;
   struct slot_info *slots = wv_data->slots;

   if (instr->type != nir_instr_type_intrinsic)
      return false;

   nir_intrinsic_instr *intr = nir_instr_as_intrinsic(instr);
   unsigned count;
   nir_alu_type type;
   bool is_store;

   /* Only consider intrinsics that access varyings */
   switch (intr->intrinsic) {
   case nir_intrinsic_store_output:
   case nir_intrinsic_store_per_view_output:
      if (b->shader->info.stage != MESA_SHADER_VERTEX)
         return false;

      count = nir_src_num_components(intr->src[0]);
      type = nir_intrinsic_src_type(intr);
      is_store = true;
      break;

   case nir_intrinsic_load_input:
   case nir_intrinsic_load_interpolated_input:
      if (b->shader->info.stage != MESA_SHADER_FRAGMENT)
         return false;

      count = intr->def.num_components;
      type = nir_intrinsic_dest_type(intr);
      is_store = false;
      break;

   default:
      return false;
   }

   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);

   /* nir_opt_varyings (called in the GL linker) marks clip distance VS outputs
    * as no_varying but nir_lower_clip_fs actually uses them.
    */
   bool is_clip_dist_vs_output = is_store &&
      (sem.location == VARYING_SLOT_CLIP_DIST0 ||
       sem.location == VARYING_SLOT_CLIP_DIST1);

   if (sem.no_varying && !is_clip_dist_vs_output)
      return false;

   /* Count currently contains the number of components accessed by this
    * intrinsics. However, we may be accessing a fractional location,
    * indicating by the NIR component. Add that in. The final value be the
    * maximum (component + count), an upper bound on the number of
    * components possibly used.
    */
   count += nir_intrinsic_component(intr);

   /* Consider each slot separately */
   for (unsigned offset = 0; offset < sem.num_slots; ++offset) {
      unsigned location = sem.location + offset;
      unsigned index = pan_res_handle_get_index(nir_intrinsic_base(intr)) + offset;

      if (slots[location].type) {
         if (slots[location].type != type) {
            /* Types can disagree if varying_opts back-propagates partially.
             * Good news is, when it does that we know that it's surely flat,
             * we can smash it into ints.  But we need to make the bit-size
             * agree too so we are wasting a bit of bandwidth.
             */
            unsigned orig_len = nir_alu_type_get_type_size(slots[location].type);
            unsigned new_len = nir_alu_type_get_type_size(type);

            slots[location].type = nir_type_uint | MAX2(orig_len, new_len);
         }
         assert(slots[location].index == index);
      } else {
         slots[location].type = type;
         slots[location].index = index;
      }

      slots[location].count = MAX2(slots[location].count, count);
   }

   return false;
}

static bool
collect_noperspective_varyings_fs(UNUSED nir_builder *b,
                                  nir_intrinsic_instr *intr,
                                  void *data)
{
   uint32_t *noperspective_varyings = data;

   if (intr->intrinsic != nir_intrinsic_load_interpolated_input)
      return false;

   nir_io_semantics sem = nir_intrinsic_io_semantics(intr);
   if (sem.location < VARYING_SLOT_VAR0)
      return false;

   nir_intrinsic_instr *bary_instr = nir_src_as_intrinsic(intr->src[0]);
   assert(bary_instr);
   if (nir_intrinsic_interp_mode(bary_instr) == INTERP_MODE_NOPERSPECTIVE) {
      unsigned loc = sem.location - VARYING_SLOT_VAR0;
      *noperspective_varyings |= BITFIELD_RANGE(loc, sem.num_slots);
   }

   return false;
}

uint32_t
pan_nir_collect_noperspective_varyings_fs(nir_shader *s)
{
   assert(s->info.stage == MESA_SHADER_FRAGMENT);

   uint32_t noperspective_varyings = 0;

   /* Collect from variables */
   nir_foreach_shader_in_variable(var, s) {
      if (var->data.location < VARYING_SLOT_VAR0)
         continue;

      if (var->data.interpolation != INTERP_MODE_NOPERSPECTIVE)
         continue;

      unsigned loc = var->data.location - VARYING_SLOT_VAR0;
      unsigned slots = glsl_count_attribute_slots(var->type, false);
      noperspective_varyings |= BITFIELD_RANGE(loc, slots);
   }

   /* And collect from load_interpolated_input intrinsics */
   nir_shader_intrinsics_pass(s, collect_noperspective_varyings_fs,
                              nir_metadata_all,
                              (void *)&noperspective_varyings);

   return noperspective_varyings;
}

static const struct pan_varying_format_slot hw_varying_fmt_slots[] = {{
   .location = VARYING_SLOT_POS,
   .base_type = nir_type_float,
   .ncomps = 4,
   .section = PAN_VARYING_SECTION_POSITION,
}, {
   .location = VARYING_SLOT_PSIZ,
   .base_type = nir_type_float,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_ATTRIBS,
}, {
   .location = VARYING_SLOT_LAYER,
   .base_type = nir_type_uint,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_ATTRIBS,
}, {
   .location = VARYING_SLOT_VIEWPORT,
   .base_type = nir_type_uint,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_ATTRIBS,
}, {
   .location = VARYING_SLOT_PRIMITIVE_ID,
   .base_type = nir_type_uint,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_ATTRIBS,
}};

static const struct pan_varying_layout_slot hw_varying_layout_slots[] = {{
   .location = VARYING_SLOT_POS,
   .section = PAN_VARYING_SECTION_POSITION,
   .comp_bit_size = 32,
   .ncomps = 4,
   .offset_B = 0,
}, {
   .location = VARYING_SLOT_PSIZ,
   .section = PAN_VARYING_SECTION_ATTRIBS,
   .comp_bit_size = 16,
   .ncomps = 1,
   .offset_B = 0,
}, {
   .location = VARYING_SLOT_LAYER,
   .section = PAN_VARYING_SECTION_ATTRIBS,
   .ncomps = 1,
   .comp_bit_size = 8,
   .offset_B = 2,
}, {
   .location = VARYING_SLOT_VIEWPORT,
   .section = PAN_VARYING_SECTION_ATTRIBS,
   .ncomps = 1,
   .comp_bit_size = 8,
   .offset_B = 2,
}, {
   .location = VARYING_SLOT_PRIMITIVE_ID,
   .section = PAN_VARYING_SECTION_ATTRIBS,
   .ncomps = 1,
   .comp_bit_size = 32,
   .offset_B = 12,
}};

/* On Midgard some attributes are computed on-the-fly from the drawing state,
 * those are called special and require a custom descriptor definition.
 * From v6 onwards those use the LD_VAR_SPECIAL instruction.
 * Also on Midgard, VARYING_SLOT_TEX* might be point coordinates depending on
 * the rasterizer state, if they are they should be theoretically in the special
 * section.  Since we don't know this yet we "misplace" them in the generic
 * section anyway, they won't end up in the memory layout and they'll be handled
 * by the descriptor emitter code.
 * It's not a mistake, just a "happy little accident".
 */
static const struct pan_varying_format_slot special_varying_slots[] = {{
   .location = VARYING_SLOT_POS,
   .base_type = nir_type_float,
   .ncomps = 4,
   .section = PAN_VARYING_SECTION_SPECIAL,
}, {
   .location = VARYING_SLOT_PNTC,
   .base_type = nir_type_float,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_SPECIAL,
}, {
   .location = VARYING_SLOT_FACE,
   .base_type = nir_type_uint,
   .ncomps = 1,
   .section = PAN_VARYING_SECTION_SPECIAL,
}};

static struct pan_varying_format_slot
hw_varying_fmt_slot(unsigned arch, mesa_shader_stage stage, gl_varying_slot slot)
{
   bool vs_pos = slot == VARYING_SLOT_POS && stage == MESA_SHADER_VERTEX;
   /* pos is only special in fragment shader input, not vertex shader output */
   if (arch < 6 && !vs_pos) {
      for (unsigned i = 0; i < ARRAY_SIZE(special_varying_slots); i++) {
         if (special_varying_slots[i].location == slot)
            return special_varying_slots[i];
      }
   }
   for (unsigned i = 0; i < ARRAY_SIZE(hw_varying_fmt_slots); i++) {
      if (hw_varying_fmt_slots[i].location == slot)
         return hw_varying_fmt_slots[i];
   }
   UNREACHABLE("Invalid HW varying slot");
}

static struct pan_varying_layout_slot
hw_varying_layout_slot(gl_varying_slot slot)
{
   for (unsigned i = 0; i < ARRAY_SIZE(hw_varying_layout_slots); i++) {
      if (hw_varying_layout_slots[i].location == slot)
         return hw_varying_layout_slots[i];
   }
   UNREACHABLE("Invalid HW varying slot");
}

static void
collect_varying_formats(struct pan_varying_format *format,
                        const struct pan_varying_layout *prev_layout,
                        nir_shader *nir,
                        struct slot_info *slots, unsigned slot_count,
                        uint64_t gpu_id)
{
   memset(format, 0, sizeof(*format));

   const unsigned gpu_arch = pan_arch(gpu_id);
   unsigned count = 0;
   for (unsigned i = 0; i < slot_count; i++) {
      if (!slots[i].type)
         continue;

      /* It's possible that something has been dead code eliminated between
       * when the driver locations were set on variables and here.  Don't
       * trust our compaction to match the driver.  Just copy over the index
       * and accept that there's a hole in the mapping.
       */
      unsigned idx = slots[i].index;
      count = MAX2(count, idx + 1);
      assert(count <= ARRAY_SIZE(format->slots));
      assert(format->slots[idx].base_type == nir_type_invalid);

      if (BITFIELD64_BIT(i) & PAN_HARDWARE_VARYING_BITS) {
         format->slots[idx] = hw_varying_fmt_slot(gpu_arch, nir->info.stage, i);
      } else {
         nir_alu_type type = nir_alu_type_get_base_type(slots[i].type);

         /* Optimization: LD_VAR_FLAT can only load 16-bit floats, ints must
          * be loaded as 32-bits and truncated back to 16-bits.  If we are
          * instead sure that the varying layout is 16-bits, we can force the
          * descriptor to float16 and use LD_VAR_FLAT.f16 to load the
          * bit-exact value.  We can only do this optimization for linked
          * shaders, otherwise a shader writing u32 and reading it as f16
          * would cause a float down-conversion.  Midgard has no LD_VAR_FLAT
          * and never resizes its FS loads, so the punned descriptor type
          * would introduce a real conversion there.
          */
         if (gpu_arch >= 6 && prev_layout && i >= VARYING_SLOT_VAR0 &&
             (slots[i].type == nir_type_uint16 ||
              slots[i].type == nir_type_int16)) {
            const struct pan_varying_layout_slot *prev_slot =
               pan_varying_layout_find_slot(prev_layout, i);
            if (prev_slot && prev_slot->comp_bit_size == 16)
               type = nir_type_float;
         }

         format->slots[idx] = (struct pan_varying_format_slot){
            .location = i,
            .base_type = type,
            .ncomps = slots[i].count,
            .section = PAN_VARYING_SECTION_GENERIC,
         };
      }
   }
   format->count = count;
}

void
pan_varying_collect_formats(struct pan_varying_format *format,
                            const struct pan_varying_layout *prev_layout,
                            nir_shader *nir,
                            uint64_t gpu_id)
{
   assert(nir->info.stage == MESA_SHADER_VERTEX ||
          nir->info.stage == MESA_SHADER_FRAGMENT);
   /* Only a linked FS consumes a previous stage's layout */
   assert(!prev_layout || nir->info.stage == MESA_SHADER_FRAGMENT);

   struct slot_info slots[64] = {0};
   struct walk_varyings_data wv_data = {
      .slots = slots,
   };

   nir_shader_instructions_pass(nir, walk_varyings, nir_metadata_all, &wv_data);

   collect_varying_formats(format, prev_layout, nir, slots, ARRAY_SIZE(slots),
                           gpu_id);

   if (DEBUG_PRINT)
      pan_print_varying_layout(stderr, nir, format, NULL);
}

void
pan_build_varying_layout_compact(struct pan_varying_format *format,
                                 struct pan_varying_layout *layout,
                                 nir_shader *nir, uint64_t gpu_id)
{
   struct slot_info slots[64] = {0};
   struct walk_varyings_data wv_data = {
      .slots = slots,
   };

   nir_shader_instructions_pass(nir, walk_varyings, nir_metadata_all, &wv_data);
   /* Populate the format table */
   collect_varying_formats(format, NULL, nir, slots, ARRAY_SIZE(slots), gpu_id);

   memset(layout, 0, sizeof(*layout));
   layout->count = format->count;

   unsigned generic_size_B = 0;
   for (unsigned i = 0; i < layout->count; i++) {
      const struct pan_varying_format_slot *fmt_slot =
         pan_varying_format_slot_at(format, i);
      if (!fmt_slot)
         continue;

      /* Special slots are virtual, they don't need a layout */
      if (fmt_slot->section == PAN_VARYING_SECTION_SPECIAL)
         continue;

      struct pan_varying_layout_slot *slot = &layout->slots[i];
      unsigned loc = fmt_slot->location;
      if (fmt_slot->section != PAN_VARYING_SECTION_GENERIC) {
         *slot = hw_varying_layout_slot(fmt_slot->location);
      } else {
         unsigned bit_size = nir_alu_type_get_type_size(slots[loc].type);

         unsigned size = fmt_slot->ncomps * (bit_size / 8);
         unsigned alignment = util_next_power_of_two(size);
         unsigned offset = align(generic_size_B, alignment);
         generic_size_B = offset + size;

         assert(offset < 4096);
         *slot = (struct pan_varying_layout_slot) {
            .location = loc,
            .section = PAN_VARYING_SECTION_GENERIC,
            .comp_bit_size = bit_size,
            .ncomps = fmt_slot->ncomps,
            .offset_B = offset,
         };
      }

      /* format and layout should agree in the common bits */
      assert(slot->section == fmt_slot->section);
      assert(slot->ncomps == fmt_slot->ncomps);
   }
   layout->generic_size_B = generic_size_B;

   if (DEBUG_PRINT)
      pan_print_varying_layout(stderr, nir, format, layout);
}
