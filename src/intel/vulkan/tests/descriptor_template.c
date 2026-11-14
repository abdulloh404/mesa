/* SPDX-License-Identifier: MIT */
#include "intel/vulkan/anv_private.h"
#include "test_common.h"

void descriptor_template_coverage_test(void);

void
descriptor_template_coverage_test(void)
{
   struct anv_descriptor_set_layout *layout =
      calloc(1, sizeof(*layout) + 4 * sizeof(layout->binding[0]));
   struct vk_descriptor_update_template *t =
      calloc(1, sizeof(*t) + 3 * sizeof(t->entries[0]));
   layout->binding_count = 4;
   layout->binding[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
   layout->binding[0].array_size = 2;
   /* Binding holes do not need writes. */
   layout->binding[3].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   layout->binding[3].array_size = 1;
   t->entry_count = 2;
   t->entries[0] = (struct vk_descriptor_template_entry) {
      .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .binding = 0, .array_count = 2,
   };
   t->entries[1] = (struct vk_descriptor_template_entry) {
      .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .binding = 3, .array_count = 1,
   };
   ASSERT(anv_descriptor_template_overwrites_set(layout, t));

   t->entry_count = 1;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entry_count = 2;
   t->entries[0].array_count = 1;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entries[0].array_count = 2;
   t->entries[0].array_element = 1;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entries[0].array_element = 0;
   /* Equal totals are not proof of coverage: these writes overlap. */
   t->entries[1].binding = 0;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entries[1].binding = 3;
   t->entries[1].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entries[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
   t->entry_count = 3;
   ASSERT(!anv_descriptor_template_overwrites_set(layout, t));
   t->entry_count = 2;
   ASSERT(anv_descriptor_template_overwrites_set(layout, t));
   free(t);
   free(layout);
}
