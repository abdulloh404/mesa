#include <stdarg.h>
#include "bvh/anv_bvh.h"
#include "bvh/anv_bvh_dump_serialize.h"
#include "bvh/anv_bvh_validate_private.h"
#include "bvh/dumpset.bvh.h"
#include "util/macros.h"
#include "util/ralloc.h"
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

static bool
is_quad(struct anv_bvh_cputree_node *node)
{
   return node && node->type == ANV_BVH_CPUTREE_NODE_TYPE_LEAF &&
          node->leaf.leaf_type == ANV_NODE_TYPE_QUAD;
}

static struct anv_bvh_cputree_node *
get_first_internal_node_with_two_quad_children_helper(
   struct anv_bvh_cputree_node *tree)
{
   if (tree->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      if (is_quad(tree->internal.children[0]) &&
          is_quad(tree->internal.children[1])) {
         return tree;
      }

      for (size_t i = 0; i < 6; i++) {
         struct anv_bvh_cputree_node *candidate =
            get_first_internal_node_with_two_quad_children_helper(
               tree->internal.children[i]);
         if (candidate)
            return candidate;
      }
   }
   return NULL;
}

static struct anv_bvh_cputree_node *
get_first_internal_node_with_two_quad_children(
   struct list_head *bvh_dumps
   //  struct anv_bvh_validation_context *ctx, VkDeviceAddress daddr
)
{
   struct anv_bvh_validation_context ctx = {.bvh_dumps = bvh_dumps,
                                            .enable_64b_rt = false,
                                            .allocator = ralloc_context(NULL)};

   struct list_head bvhes;
   list_inithead(&bvhes);

   anv_bvh_validate_get_base_list(&ctx, &bvhes);

   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, &bvhes, link) {
      struct anv_bvh_cputree_node *candidate =
         get_first_internal_node_with_two_quad_children_helper(bvh->root_node);
      if (candidate)
         return candidate;
   }

   UNREACHABLE("Should have found a quad child!");

   //   ctx->mem_ctx = ralloc_context(NULL);
   //   struct anv_bvh_cputree_node *tree = cputree_from_daddr(ctx, daddr,
   //   false); uint64_t errors = anv_bvh_cputree_error_code_bits(tree); if
   //   (errors) {
   //     anv_bvh_cputree_print_errors_only(ctx, tree, 0);
   //   }
   //   ASSERT(errors == 0);
   //   return get_first_internal_node_with_two_quad_children_helper(tree);
}

#define EXPECT_ERRCODE(err)                                                    \
   ASSERT(validate_bvhes_and_expect_error_codes(bvh_dump_list, false, 1, err));
#define EXPECT_ERRCODES(...)                                                   \
   ASSERT(validate_bvhes_and_expect_error_codes(bvh_dump_list, false,          \
                                                __VA_ARGS__));

#define OUT_OF_BOUNDS                                                          \
   ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS,               \
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS,            \
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_ROOT_BOUNDS,            \
      ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_ROOT_BOUNDS

static void
anv_bvh_validate_test_quad_leaf(struct list_head *bvh_dump_list,
                                struct anv_quad_leaf_node *quadleaf)
{
   /* ========= Quad Node Fields ========== */
   ASSERT(quadleaf);

   /* make sure we've actually properly reversed all the
    * changes to the BVH dump */
   EXPECT_ERRCODES(0);

