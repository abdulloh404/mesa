#include <stdarg.h>
#include "bvh/anv_bvh.h"
#include "bvh/anv_bvh_dump_serialize.h"
#include "bvh/anv_bvh_validate_private.h"
#include "bvh/dumpset.bvh.h"
#include "vulkan/vulkan_core.h"
#include "test_common.h"
static void
get_dumpset(struct list_head *bvh_dump_list, struct anv_bvh_dump **dumpset)
{
   uint64_t count;
   anv_bvh_dumpset_deserialize_mem(dumpset_bin, dumpset, &count);
   list_inithead(bvh_dump_list);
   for (size_t i = 0; i < count; i++) {
      list_addtail(&(*dumpset)[i].link, bvh_dump_list);
   }
}

static struct anv_bvh_cputree_node *
get_first_node_of_type_helper_node(struct anv_bvh_cputree_node *node,
                                   uint32_t nodetype, uint32_t leaftype)
{
   if (!node)
      return NULL;

   if (nodetype == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
         return node;
      }
   } else if (nodetype == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
      if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
         for (size_t i = 0; i < 6; i++) {
            struct anv_bvh_cputree_node *candidate =
               get_first_node_of_type_helper_node(node->internal.children[i],
                                                  nodetype, leaftype);
            if (candidate)
               return candidate;
         }
      } else if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF) {
         if (node->leaf.leaf_type == leaftype)
            return node;
      }
      return NULL;
   } else {
      assert("Unrecognized node type.");
   }
   return NULL;
}

static struct anv_bvh_cputree_node *
get_first_node_of_type(struct list_head *bvhes, uint32_t nodetype,
                       uint32_t leaftype)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, bvhes, link) {
      struct anv_bvh_cputree_node *candidate =
         get_first_node_of_type_helper_node(bvh->root_node, nodetype, leaftype);
      if (candidate)
         return candidate;
   }
   assert("Unable to find specified node type.");
   return NULL;
}

void
anv_bvh_validate_test(void);

