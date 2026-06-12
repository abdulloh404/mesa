#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

static void
validate_quad(struct anv_bvh_validation_context *ctx,
              struct anv_bvh_dump *blas_dump, struct anv_bvh_cputree_node *tree)
{
   for (size_t i = 0; i < tree->leaf.leaf_count; i++) {
      /* ensure vertices are finite and non-NaN */
      struct anv_quad_leaf_node *quad = &tree->leaf.quad_data[i];
      float *v = &quad->v[0][0];
      uint32_t pointcount = quad_node_point_count(quad);
      for (uint32_t i = 0; i < pointcount * 3; i++) {
         if (isinff(v[i])) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &tree->error, ANV_BVH_CPUTREE_EC_QUAD_LEAF_INFINITY_VERTEX,
               "Entry %d in quad leaf vertex list is "
               "not finite.",
               i);
         }
         if (isnanf(v[i])) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &tree->error, ANV_BVH_CPUTREE_EC_QUAD_LEAF_NAN_VERTEX,
               "Entry %d in quad leaf vertex list is "
               "NaN.",
               i);
         }
      }

      /* if there's two triangles, ensure the second one */
      /* is not a degenerate triangle */
      uint8_t j0 = BITS(18, 16, quad->prim_index1_delta);
      uint8_t j1 = BITS(20, 18, quad->prim_index1_delta);
      uint8_t j2 = BITS(22, 20, quad->prim_index1_delta);
      bool is_second_degen =
         (j0 == j1 || j1 == j2 || j0 == j2) && !(j0 == 0 && j1 == 0 && j2 == 0);
      if (is_second_degen) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tree->error,
            ANV_BVH_CPUTREE_EC_QUAD_LEAF_DEGENERATE_SECOND_TRIANGLE,
            "Second triangle is degenerate; has indices "
            "j0=%d, j1=%d, j2=%d",
            j0, j1, j2);
      }

      /* ensure primitive indices are in range */
      uint32_t prim0_index = quad->prim_index0;
      uint32_t prim1_index = prim0_index + (quad->prim_index1_delta & (0xffff));
      if (prim0_index >= blas_dump->primitive_count) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tree->error,
            ANV_BVH_CPUTREE_EC_QUAD_LEAF_OUT_OF_RANGE_PRIMITIVE,
            "First triangle primitive index "
            "out-of-range (%d >= %d).",
            prim0_index, blas_dump->primitive_count);
      }
      if (prim1_index >= blas_dump->primitive_count) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tree->error,
            ANV_BVH_CPUTREE_EC_QUAD_LEAF_OUT_OF_RANGE_PRIMITIVE,
            "Second triangle primitive index "
            "out-of-range (%d >= %d).",
            prim1_index, blas_dump->primitive_count);
      }
   }
}

static void
look_for_and_validate_quads(struct anv_bvh_validation_context *ctx,
                            struct anv_bvh_dump *blas_dump,
                            struct anv_bvh_cputree_node *node)
{
   if (!node)
      return;
   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      if (node->leaf.leaf_type == ANV_NODE_TYPE_QUAD) {
         validate_quad(ctx, blas_dump, node);
      }
   } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         look_for_and_validate_quads(ctx, blas_dump,
                                     node->internal.children[i]);
      }
   }
}

void
anv_bvh_validate_pass_quad_leaf(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      if (bvh->type != ANV_BVH_CPUTREE_BLAS)
         continue;
      look_for_and_validate_quads(ctx, bvh->dump, bvh->root_node);
   }
}