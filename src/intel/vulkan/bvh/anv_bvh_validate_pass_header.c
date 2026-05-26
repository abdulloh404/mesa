#include "bvh/anv_bvh.h"
#include "vulkan/vulkan_core.h"
#include "anv_bvh_validate_private.h"

static void
validate_header(struct anv_bvh_validation_context *ctx,
                struct anv_bvh_dump *dump, struct anv_bvh_cputree_base *base)
{
   struct anv_accel_struct_header *header = base->header;
   struct anv_bvh_cputree_error_reason **error = &base->error;
#define ERRORIF(cond, ...)                                                     \
   if (cond) {                                                                 \
      anv_bvh_cputree_error_attach_reasonf(ctx, error, __VA_ARGS__);           \
   }

   if (!header)
      return;

   ERRORIF(header->self_ptr != dump->device_addr,
           ANV_BVH_CPUTREE_EC_HEADER_SELF_PTR_INVALID, "");
   ERRORIF(header->size == 0, ANV_BVH_CPUTREE_EC_HEADER_SIZE_TOO_SMALL, "");
   ERRORIF(header->size < ANV_RT_BVH_HEADER_SIZE,
           ANV_BVH_CPUTREE_EC_HEADER_SIZE_TOO_SMALL, "");
   ERRORIF(header->size > dump->dump_size,
           ANV_BVH_CPUTREE_EC_HEADER_SIZE_LARGER_THAN_DUMP, "");
   ERRORIF(header->compacted_size > header->size,
           ANV_BVH_CPUTREE_EC_HEADER_COMPACTED_SIZE_LARGER_THAN_REGULAR_SIZE,
           "");
   ERRORIF(
      header->serialization_size < header->size,
      ANV_BVH_CPUTREE_EC_HEADER_SERIALIZATION_SIZE_SMALLER_THAN_REGULAR_SIZE,
      "");
   ERRORIF(header->instance_leaves_offset % ANV_RT_BLOCK_SIZE != 0,
           ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_NOT_ALIGNED, "");
   ERRORIF(header->instance_leaves_offset > dump->dump_size,
           ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE, "");
   ERRORIF(header->rootNodeOffset != ANV_RT_BVH_HEADER_SIZE,
           ANV_BVH_CPUTREE_EC_HEADER_ROOT_NODE_NOT_IMMEDIATELY_AFTER_HEADER,
           "");
   ERRORIF(header->enable_64b_rt != ctx->enable_64b_rt,
           ANV_BVH_CPUTREE_EC_HEADER_64B_RT_MISMATCH, "");

   if (base->type == ANV_BVH_CPUTREE_TLAS) {
      ERRORIF(dump->geometry_type != VK_GEOMETRY_TYPE_INSTANCES_KHR,
              ANV_BVH_CPUTREE_EC_HEADER_TLAS_HAS_WRONG_GEO_TYPE, "");
      ERRORIF(
         header->instance_count == 0 || header->instance_leaves_offset == 0,
         ANV_BVH_CPUTREE_EC_HEADER_TLAS_HAS_NO_INSTANCE_LEAF_OFFSET, "");
   } else {
      ERRORIF(dump->geometry_type == VK_GEOMETRY_TYPE_INSTANCES_KHR,
              ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_WRONG_GEO_TYPE, "");
      ERRORIF(header->instance_count > 0,
              ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_NONZERO_INSTANCE_COUNT, "");
   }

#undef ERRORIF
}

void
anv_bvh_validate_pass_header(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx)
{
   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, lctx->bvhes,
                             link) {
      if (!bvh->header)
         continue;
      validate_header(ctx, bvh->dump, bvh);
   }
}