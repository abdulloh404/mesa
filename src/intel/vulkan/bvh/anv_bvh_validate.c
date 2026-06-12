#include "util/hash_table.h"
#include "util/list.h"
#include <vulkan/vulkan.h>
#include "anv_bvh_validate_private.h"

void
anv_bvh_validate_get_base_list(struct anv_bvh_validation_context *ctx,
                               struct list_head *bvhes)
{

   list_for_each_entry_safe (struct anv_bvh_dump, bvh_dump, ctx->bvh_dumps,
                             link) {
      if (bvh_dump->dump_type != BVH_ANV)
         continue;
      struct anv_bvh_cputree_base *base = anv_bvh_cputree_create(
         ctx, bvh_dump,
         bvh_dump->geometry_type == VK_GEOMETRY_TYPE_INSTANCES_KHR
            ? ANV_BVH_CPUTREE_TLAS
            : ANV_BVH_CPUTREE_BLAS);
      list_addtail(&base->link, bvhes);
   }
}

void
anv_bvh_validate_get_base_list_and_validate(struct list_head *list,
                                            bool enable_64b_rt,
                                            struct list_head *bvhes,
                                            void *allocator)
{
   list_inithead(bvhes);

   struct anv_bvh_validation_context ctx = {.bvh_dumps = list,
                                            .enable_64b_rt = enable_64b_rt,
                                            .allocator = allocator};

   anv_bvh_validate_get_base_list(&ctx, bvhes);

   struct anv_bvh_validation_link_instances_context lctx = {
      .instance_node_to_blas = _mesa_pointer_hash_table_create(allocator),
      .bvhes = bvhes};

   anv_bvh_validate_pass_link_instances(&ctx, &lctx);

   struct list_head ec_list;
   list_inithead(&ec_list);
   collect_error_codes(bvhes, &ec_list, allocator);

   bool hit_recursion_limit = false;

   list_for_each_entry_safe (struct error_code_list_item, ecli, &ec_list,
                             link) {
      if (ecli->error_code == ANV_BVH_CPUTREE_EC_NODE_RECURSION_LIMIT_REACHED) {
         hit_recursion_limit = true;
      }
   }

   if (hit_recursion_limit) {
      printf("Hit recursion limit; skipping indepth tests.\n");
      return;
   }

   anv_bvh_validate_pass_header(&ctx, &lctx);
   anv_bvh_validate_pass_node_types(&ctx, &lctx);
   anv_bvh_validate_pass_aabbs(&ctx, &lctx);
   anv_bvh_validate_pass_instance_table(&ctx, &lctx);
   anv_bvh_validate_pass_quad_leaf(&ctx, &lctx);
   anv_bvh_validate_pass_instance_leaf(&ctx, &lctx);
   anv_bvh_validate_pass_reserved_fields(&ctx, &lctx);
}

void
anv_bvh_validate(struct list_head *list, bool enable_64b_rt)
{
   void *allocator = ralloc_context(NULL);

   struct list_head bvhes;
   anv_bvh_validate_get_base_list_and_validate(list, enable_64b_rt, &bvhes,
                                               allocator);

   printf("Validating BVHes... \n");
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, &bvhes, link) {
      printf("Found %s at VkDeviceAddress=0x%" PRIx64 "\n",
             bvh->type == ANV_BVH_CPUTREE_TLAS ? "TLAS" : "BLAS", bvh->daddr);
   }

   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, &bvhes, link) {
      bool has_errors = anv_bvh_cputree_print_all_errors(bvh);
      if (!has_errors) {
         printf("BVH %" PRIx64 ": No errors found!\n", bvh->daddr);
      }
   }

   ralloc_free(allocator);
}