void
anv_bvh_validate_test(void)
{
#define EXPECT_ERRCODE(err)                                                    \
   ASSERT(validate_bvhes_and_expect_error_codes(&bvh_dump_list, false, 1, err));
#define EXPECT_ERRCODES(...)                                                   \
   ASSERT(validate_bvhes_and_expect_error_codes(&bvh_dump_list, false,         \
                                                __VA_ARGS__));

   struct list_head bvh_dump_list;
   struct anv_bvh_dump *dumpset;
   get_dumpset(&bvh_dump_list, &dumpset);

   ASSERT(validate_bvhes_and_expect_error_codes(&bvh_dump_list, false, 0));

   struct anv_bvh_dump *tlas_dump = &dumpset[3];
   struct anv_bvh_dump *blas_dump = &dumpset[0];

   struct anv_accel_struct_header *tlas_header = tlas_dump->bo->map;
   struct anv_accel_struct_header *blas_header = blas_dump->bo->map;

   /* Test CPU Tree construction */

   uint64_t old_dump_size = tlas_dump->dump_size;
   tlas_dump->dump_size = 64;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_ENOUGH_SPACE);
   tlas_dump->dump_size = old_dump_size;

   uint64_t old_rno = tlas_header->rootNodeOffset;
   tlas_header->rootNodeOffset = 1048576;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_INVALID);
   tlas_header->rootNodeOffset = old_rno;

   tlas_dump->dump_size = 257;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_NOT_ENOUGH_SPACE);
   tlas_dump->dump_size = old_dump_size;

   struct anv_internal_node *tlas_root_node =
      tlas_dump->bo->map + tlas_header->rootNodeOffset;
   struct anv_internal_node *blas_root_node =
      blas_dump->bo->map + blas_header->rootNodeOffset;

   uint64_t old_rootnode_type = tlas_root_node->node_type;
   tlas_root_node->node_type = 0xf;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NODE_TYPE_INVALID);
   tlas_root_node->node_type = old_rootnode_type;

   uint64_t old_rootnode_cbo = blas_root_node->child_block_offset;
   blas_root_node->child_block_offset = 0;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NODE_RECURSION_LIMIT_REACHED);
   blas_root_node->child_block_offset = old_rootnode_cbo;

   /* Test instance node linking */

   struct list_head bvhes;
   void *allocator = ralloc_context(NULL);
   anv_bvh_validate_get_base_list(&bvh_dump_list, false, &bvhes, allocator);
   struct anv_bvh_cputree_node *inst_node = get_first_node_of_type(
      &bvhes, ANV_BVH_CPUTREE_NODE_TYPE_LEAF, ANV_NODE_TYPE_INSTANCE);
   uint64_t old_bvh_ptr = inst_node->leaf.instance_data->part1.bvh_ptr;
   inst_node->leaf.instance_data->part1.bvh_ptr = 0;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_INVALID);
   inst_node->leaf.instance_data->part1.bvh_ptr =
      old_bvh_ptr + blas_header->size - 64;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_ENOUGH_SPACE);
   inst_node->leaf.instance_data->part1.bvh_ptr = old_bvh_ptr + 64;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_AT_START);
   inst_node->leaf.instance_data->part1.bvh_ptr = old_bvh_ptr;

   /* test node types */

   blas_dump->geometry_type = VK_GEOMETRY_TYPE_INSTANCES_KHR;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NON_INSTANCE_LEAF_IN_TLAS);
   blas_dump->geometry_type = VK_GEOMETRY_TYPE_TRIANGLES_KHR;

   tlas_dump->geometry_type = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_LEAF_IN_BLAS);
   tlas_dump->geometry_type = VK_GEOMETRY_TYPE_INSTANCES_KHR;

   /* aabb bounds issues */

   /* bad header bounds */
   vk_aabb old_aabb = tlas_header->aabb;
   vk_aabb bad_aabb = {
      .min =
         {
            .x = 10.0f,
            .y = 10.0f,
            .z = 10.0f,
         },
      .max =
         {
            .x = 10.01f,
            .y = 10.01f,
            .z = 10.01f,
         },
   };
   tlas_header->aabb = bad_aabb;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_ROOT_BOUNDS);
   tlas_header->aabb = old_aabb;
   old_aabb = blas_header->aabb;
   blas_header->aabb = bad_aabb;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_ROOT_BOUNDS);
   blas_header->aabb = old_aabb;

   /* bad node bounds */
   int8_t old_exp_x = blas_root_node->exp_x;
   blas_root_node->exp_x = -120;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS);
   blas_root_node->exp_x = old_exp_x;
   old_exp_x = tlas_root_node->exp_x;
   tlas_root_node->exp_x = -120;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS);
   tlas_root_node->exp_x = old_exp_x;

   /* bad quantization grid */
   float old_lower_x = blas_root_node->lower[0];
   blas_root_node->lower[0] = 999.0f;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS)
   blas_root_node->lower[0] = old_lower_x;
   old_lower_x = tlas_root_node->lower[0];
   tlas_root_node->lower[0] = 999.0f;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS)
   tlas_root_node->lower[0] = old_lower_x;

   /* make quadleaf triangle too big */
   struct anv_quad_leaf_node *quadleaf =
      get_first_node_of_type(&bvhes, ANV_BVH_CPUTREE_NODE_TYPE_LEAF,
                             ANV_NODE_TYPE_QUAD)
         ->leaf.quad_data;
   float old_v0_x = quadleaf->v[0][0];
   quadleaf->v[0][0] = 999.0f;
   EXPECT_ERRCODES(
      4, ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_ROOT_BOUNDS,
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_ROOT_BOUNDS,
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS,
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS);
   quadleaf->v[0][0] = old_v0_x;

   /* aabb min/max ordering */
   old_aabb = tlas_header->aabb;
   tlas_header->aabb.min.x = 999.f;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_AABB_WRONG_MIN_MAX_ORDERING);
   tlas_header->aabb = old_aabb;
   uint8_t prev_lower_z = blas_root_node->lower_z[0];
   uint8_t prev_upper_z = blas_root_node->upper_z[0];
   blas_root_node->lower_z[0] = 100;
   blas_root_node->upper_z[0] = 99;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NODE_AABB_WRONG_MIN_MAX_ORDERING);
   blas_root_node->lower_z[0] = prev_lower_z;
   blas_root_node->upper_z[0] = prev_upper_z;

   ASSERT(validate_bvhes_and_expect_error_codes(&bvh_dump_list, false, 0));

#undef EXPECT_ERRCODE
#undef EXPECT_ERRCODES
}