   /* prim_index0 */
   uint32_t old_index0 = quadleaf->prim_index0;
   quadleaf->prim_index0 = 99999999;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_OUT_OF_RANGE_PRIMITIVE);
   quadleaf->prim_index0 = old_index0;

   /* prim_index1_delta */
   uint32_t old_index1_delta = quadleaf->prim_index1_delta;
   quadleaf->prim_index1_delta |= 0x39ffff; /*j0=1, j1=2, j2=3*/
   float old_vert4[3];
   memcpy(old_vert4, quadleaf->v[3], sizeof(quadleaf->v[3]));
   memcpy(quadleaf->v[3], quadleaf->v[0], sizeof(quadleaf->v[3]));
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_OUT_OF_RANGE_PRIMITIVE);
   memcpy(quadleaf->v[3], old_vert4, sizeof(quadleaf->v[3]));
   quadleaf->prim_index1_delta &= ~0xffff;
   EXPECT_ERRCODES(0); /* make sure it works with 2 triangles */
   quadleaf->prim_index1_delta = old_index1_delta;

   quadleaf->prim_index1_delta |= 0x3f0000; /* j0=j1=j2 = 3 */
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_QUAD_LEAF_DEGENERATE_SECOND_TRIANGLE);
   quadleaf->prim_index1_delta = old_index1_delta;

   quadleaf->prim_index1_delta &=
      0xffc0ffff; /* j0=j1=j2 = 0 (single-triangle case) */
   EXPECT_ERRCODES(0);
   quadleaf->prim_index1_delta = old_index1_delta;

   /* v */
   float old_v0_x = quadleaf->v[0][0];
   quadleaf->v[0][0] = INFINITY;
   EXPECT_ERRCODES(5, ANV_BVH_CPUTREE_EC_QUAD_LEAF_INFINITY_VERTEX,
                   OUT_OF_BOUNDS);

   quadleaf->v[0][0] = NAN;
   EXPECT_ERRCODES(5, ANV_BVH_CPUTREE_EC_QUAD_LEAF_NAN_VERTEX, OUT_OF_BOUNDS);
   quadleaf->v[0][0] = old_v0_x;

   float old_v3_x = quadleaf->v[3][0];
   quadleaf->v[3][0] = INFINITY;
   EXPECT_ERRCODES(0);
   quadleaf->v[3][0] = old_v3_x;
}

void
anv_bvh_validate_test(void);

