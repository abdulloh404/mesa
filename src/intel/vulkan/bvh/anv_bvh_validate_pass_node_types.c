#include "bvh/anv_bvh.h"
#include "anv_bvh_validate_private.h"

static void
check_node_types(struct anv_bvh_validation_context *ctx,
                 struct anv_bvh_cputree_base *base,
                 struct anv_bvh_cputree_node *node)
{
   if (!node)
      return;

   if (base->type == ANV_BVH_CPUTREE_BLAS) {
      if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF &&
          node->leaf.leaf_type == ANV_NODE_TYPE_INSTANCE) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &node->error, ANV_BVH_CPUTREE_EC_INSTANCE_LEAF_IN_BLAS, "");
      }
   } else if (base->type == ANV_BVH_CPUTREE_TLAS) {
      if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF &&
          node->leaf.leaf_type != ANV_NODE_TYPE_INSTANCE) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &node->error, ANV_BVH_CPUTREE_EC_NON_INSTANCE_LEAF_IN_TLAS,
            "");
      }
   }

   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         check_node_types(ctx, base, node->internal.children[i]);
      }
   }
}

void
anv_bvh_validate_pass_node_types(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      check_node_types(ctx, bvh, bvh->root_node);
   }
}