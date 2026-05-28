#include "util/hash_table.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

static float
dot4(float *a, size_t astride, float *b, size_t bstride)
{
   return *a * *b + *(a + astride) * *(b + bstride) +
          *(a + astride * 2) * *(b + bstride * 2) +
          *(a + astride * 3) * *(b + bstride * 3);
}

static void
matmul4x4_row_major(float *out, float *a, float *b)
{
   for (size_t j = 0; j < 4; j++) {
      for (size_t i = 0; i < 4; i++) {
         out[j * 4 + i] = dot4(a + j * 4, 1, b + i, 4);
      }
   }
}

static void
assemble_mat4x4_row_major_from_instance_transform(float *out,
                                                  float *colmajor_3x3,
                                                  float *translation)
{
   /* top-left 3x3 */
   out[0] = colmajor_3x3[0];
   out[1] = colmajor_3x3[3];
   out[2] = colmajor_3x3[6];
   out[4] = colmajor_3x3[1];
   out[5] = colmajor_3x3[4];
   out[6] = colmajor_3x3[7];
   out[8] = colmajor_3x3[2];
   out[9] = colmajor_3x3[5];
   out[10] = colmajor_3x3[8];

   /* transform */
   out[3] = translation[0];
   out[7] = translation[1];
   out[11] = translation[2];

   /* bottom row */
   out[12] = 0;
   out[13] = 0;
   out[14] = 0;
   out[15] = 1;
}

static void
validate_instance_node_matrix_inverses(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_cputree_error_reason **error, struct anv_instance_leaf *node)
{
   float world2obj_rm[16];
   float obj2world_rm[16];

   assemble_mat4x4_row_major_from_instance_transform(
      world2obj_rm, &node->part0.world2obj_vx_x, &node->part1.world2obj_p_x);
   assemble_mat4x4_row_major_from_instance_transform(
      obj2world_rm, &node->part1.obj2world_vx_x, &node->part0.obj2world_p_x);

   float should_be_ident[16];

   matmul4x4_row_major(should_be_ident, world2obj_rm, obj2world_rm);

   float ident[16] = {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f,
                      0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f};

   for (size_t i = 0; i < 16; i++) {
      if (fabs(ident[i] - should_be_ident[i]) > 0.0001f) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, error,
            ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD,
            "World2obj and obj2world matrices of this "
            "instance node are not inverses.");
         return;
      }
   }

   return;
}

static void
validate_instance_node_qw_startnodeptr(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx,
   struct anv_bvh_cputree_node *node)
{
   struct anv_instance_leaf *ileaf = node->leaf.instance_data;

   struct hash_entry *blas_he =
      _mesa_hash_table_search(lctx->instance_node_to_blas, node);
   if (!blas_he)
      return;

   struct anv_bvh_cputree_base *blas = blas_he->data;

   VkDeviceAddress expected_root_node_daddr =
      anv_bvh_decode_start_node_ptr(ctx, ileaf->part0.QW_startNodePtr);

   VkDeviceAddress actual_root_node_daddr =
      blas->daddr + blas->header->rootNodeOffset;

   if (expected_root_node_daddr != actual_root_node_daddr) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &node->error,
         ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER, "");
   }
}

static void
validate_instance(struct anv_bvh_validation_context *ctx,
                  struct anv_bvh_validation_link_instances_context *lctx,
                  struct anv_bvh_cputree_node *node)
{
   validate_instance_node_matrix_inverses(ctx, &node->error,
                                          node->leaf.instance_data);
   validate_instance_node_qw_startnodeptr(ctx, lctx, node);
}

static void
look_for_and_validate_instances(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx,
   struct anv_bvh_dump *tlas_dump, struct anv_bvh_cputree_node *node)
{
   if (!node)
      return;
   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      if (node->leaf.leaf_type == ANV_NODE_TYPE_INSTANCE) {
         validate_instance(ctx, lctx, node);
      }
   } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         look_for_and_validate_instances(ctx, lctx, tlas_dump,
                                         node->internal.children[i]);
      }
   }
}

void
anv_bvh_validate_pass_instance_leaf(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      if (bvh->type != ANV_BVH_CPUTREE_TLAS)
         continue;
      look_for_and_validate_instances(ctx, lctx, bvh->dump, bvh->root_node);
   }
}