void
anv_bvh_validate_test(void)
{

   struct list_head bvh_dump_list_;
   struct list_head *bvh_dump_list = &bvh_dump_list_;
   struct anv_bvh_dump *dumpset;
   get_dumpset(bvh_dump_list, &dumpset);

   ASSERT(validate_bvhes_and_expect_error_codes(bvh_dump_list, false, 0));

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
   EXPECT_ERRCODES(
      1, ANV_BVH_CPUTREE_EC_HEADER_ROOT_NODE_NOT_IMMEDIATELY_AFTER_HEADER);
   tlas_header->rootNodeOffset = old_rno;

   tlas_dump->dump_size = 257;
   EXPECT_ERRCODES(3, ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_NOT_ENOUGH_SPACE,
                   ANV_BVH_CPUTREE_EC_HEADER_SIZE_LARGER_THAN_DUMP,
                   ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE);
   tlas_dump->dump_size = old_dump_size;

   struct anv_internal_node *tlas_root_node =
      tlas_dump->bo->map + tlas_header->rootNodeOffset;
   struct anv_internal_node *blas_root_node =
      blas_dump->bo->map + blas_header->rootNodeOffset;

   uint64_t old_rootnode_type = tlas_root_node->node_type;
   tlas_root_node->node_type = 0xf;
   EXPECT_ERRCODES(2, ANV_BVH_CPUTREE_EC_NODE_TYPE_INVALID,
                   ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_SIZE_MISMATCH);
   tlas_root_node->node_type = old_rootnode_type;

   uint64_t old_rootnode_cbo = blas_root_node->child_block_offset;
   blas_root_node->child_block_offset = 0;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NODE_RECURSION_LIMIT_REACHED);
   blas_root_node->child_block_offset = old_rootnode_cbo;

   /* Test instance node linking */

   struct list_head bvhes;
   void *allocator = ralloc_context(NULL);
   anv_bvh_validate_get_base_list_and_validate(bvh_dump_list, false, &bvhes,
                                               allocator);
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
   EXPECT_ERRCODES(2, ANV_BVH_CPUTREE_EC_NON_INSTANCE_LEAF_IN_TLAS,
                   ANV_BVH_CPUTREE_EC_HEADER_TLAS_HAS_NO_INSTANCE_LEAF_OFFSET);
   blas_dump->geometry_type = VK_GEOMETRY_TYPE_TRIANGLES_KHR;

   tlas_dump->geometry_type = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
   EXPECT_ERRCODES(2, ANV_BVH_CPUTREE_EC_INSTANCE_LEAF_IN_BLAS,
                   ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_NONZERO_INSTANCE_COUNT);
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

   /* various assorted header fields */

   /* rootNodeOffset */
   tlas_header->rootNodeOffset += 1;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_HEADER_ROOT_NODE_NOT_IMMEDIATELY_AFTER_HEADER);
   tlas_header->rootNodeOffset -= 1;
   tlas_header->rootNodeOffset += 64;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_HEADER_ROOT_NODE_NOT_IMMEDIATELY_AFTER_HEADER);
   tlas_header->rootNodeOffset -= 64;

   /* compacted_size */
   uint64_t old_comp_size = tlas_header->compacted_size;
   tlas_header->compacted_size = 999999999;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_HEADER_COMPACTED_SIZE_LARGER_THAN_REGULAR_SIZE);
   tlas_header->compacted_size = old_comp_size;

   /* serialization_size */
   uint64_t old_ser_size = tlas_header->serialization_size;
   tlas_header->serialization_size = 1;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_HEADER_SERIALIZATION_SIZE_SMALLER_THAN_REGULAR_SIZE)
   tlas_header->serialization_size = old_ser_size;

   /* size */
   uint64_t old_size = tlas_header->size;
   uint64_t old_compacted_size = tlas_header->compacted_size;
   uint64_t old_serialization_size = tlas_header->serialization_size;
   tlas_header->size = 255;
   tlas_header->compacted_size = 255;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_SIZE_TOO_SMALL);
   tlas_header->size = 99999999;
   tlas_header->serialization_size = 999999999;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_SIZE_LARGER_THAN_DUMP);
   tlas_header->size = old_size;
   tlas_header->compacted_size = old_compacted_size;
   tlas_header->serialization_size = old_serialization_size;

   /* instance_count */
   blas_header->instance_count = 1;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_NONZERO_INSTANCE_COUNT)
   blas_header->instance_count = 0;

   /* self_ptr */
   tlas_header->self_ptr++;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_SELF_PTR_INVALID);
   tlas_header->self_ptr--;

   /* enable_64b_rt */
   tlas_header->enable_64b_rt = true;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_64B_RT_MISMATCH)
   tlas_header->enable_64b_rt = false;

   /* instance instance tree/table tests */

   /* instance leaves offset */
   uint64_t old_inst_leaf_offset = tlas_header->instance_leaves_offset;
   tlas_header->instance_leaves_offset += 1;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_NOT_ALIGNED);
   tlas_header->instance_leaves_offset = 9999999 * 64;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE);
   tlas_header->instance_leaves_offset = old_inst_leaf_offset;

   tlas_header->instance_count += 999;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE);
   tlas_header->instance_count -= 999;
   tlas_header->instance_count -= 1;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_SIZE_MISMATCH);
   tlas_header->instance_count += 1;

   uint64_t *instance_table =
      (void *)tlas_header + tlas_header->instance_leaves_offset;
   instance_table[0] += 999999 * 64;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_INVALID);
   instance_table[0] -= 999999 * 64;
   instance_table[0] += 64;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_DEVICE_ADDR_MISMATCH);
   instance_table[0] -= 64;

   uint64_t old_instance_table0 = instance_table[0];
   instance_table[0] = blas_dump->device_addr;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_IN_WRONG_BVH);
   instance_table[0] = old_instance_table0;

   /* quad leaf tests */
   anv_bvh_validate_test_quad_leaf(bvh_dump_list, quadleaf);

   struct anv_bvh_cputree_node *with_two_quad_children =
      get_first_internal_node_with_two_quad_children(bvh_dump_list);
   struct anv_internal_node *with_two_qc_internal =
      with_two_quad_children->internal.internal_data;
   struct anv_quad_leaf_node *quadleaf0 =
      with_two_quad_children->internal.children[0]->leaf.quad_data;
   struct anv_quad_leaf_node *quadleaf1 =
      with_two_quad_children->internal.children[1]->leaf.quad_data;
   ASSERT(quadleaf0->prim_index1_delta & (1 << 22));
   ASSERT(quadleaf1->prim_index1_delta & (1 << 22));

   /* save old node state */
   struct anv_quad_leaf_node quadleaf1_temp;
   memcpy(&quadleaf1_temp, quadleaf1, sizeof(struct anv_quad_leaf_node));
   struct anv_internal_node with_two_qc_temp;
   memcpy(&with_two_qc_temp, with_two_qc_internal,
          sizeof(struct anv_internal_node));

   /* modify nodes to create a two-quad leaf */
   /* disable 2nd leaf node (since it's now part of the first leaf) */
   with_two_qc_internal->lower_x[1] = 255;
   with_two_qc_internal->upper_x[1] = 0;
   /* change block_incr to fit two leaves */
   with_two_qc_internal->data[0].block_incr_and_start_prim =
      (with_two_qc_internal->data[0].block_incr_and_start_prim & ~0x3) | 0x2;
   /* clone 2nd triangle into 1st triangle data to avoid aabb issues */
   memcpy(quadleaf1, quadleaf0, sizeof(struct anv_quad_leaf_node));
   /* disable "last" bit of first quadleaf */
   quadleaf0->prim_index1_delta &= ~(1 << 22);
   EXPECT_ERRCODES(0);

   /* ensure that validator works on both individual quads */
   anv_bvh_validate_test_quad_leaf(bvh_dump_list, quadleaf0);
   anv_bvh_validate_test_quad_leaf(bvh_dump_list, quadleaf1);

   /* reset changes to nodes */
   memcpy(quadleaf1, &quadleaf1_temp, sizeof(struct anv_quad_leaf_node));
   memcpy(with_two_qc_internal, &with_two_qc_temp,
          sizeof(struct anv_internal_node));
   quadleaf0->prim_index1_delta |= (1 << 22);
   with_two_qc_internal->data[0].block_incr_and_start_prim =
      (with_two_qc_internal->data[0].block_incr_and_start_prim & ~0x3) | 0x1;
   /* ensure our reversions worked */
   EXPECT_ERRCODES(0);

   struct anv_instance_leaf *instance =
      (void *)tlas_root_node +
      ANV_RT_BLOCK_SIZE * tlas_root_node->child_block_offset;
   uint64_t start_node_ptr = instance->part0.QW_startNodePtr;

   /* QW_startNodePtr */

   instance->part0.QW_startNodePtr = 0;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER);

   instance->part0.QW_startNodePtr = 99999999999ull * 64ull;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER);

   instance->part0.QW_startNodePtr =
      tlas_dump->device_addr + sizeof(struct anv_accel_struct_header);
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER);

   instance->part0.QW_startNodePtr = start_node_ptr + 1;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER);
   instance->part0.QW_startNodePtr = start_node_ptr;

   /* world2obj_**_* */
   /* obj2world_**_* */

   float world2obj_00_old = instance->part0.world2obj_vx_x;
   instance->part0.world2obj_vx_x += 0.01;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD);
   instance->part0.world2obj_vx_x = world2obj_00_old;
   instance->part0.world2obj_vx_x -= 0.01;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD);
   instance->part0.world2obj_vx_x = world2obj_00_old;

   /* obj2world_p_* */
   /* world2obj_p_* */

   float world2obj_px_old = instance->part1.world2obj_p_x;
   instance->part1.world2obj_p_x -= 0.01;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD);
   instance->part1.world2obj_p_x = world2obj_px_old;
   instance->part1.world2obj_p_x += 0.01;
   EXPECT_ERRCODE(
      ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD);
   instance->part1.world2obj_p_x = world2obj_px_old;

   /* we already tested bvh_ptr; no point doing it again */

   /* reserved bits */

   /* reserved bits in primitive desc */
   uint32_t oldflags = quadleaf->leaf_desc.geometry_id_and_flags;
   quadleaf->leaf_desc.geometry_id_and_flags = oldflags | 0x0f000000;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);

   quadleaf->leaf_desc.geometry_id_and_flags = oldflags | 0x10000000;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);

   quadleaf->leaf_desc.geometry_id_and_flags = oldflags | 0x80000000;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   quadleaf->leaf_desc.geometry_id_and_flags = oldflags;

   /* reserved bits in quad node */
   uint32_t old_index1_delta = quadleaf->prim_index1_delta;
   quadleaf->prim_index1_delta =
      old_index1_delta | 0xff800000; // set all the reserved bits to 1
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   quadleaf->prim_index1_delta =
      old_index1_delta | 0x00800000; // set the lsb to 1 only
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   quadleaf->prim_index1_delta =
      old_index1_delta | 0x80000000; // set the msb to 1 only
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   quadleaf->prim_index1_delta = old_index1_delta;

   /* reserved bits in instance node */
   uint32_t old_dw1 = instance->part0.DW1;
   instance->part0.DW1 = old_dw1 | 0x1f000000;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   instance->part0.DW1 = old_dw1 | 0x80000000;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   instance->part0.DW1 = old_dw1;

   /* reserved bits in internal node */
   uint32_t old_nodetype = tlas_root_node->node_type;
   tlas_root_node->node_type = old_nodetype | 0xf0;
   EXPECT_ERRCODE(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION);
   tlas_root_node->node_type = old_nodetype;

   /* ensure we didnt break the BVH after all that */
   ASSERT(validate_bvhes_and_expect_error_codes(bvh_dump_list, false, 0));

#undef EXPECT_ERRCODE
#undef EXPECT_ERRCODES
}