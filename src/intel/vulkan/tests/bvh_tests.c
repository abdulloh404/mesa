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

struct error_code_list_item {
   enum anv_bvh_cputree_error_code error_code;
   bool accounted_for;
   struct list_head link;
};

struct collect_error_codes_callback_context {
   struct list_head *ec_list;
   void *allocator;
};

static void
collect_error_codes_callback(struct anv_bvh_cputree_error_reason *error,
                             struct anv_bvh_cputree_base *base,
                             struct anv_bvh_cputree_node *node, void *context)
{
   struct collect_error_codes_callback_context *ctx = context;
   struct error_code_list_item *ecli =
      ralloc(ctx->allocator, struct error_code_list_item);
   ecli->error_code = error->error_code;
   ecli->accounted_for = false;
   list_add(&ecli->link, ctx->ec_list);
}

static void
collect_error_codes(struct list_head *bvhes, struct list_head *ec_list,
                    void *allocator)
{
   struct collect_error_codes_callback_context ctx = {.ec_list = ec_list,
                                                      .allocator = allocator};

   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, bvhes, link) {
      anv_bvh_cputree_for_each_error(collect_error_codes_callback, bvh, &ctx);
   }
}

static bool
validate_bvhes_and_expect_error_codes(struct list_head *dumps,
                                      bool enable_64b_rt, size_t argc, ...)
{
   struct list_head bvhes;
   void *allocator = ralloc_context(NULL);
   anv_bvh_validate_get_base_list(dumps, enable_64b_rt, &bvhes, allocator);

   struct list_head error_code_list;
   list_inithead(&error_code_list);
   collect_error_codes(&bvhes, &error_code_list, allocator);

   bool ok = true;

   va_list ap;
   va_start(ap, argc);
   for (size_t i = 0; i < argc; i++) {
      enum anv_bvh_cputree_error_code expected_ec =
         va_arg(ap, enum anv_bvh_cputree_error_code);
      bool found = false;
      list_for_each_entry_safe (struct error_code_list_item, ecli,
                                &error_code_list, link) {
         if (expected_ec == ecli->error_code) {
            ecli->accounted_for = true;
            found = true;
         }
      }
      if (!found) {
         printf("Cannot find expected error code %s\n",
                ANV_BVH_CPUTREE_EC_STRMAP[expected_ec]);
         ok = false;
      }
   }

   list_for_each_entry_safe (struct error_code_list_item, ecli,
                             &error_code_list, link) {
      if (!ecli->accounted_for) {
         printf("Found unexpected error code %s\n",
                ANV_BVH_CPUTREE_EC_STRMAP[ecli->error_code]);
         ok = false;
      }
   }

   va_end(ap);
   ralloc_free(allocator);
   return ok;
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

   ASSERT(validate_bvhes_and_expect_error_codes(&bvh_dump_list, false, 0));

#undef EXPECT_ERRCODE
#undef EXPECT_ERRORCODES
}