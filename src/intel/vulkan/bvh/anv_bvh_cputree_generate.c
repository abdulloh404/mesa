#include "util/ralloc.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

static void
anv_bvh_validate_ensure_header_traversible(
   const struct anv_bvh_validation_context *ctx,
   struct anv_bvh_cputree_base *base,
   const struct anv_accel_struct_header *header,
   const struct anv_bvh_dump *dump, bool *is_header_ptr_valid)
{
   *is_header_ptr_valid = false;

   /* ensure theres enough space for header */
   if (dump->dump_size < sizeof(struct anv_accel_struct_header)) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &base->error,
         ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_ENOUGH_SPACE, "");
      return;
   }

   /* at this point we at least know we can safely dereference header*/
   *is_header_ptr_valid = true;
}

static struct anv_bvh_cputree_node *
anv_bvh_validate_traverse_node(const struct anv_bvh_validation_context *ctx,
                               VkDeviceAddress daddr, uint32_t node_type,
                               uint32_t size_incr, size_t depth)
{
   struct anv_bvh_resolved_ptr res = anv_bvh_try_resolve_ptr(ctx, daddr);
   struct anv_bvh_cputree_node *cnode =
      ralloc(ctx->allocator, struct anv_bvh_cputree_node);
   cnode->daddr = daddr;
   cnode->error = NULL;
   cnode->type = ANV_BVH_CPUTREE_NODE_TYPE_ERROR;

   if (depth >= ANV_BVH_CPUTREE_RECURSION_DEPTH_LIMIT) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &cnode->error, ANV_BVH_CPUTREE_EC_NODE_RECURSION_LIMIT_REACHED,
         "");
      return cnode;
   }

   if (!anv_bvh_node_type_valid(node_type)) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &cnode->error, ANV_BVH_CPUTREE_EC_NODE_TYPE_INVALID, "");
      return cnode;
   }

   if (!res.ptr) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &cnode->error, ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_INVALID, "");
      return cnode;
   }

   if (res.size < anv_bvh_get_node_size(node_type)) {
      anv_bvh_cputree_error_attach_reasonf(
         ctx, &cnode->error,
         ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_NOT_ENOUGH_SPACE, "");
      return cnode;
   }

   if (node_type == ANV_NODE_TYPE_INTERNAL) {
      cnode->type = ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL;
      cnode->internal.internal_data = res.ptr;
      struct anv_internal_node *inode = res.ptr;

      uint32_t my_node_type = BITS(4, 0, inode->node_type);

      bool is_mixed = my_node_type == ANV_NODE_TYPE_MIXED;

      VkDeviceAddress curr_child_offset =
         daddr + inode->child_block_offset * ANV_RT_BLOCK_SIZE;

      for (size_t i = 0; i < 6; i++) {
         bool is_child_invalid =
            inode->lower_x[i] & 0x80 && !(inode->upper_x[i] & 0x80);

         if (is_child_invalid) {
            cnode->internal.children[i] = NULL;
            continue;
         }

         uint32_t child_node_type =
            is_mixed ? BITS(6, 2, inode->data[i].block_incr_and_start_prim)
                     : my_node_type;

         uint32_t size_incr =
            BITS(2, 0, inode->data[i].block_incr_and_start_prim) *
            ANV_RT_BLOCK_SIZE;

         cnode->internal.children[i] = anv_bvh_validate_traverse_node(
            ctx, curr_child_offset, child_node_type, size_incr, depth + 1);

         curr_child_offset += size_incr;
      }

   } else {
      cnode->type = ANV_BVH_CPUTREE_NODE_TYPE_LEAF;
      cnode->leaf.instance_data = NULL;
      cnode->leaf.leaf_count = size_incr / anv_bvh_get_node_size(node_type);
      cnode->leaf.leaf_type = node_type;
      cnode->leaf.leaf_data = res.ptr;
   }

   return cnode;
}

struct anv_bvh_cputree_base *
anv_bvh_cputree_create(struct anv_bvh_validation_context *ctx,
                       struct anv_bvh_dump *dump,
                       enum anv_bvh_cputree_base_type type)
{
   struct anv_bvh_cputree_base *base =
      ralloc(ctx->allocator, struct anv_bvh_cputree_base);
   base->header = NULL;
   base->type = type;
   base->root_node = NULL;
   base->daddr = dump->device_addr;
   base->error = NULL;
   base->dump = dump;
   list_inithead(&base->link);

   struct anv_accel_struct_header *header = dump->bo->map;

   bool is_header_valid;

   anv_bvh_validate_ensure_header_traversible(ctx, base, header, dump,
                                              &is_header_valid);

   if (is_header_valid) {
      base->header = header;

      /* if rootNodeOffset isn't equal to ANV_RT_BVH_HEADER_SIZE
         then everything else after that will be nonsense */
      if (header->rootNodeOffset != ANV_RT_BVH_HEADER_SIZE) {
         return base;
      }

      base->root_node = anv_bvh_validate_traverse_node(
         ctx, dump->device_addr + header->rootNodeOffset,
         ANV_NODE_TYPE_INTERNAL, sizeof(struct anv_internal_node), 0);
   } else {
      return base;
   }

   return base;
}