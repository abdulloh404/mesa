#include "util/u_dynarray.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

struct instance_node_array_entry {
   VkDeviceAddress daddr;
   struct anv_instance_leaf *leaf;
};

static int
__inae_cmp(const void *a, const void *b)
{
   const struct instance_node_array_entry *ia = a;
   const struct instance_node_array_entry *ib = b;

   return ia->daddr - ib->daddr;
}

static void
gather_instance_nodes(struct anv_bvh_cputree_node *node,
                      struct anv_bvh_validation_context *ctx,
                      struct util_dynarray *nodes_from_tree)
{
   if (!node)
      return;

   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         gather_instance_nodes(node->internal.children[i], ctx,
                               nodes_from_tree);
      }
   }

   if (node->type != ANV_BVH_CPUTREE_NODE_TYPE_LEAF)
      return;
   if (node->leaf.leaf_type != ANV_NODE_TYPE_INSTANCE)
      return;

   struct instance_node_array_entry entry = {.daddr = node->daddr,
                                             .leaf = node->leaf.instance_data};

   util_dynarray_append_typed(nodes_from_tree, struct instance_node_array_entry,
                              entry);
}

static void
validate_instance_count(struct anv_bvh_cputree_base *tlas,
                        struct anv_bvh_validation_context *ctx)
{
   if (!tlas->header)
      return;

   size_t instance_ptr_count = tlas->header->instance_count;
   size_t instance_table_offset = tlas->header->instance_leaves_offset;
   size_t bvh_size = tlas->dump->dump_size;

   VkDeviceAddress instance_table_daddr = tlas->daddr + instance_table_offset;
   if (instance_table_daddr % ANV_RT_BLOCK_SIZE != 0) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &tlas->error,
         ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_NOT_ALIGNED, "");
      return;
   }

   size_t instance_table_end =
      instance_table_offset + instance_ptr_count * sizeof(uint64_t);

   if (instance_table_end > bvh_size) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &tlas->error,
         ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE,
         "Given instance_leaves_offset does not leave enough space for "
         "instance pointer table.");
      return;
   }

   if (!tlas->root_node)
      return;

   struct util_dynarray nodes_from_tree;
   util_dynarray_init(&nodes_from_tree, ctx->allocator);
   gather_instance_nodes(tlas->root_node, ctx, &nodes_from_tree);

   uint64_t *instance_table =
      (uint64_t *)(tlas->dump->bo->map + tlas->header->instance_leaves_offset);

   bool instance_table_valid = true;

   struct util_dynarray nodes_from_header_fields;
   util_dynarray_init(&nodes_from_header_fields, ctx->allocator);
   for (size_t i = 0; i < instance_ptr_count; i++) {
      VkDeviceAddress daddr = instance_table[i];
      struct anv_bvh_resolved_ptr res = anv_bvh_try_resolve_ptr(ctx, daddr);

      if (!res.ptr) {
         instance_table_valid = false;
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tlas->error,
            ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_INVALID,
            "Instance table pointer %" PRIu64 " (ptr=0x%" PRIx64
            ") does not point anywhere.",
            i, daddr);
         continue;
      }

      if (res.dump != tlas->dump) {
         instance_table_valid = false;
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tlas->error,
            ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_IN_WRONG_BVH, "");
         continue;
      }

      struct instance_node_array_entry entry = {.daddr = daddr,
                                                .leaf = res.ptr};
      util_dynarray_append_typed(&nodes_from_header_fields,
                                 struct instance_node_array_entry, entry);
   }

   if (!instance_table_valid) {
      return;
   }

   if (util_dynarray_num_elements(&nodes_from_tree,
                                  struct instance_node_array_entry) !=
       instance_ptr_count) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &tlas->error, ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_SIZE_MISMATCH,
         "Stated instance leaf count does not match actual number of "
         "instance leaves.");
      return;
   }

   qsort(nodes_from_tree.data, instance_ptr_count,
         sizeof(struct instance_node_array_entry), __inae_cmp);
   qsort(nodes_from_header_fields.data, instance_ptr_count,
         sizeof(struct instance_node_array_entry), __inae_cmp);

   for (size_t i = 0; i < instance_ptr_count; i++) {
      struct instance_node_array_entry *entry_from_tree = util_dynarray_element(
         &nodes_from_tree, struct instance_node_array_entry, i);
      struct instance_node_array_entry *entry_from_header_fields =
         util_dynarray_element(&nodes_from_header_fields,
                               struct instance_node_array_entry, i);

      if (entry_from_tree->daddr != entry_from_header_fields->daddr) {
         anv_bvh_cputree_error_attach_reasonf(
            ctx, &tlas->error,
            ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_DEVICE_ADDR_MISMATCH,
            "Instance %" PRIu64 "'s device address does not match.");
      }
   }
}

void
anv_bvh_validate_pass_instance_table(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      if (bvh->type != ANV_BVH_CPUTREE_TLAS)
         continue;
      validate_instance_count(bvh, ctx);
   }
}