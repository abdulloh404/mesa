#include "util/hash_table.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"
#include "anv_private.h"

#define BETWEEN(lo, hi, x) (x >= lo && x <= hi)

#define IN_AABB(aabb, tx, ty, tz)                                              \
   BETWEEN((aabb)->min.x, (aabb)->max.x, tx) &&                                \
      BETWEEN((aabb)->min.y, (aabb)->max.y, ty) &&                             \
      BETWEEN((aabb)->min.z, (aabb)->max.z, tz)

static bool
quad_node_has_second_tri(struct anv_quad_leaf_node *node)
{
   return BITS(18, 16, node->prim_index1_delta) ||
          BITS(20, 18, node->prim_index1_delta) ||
          BITS(22, 20, node->prim_index1_delta);
}

static uint32_t
quad_node_point_count(struct anv_quad_leaf_node *node)
{
   if (!quad_node_has_second_tri(node)) {
      return 3;
   }
   return MAX4(3, BITS(18, 16, node->prim_index1_delta),
               BITS(20, 18, node->prim_index1_delta),
               BITS(22, 20, node->prim_index1_delta));
}

static bool
anv_bvh_is_quad_leaf_aabb_bounds(struct anv_quad_leaf_node *node, vk_aabb *aabb)
{

   uint32_t point_count = quad_node_point_count(node);

   for (uint32_t i = 0; i < point_count; i++) {
      float x = node->v[i][0];
      float y = node->v[i][1];
      float z = node->v[i][2];

      bool in_bounds = IN_AABB(aabb, x, y, z);

      if (!in_bounds)
         return false;
   }

   return true;
}

static void
transform_point_by(vec3 *point_dst, vec3 *point_src, float *obj2world_matrix,
                   float *obj2world_trans)
{
   vec3 point_temp = *point_src;

   point_dst->x = obj2world_matrix[0] * point_temp.x +
                  obj2world_matrix[3] * point_temp.y +
                  obj2world_matrix[6] * point_temp.z;

   point_dst->y = obj2world_matrix[1] * point_temp.x +
                  obj2world_matrix[4] * point_temp.y +
                  obj2world_matrix[7] * point_temp.z;

   point_dst->z = obj2world_matrix[2] * point_temp.x +
                  obj2world_matrix[5] * point_temp.y +
                  obj2world_matrix[8] * point_temp.z;

   point_dst->x += obj2world_trans[0];
   point_dst->y += obj2world_trans[1];
   point_dst->z += obj2world_trans[2];
}

static bool
anv_bvh_is_transformed_quad_leaf_in_aabb_bounds(struct anv_quad_leaf_node *node,
                                                vk_aabb *aabb,
                                                float *obj2world_matrix,
                                                float *obj2world_trans)
{
   if (!obj2world_matrix || !obj2world_trans) {
      return anv_bvh_is_quad_leaf_aabb_bounds(node, aabb);
   }

   uint32_t point_count = quad_node_point_count(node);

   for (uint32_t i = 0; i < point_count; i++) {
      vec3 point_src;
      point_src.x = node->v[i][0];
      point_src.y = node->v[i][1];
      point_src.z = node->v[i][2];

      vec3 point_dst;
      transform_point_by(&point_dst, &point_src, obj2world_matrix,
                         obj2world_trans);

      bool in_bounds = IN_AABB(aabb, point_dst.x, point_dst.y, point_dst.z);

      if (!in_bounds)
         return false;
   }

   return true;
}

static bool
anv_bvh_is_aabb_within_aabb(vk_aabb *parent, vk_aabb *child)
{
   return IN_AABB(parent, child->min.x, child->min.y, child->min.z) &&
          IN_AABB(parent, child->max.x, child->max.y, child->max.z);
}

static bool
anv_bvh_is_transformed_aabb_within_aabb(vk_aabb *parent, vk_aabb *child,
                                        float *obj2world_matrix,
                                        float *obj2world_trans)
{
   if (!obj2world_matrix || !obj2world_trans) {
      return anv_bvh_is_aabb_within_aabb(parent, child);
   }

   /* if any of the eight vertices of the child aabb
    * are outside of the parent aabb, then we know
    * the child aabb isn't within it. */
   for (uint32_t i = 0; i < 8; i++) {
      vec3 point_src = {.x = i % 2 ? child->max.x : child->min.x,
                        .y = (i / 2) % 2 ? child->max.y : child->min.y,
                        .z = (i / 4) % 2 ? child->max.z : child->min.z};
      vec3 point_dst;
      transform_point_by(&point_dst, &point_src, obj2world_matrix,
                         obj2world_trans);
      if (!IN_AABB(parent, point_dst.x, point_dst.y, point_dst.z)) {
         return false;
      }
   }
   return true;
}

