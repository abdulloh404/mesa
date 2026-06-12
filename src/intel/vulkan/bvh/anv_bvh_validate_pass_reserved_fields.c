#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

static void
look_for_and_validate_reserved_fields(struct anv_bvh_validation_context *ctx,
                                      struct anv_bvh_dump *blas_dump,
                                      struct anv_bvh_cputree_node *node)
{
   if (!node)
      return;
   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      struct anv_prim_leaf_desc *pd = node->leaf.leaf_data;
      if (BITS(29, 24, pd->geometry_id_and_flags)) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION, "");
      }

      if (BITS(32, 31, pd->geometry_id_and_flags)) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION, "");
      }

      if (node->leaf.leaf_type == ANV_NODE_TYPE_QUAD) {
         if (BITS(32, 23, node->leaf.quad_data->prim_index1_delta)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION,
               "");
         }
      }

      if (node->leaf.leaf_type == ANV_NODE_TYPE_INSTANCE) {
         if (BITS(29, 24, node->leaf.instance_data->part0.DW1)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION,
               "");
         }
         if (BITS(32, 31, node->leaf.instance_data->part0.DW1)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION,
               "");
         }
      }

   } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      if (BITS(8, 4, node->internal.internal_data->node_type)) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &node->error, ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION, "");
      }

      for (size_t i = 0; i < 6; i++) {
         look_for_and_validate_reserved_fields(ctx, blas_dump,
                                               node->internal.children[i]);
      }
   }
}

void
anv_bvh_validate_pass_reserved_fields(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      look_for_and_validate_reserved_fields(ctx, bvh->dump, bvh->root_node);
   }
}