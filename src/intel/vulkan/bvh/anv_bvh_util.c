#include "util/list.h"
#include "anv_bvh.h"
#include "anv_bvh_validate_private.h"

size_t
anv_bvh_get_node_size(uint32_t node_type)
{
   if (node_type == ANV_NODE_TYPE_INSTANCE)
      return sizeof(struct anv_instance_leaf);
   if (node_type == ANV_NODE_TYPE_QUAD)
      return sizeof(struct anv_quad_leaf_node);
   if (node_type == ANV_NODE_TYPE_PROCEDURAL)
      return sizeof(struct anv_procedural_leaf_node);
   if (node_type == ANV_NODE_TYPE_INTERNAL)
      return sizeof(struct anv_internal_node);
   UNREACHABLE("Unrecognized node type.");
}

bool
anv_bvh_node_type_valid(uint32_t node_type)
{
   return (node_type == ANV_NODE_TYPE_INSTANCE) ||
          (node_type == ANV_NODE_TYPE_QUAD) ||
          (node_type == ANV_NODE_TYPE_PROCEDURAL) ||
          (node_type == ANV_NODE_TYPE_INTERNAL);
}

VkDeviceAddress
anv_bvh_decode_start_node_ptr(const struct anv_bvh_validation_context *ctx,
                              VkDeviceAddress ptr)
{
   if (ctx->enable_64b_rt)
      return ptr;

   VkDeviceAddress low48 = ptr & 0x0000ffffffffffffull;
   if (low48 & (1ull << 47))
      low48 |= 0xffff000000000000ull;

   return low48;
}

struct anv_bvh_resolved_ptr
anv_bvh_try_resolve_ptr(const struct anv_bvh_validation_context *ctx,
                        VkDeviceAddress device_addr)
{
   struct anv_bvh_resolved_ptr out = {.dump = NULL, .ptr = NULL, .size = 0};

   list_for_each_entry_safe (struct anv_bvh_dump, bvh_dump, ctx->bvh_dumps,
                             link) {
      VkDeviceAddress start = bvh_dump->device_addr;
      VkDeviceAddress end = start + bvh_dump->dump_size;
      uint64_t offset = device_addr - start;
      if (device_addr >= start && device_addr < end) {
         out.dump = bvh_dump;
         out.ptr = (uint8_t *)bvh_dump->bo->map + offset;
         out.size = bvh_dump->dump_size - offset;
         return out;
      }
   }

   return out;
}

bool
quad_node_has_second_tri(struct anv_quad_leaf_node *node)
{
   return BITS(18, 16, node->prim_index1_delta) ||
          BITS(20, 18, node->prim_index1_delta) ||
          BITS(22, 20, node->prim_index1_delta);
}

uint32_t
quad_node_point_count(struct anv_quad_leaf_node *node)
{
   if (!quad_node_has_second_tri(node)) {
      return 3;
   }
   return MAX4(3, BITS(18, 16, node->prim_index1_delta),
               BITS(20, 18, node->prim_index1_delta),
               BITS(22, 20, node->prim_index1_delta));
}