static void
anv_bvh_get_internal_node_parent_aabb(struct anv_internal_node *node,
                                      vk_aabb *aabb)
{
   float sx = powf(2.0, node->lower[0]);
   float sy = powf(2.0, node->lower[1]);
   float sz = powf(2.0, node->lower[2]);

   aabb->min.x = node->lower[0];
   aabb->min.y = node->lower[1];
   aabb->min.z = node->lower[2];

   aabb->max.x = aabb->min.x + sx;
   aabb->max.y = aabb->min.y + sy;
   aabb->max.z = aabb->min.z + sz;
}

static void
anv_bvh_get_internal_node_child_aabb(struct anv_internal_node *node,
                                     vk_aabb *aabb, uint32_t child_index)
{
   float sx = powf(2.0, (float)node->exp_x);
   float sy = powf(2.0, (float)node->exp_y);
   float sz = powf(2.0, (float)node->exp_z);

   float lx = (float)node->lower_x[child_index] / 256.0;
   float ly = (float)node->lower_y[child_index] / 256.0;
   float lz = (float)node->lower_z[child_index] / 256.0;

   float ux = (float)node->upper_x[child_index] / 256.0;
   float uy = (float)node->upper_y[child_index] / 256.0;
   float uz = (float)node->upper_z[child_index] / 256.0;

   aabb->min.x = node->lower[0] + sx * lx;
   aabb->min.y = node->lower[1] + sy * ly;
   aabb->min.z = node->lower[2] + sz * lz;

   aabb->max.x = node->lower[0] + sx * ux;
   aabb->max.y = node->lower[1] + sy * uy;
   aabb->max.z = node->lower[2] + sz * uz;
}

static bool
anv_bvh_aabb_is_finite(const struct anv_accel_struct_header *header)
{
   return isfinite(header->aabb.min.x) && isfinite(header->aabb.min.y) &&
          isfinite(header->aabb.min.z) && isfinite(header->aabb.max.x) &&
          isfinite(header->aabb.max.y) && isfinite(header->aabb.max.z);
}

struct aabb_validation_context {
   struct aabb_validation_context *next;
   float *rotation;
   float *translation;
   struct anv_bvh_cputree_node *node;
   VkDeviceAddress header_daddr;
   vk_aabb *aabb;
};

#define BAD_MIN_MAX_ORDERING(aabb)                                             \
   ((aabb).min.x > (aabb).max.x || (aabb).min.y > (aabb).max.y ||              \
    (aabb).min.z > (aabb).max.z)

static void
anv_bvh_validate_aabbs_helper(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx,
   struct anv_bvh_cputree_node *node, struct aabb_validation_context *aabb_val)
{
   if (!node)
      return;

   struct aabb_validation_context child_aabb_val;
   child_aabb_val.next = aabb_val;
   child_aabb_val.node = node;
   child_aabb_val.header_daddr = 0;

   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      vk_aabb aabb;

      child_aabb_val.rotation = NULL;
      child_aabb_val.translation = NULL;
      child_aabb_val.aabb = &aabb;

      for (size_t i = 0; i < 6; i++) {
         if (!node->internal.children[i])
            continue;

         anv_bvh_get_internal_node_child_aabb(node->internal.internal_data,
                                              &aabb, i);
         if (BAD_MIN_MAX_ORDERING(aabb)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &node->error,
               ANV_BVH_CPUTREE_EC_NODE_AABB_WRONG_MIN_MAX_ORDERING, "");
            continue;
         }

