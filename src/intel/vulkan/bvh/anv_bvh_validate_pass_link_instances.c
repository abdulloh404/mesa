#include "util/hash_table.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"
#include "anv_private.h"

static void
find_and_link_instances(struct anv_bvh_cputree_node *node,
                        struct anv_bvh_validation_context *ctx,
                        struct anv_bvh_validation_link_instances_context *lctx)
{
   if (!node)
      return;

   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         find_and_link_instances(node->internal.children[i], ctx, lctx);
      }
   } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      if (node->leaf.leaf_type == ANV_NODE_TYPE_INSTANCE) {
         VkDeviceAddress bvh_ptr = node->leaf.instance_data->part1.bvh_ptr;
         struct anv_bvh_resolved_ptr r = anv_bvh_try_resolve_ptr(ctx, bvh_ptr);

         if (r.ptr == NULL) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error, ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_INVALID,
               "Instance node has invalid bvh_ptr pointer.");
            return;
         }

         if (r.size < sizeof(struct anv_accel_struct_header)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error,
               ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_ENOUGH_SPACE,
               "Instance node bvh_ptr does not point to BVH buffer with enough "
               "space.");
            return;
         }

         if (bvh_ptr != r.dump->device_addr) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error,
               ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_AT_START,
               "Instance node bvh_ptr does not point to start of BVH dump");
            return;
         }

         list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh,
                                   lctx->bvhes, link) {
            if (bvh_ptr == bvh->daddr) {
               _mesa_hash_table_insert(lctx->instance_node_to_blas, node, bvh);
            }
         }
      }
   }
}

void
anv_bvh_validate_pass_link_instances(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      find_and_link_instances(bvh->root_node, ctx, lctx);
   }
}