         anv_bvh_validate_aabbs_helper(ctx, lctx, node->internal.children[i],
                                       &child_aabb_val);
      }

   } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      if (node->leaf.leaf_type == ANV_NODE_TYPE_INSTANCE) {
         struct hash_entry *blas_he =
            _mesa_hash_table_search(lctx->instance_node_to_blas, node);
         if (!blas_he)
            return;
         struct anv_bvh_cputree_base *blas = blas_he->data;
         if (!blas->header)
            return;
         if (!blas->root_node)
            return;
         if (BAD_MIN_MAX_ORDERING(blas->header->aabb)) {
            anv_bvh_cputree_error_attach_reasonf(
               ctx, &blas->error,
               ANV_BVH_CPUTREE_EC_HEADER_AABB_WRONG_MIN_MAX_ORDERING, "");
            return;
         }

         child_aabb_val.rotation =
            &node->leaf.instance_data->part1.obj2world_vx_x;
         child_aabb_val.translation =
            &node->leaf.instance_data->part0.obj2world_p_x;

         child_aabb_val.aabb = &blas->header->aabb;
         child_aabb_val.header_daddr = node->leaf.instance_data->part1.bvh_ptr;

         anv_bvh_validate_aabbs_helper(ctx, lctx, blas->root_node,
                                       &child_aabb_val);
      } else if (node->leaf.leaf_type == ANV_NODE_TYPE_PROCEDURAL) {
         /**
          * Don't bother checking procedural nodes because
          * they're allowed to return false positives, as
          * per the Vulkan spec:
          *
          * "In the case of AABB geometries, implementations
          * may increase their size in an acceleration
          * structure in order to mitigate precision issues.
          * This may result in false positive intersections
          * being reported to the application."
          */

      } else if (node->leaf.leaf_type == ANV_NODE_TYPE_QUAD) {
         for (size_t i = 0; i < node->leaf.leaf_count; i++) {
            struct anv_quad_leaf_node *quad = &node->leaf.quad_data[i];

            struct aabb_validation_context *curr_aabb_val = aabb_val;

            float *rotation = NULL;
            float *translation = NULL;
            struct anv_bvh_cputree_node *instance = NULL;

            for (; curr_aabb_val; curr_aabb_val = curr_aabb_val->next) {
               if (!anv_bvh_is_transformed_quad_leaf_in_aabb_bounds(
                      quad, curr_aabb_val->aabb, rotation, translation)) {

                  char *instance_str = "";

                  if (instance) {
                     instance_str = ralloc_asprintf(ctx->allocator,
                                                    "Instance 0x%" PRIx64 ":",
                                                    instance->daddr);
                  }

                  if (!curr_aabb_val->node ||
                      curr_aabb_val->node->type ==
                         ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
                     anv_bvh_cputree_error_attach_reasonf(
                        ctx, &node->error,
                        !curr_aabb_val->next
                           ? ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_ROOT_BOUNDS
                           : ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_ROOT_BOUNDS,
                        "%s Quad leaf 0x%" PRIx64 " does not fit inside AABB "
                        "specified "
                        "by header at "
                        "0x%" PRIx64 ".",
                        instance_str, node->daddr, curr_aabb_val->header_daddr);

                  } else if (curr_aabb_val->node->type ==
                             ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
                     anv_bvh_cputree_error_attach_reasonf(
                        ctx, &node->error,
                        rotation
                           ? ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS
                           : ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS,
                        "%s Quad leaf 0x%" PRIx64 " does not fit inside AABB "
                        "specified "
                        "by internal node ancestor at "
                        "0x%" PRIx64 ".",
                        instance_str, node->daddr, curr_aabb_val->node->daddr);
                  }

                  if (instance)
                     ralloc_free((void *)instance_str);
               }

               if (curr_aabb_val->rotation) {
                  rotation = curr_aabb_val->rotation;
                  instance = curr_aabb_val->node;
               }
               if (curr_aabb_val->translation) {
                  translation = curr_aabb_val->translation;
               }
            }
         }
      }
   }
}

void
anv_bvh_validate_pass_aabbs(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      if (!bvh->header)
         continue;
      if (bvh->type == ANV_BVH_CPUTREE_BLAS)
         continue;
      struct aabb_validation_context aabb_val = {0};
      if (BAD_MIN_MAX_ORDERING(bvh->header->aabb)) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &bvh->error,
            ANV_BVH_CPUTREE_EC_HEADER_AABB_WRONG_MIN_MAX_ORDERING, "");
         return;
      }
      aabb_val.aabb = &bvh->header->aabb;
      aabb_val.header_daddr = bvh->daddr;
      anv_bvh_validate_aabbs_helper(ctx, lctx, bvh->root_node, &aabb_val);
   }
}