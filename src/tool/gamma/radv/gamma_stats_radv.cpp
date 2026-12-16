
#include "gamma_stats_radv.h"
#include "bvh_defines.h"

#include "util/compiler.h"
#include "util/half_float.h"
#include "util/macros.h"

struct radv_bvh_stats_gfx10_3 {
   uint32_t max_depth;
   float sah;
   uint32_t box16_node_count;
   uint32_t box32_node_count;
   uint32_t triangle_node_count;
   uint32_t instance_node_count;
   uint32_t procedural_node_count;
};

struct radv_bvh_stats_gfx12 {
   uint32_t max_depth;
   float sah;
   uint32_t box_node_count;
   uint32_t primitive_node_count;
   uint32_t instance_node_count;
};

static void
radv_gather_bvh_stats_gfx10_3(const uint8_t *bvh, uint32_t node_id, uint32_t depth, float p,
                              struct radv_bvh_stats_gfx10_3 *stats)
{
   uint32_t node_type = node_id & 7;
   const void *node = bvh + ((node_id & (~7u)) << 3);

   stats->max_depth = MAX2(stats->max_depth, depth);

   switch (node_type) {
   case radv_bvh_node_box16: {
      stats->sah += 1.0 * p;
      stats->box16_node_count++;

      const struct radv_bvh_box16_node *box16 = (const struct radv_bvh_box16_node *)node;
      for (uint32_t i = 0; i < 4; i++) {
         if (box16->children[i] != 0xffffffff) {
            float extent[3] = {
               _mesa_half_to_float(box16->coords[i].max_x) - _mesa_half_to_float(box16->coords[i].min_x),
               _mesa_half_to_float(box16->coords[i].max_y) - _mesa_half_to_float(box16->coords[i].min_y),
               _mesa_half_to_float(box16->coords[i].max_z) - _mesa_half_to_float(box16->coords[i].min_z),
            };
            float surface_area = 2 * (extent[0] * extent[1] + extent[0] * extent[2] + extent[1] * extent[2]);
            radv_gather_bvh_stats_gfx10_3(bvh, box16->children[i], depth + 1, surface_area, stats);
         }
      }

      break;
   }
   case radv_bvh_node_box32: {
      stats->sah += 1.5 * p;
      stats->box32_node_count++;

      const struct radv_bvh_box32_node *box32 = (const struct radv_bvh_box32_node *)node;
      for (uint32_t i = 0; i < 4; i++) {
         if (box32->children[i] != 0xffffffff) {
            float extent[3] = {
               box32->coords[i].max.x - box32->coords[i].min.x,
               box32->coords[i].max.y - box32->coords[i].min.y,
               box32->coords[i].max.z - box32->coords[i].min.z,
            };
            float surface_area = 2 * (extent[0] * extent[1] + extent[0] * extent[2] + extent[1] * extent[2]);
            radv_gather_bvh_stats_gfx10_3(bvh, box32->children[i], depth + 1, surface_area, stats);
         }
      }

      break;
   }
   case radv_bvh_node_instance: {
      stats->sah += 2.0 * p;
      stats->instance_node_count++;
      break;
   }
   case radv_bvh_node_triangle:
      stats->sah += 2.0 * p;
      stats->triangle_node_count++;
      break;
   case radv_bvh_node_aabb:
      stats->sah += 4.0 * p;
      stats->procedural_node_count++;
      break;
   default:
      break;
   }
}

static void
radv_gather_bvh_stats_gfx12(const uint8_t *bvh, uint32_t node_id, uint32_t depth, float surface_area,
                            struct radv_bvh_stats_gfx12 *stats)
{
   uint32_t node_type = node_id & 0xf;
   const void *node = bvh + ((node_id & (~0xf)) << 3);

   stats->max_depth = MAX2(stats->max_depth, depth);

   switch (node_type) {
   case radv_bvh_node_box32: {
      stats->box_node_count++;
      stats->sah += 0.5 * surface_area;

      const struct radv_gfx12_box_node *src = (const struct radv_gfx12_box_node *)node;

      uint32_t valid_child_count_minus_one = src->child_count_exponents >> 28;

      if (valid_child_count_minus_one != 0xf) {
         uint32_t internal_id = src->internal_base_id;
         uint32_t primitive_id = src->primitive_base_id;

         uint32_t exponents[3] = {
            src->child_count_exponents & 0xff,
            (src->child_count_exponents >> 8) & 0xff,
            (src->child_count_exponents >> 16) & 0xff,
         };
         float extent[3] = {
            uif(exponents[0] << 23),
            uif(exponents[1] << 23),
            uif(exponents[2] << 23),
         };

         for (uint32_t i = 0; i <= valid_child_count_minus_one; i++) {
            uint32_t child_type = (src->children[i].dword2 >> 24) & 0xf;
            uint32_t child_size = src->children[i].dword2 >> 28;

            uint32_t child_id;
            if (child_type == radv_bvh_node_box32) {
               child_id = internal_id | child_type;
               internal_id += (child_size * RADV_GFX12_BVH_NODE_SIZE) >> 3;
            } else {
               child_id = primitive_id | child_type;
               primitive_id += (child_size * RADV_GFX12_BVH_NODE_SIZE) >> 3;
            }

            float min[3] = {
               (float)(src->children[i].dword0 & 0xfff) / 0x1000 * extent[0],
               (float)((src->children[i].dword0 >> 12) & 0xfff) / 0x1000 * extent[1],
               (float)(src->children[i].dword1 & 0xfff) / 0x1000 * extent[2],
            };
            float max[3] = {
               (float)(((src->children[i].dword1 >> 12) & 0xfff) + 1) / 0x1000 * extent[0],
               (float)((src->children[i].dword2 & 0xfff) + 1) / 0x1000 * extent[1],
               (float)(((src->children[i].dword2 >> 12) & 0xfff) + 1) / 0x1000 * extent[2],
            };
            float child_extent[3] = {
               max[0] - min[0],
               max[1] - min[1],
               max[2] - min[2],
            };
            float child_surface_area = 2 * (child_extent[0] * child_extent[1] + child_extent[0] * child_extent[2] +
                                            child_extent[1] * child_extent[2]);

            if (isinf(child_surface_area) || isnan(child_surface_area))
               child_surface_area = 0;

            radv_gather_bvh_stats_gfx12(bvh, child_id, depth + 1, child_surface_area, stats);
         }
      }

      break;
   }
   case radv_bvh_node_instance: {
      stats->instance_node_count++;
      stats->sah += 0.7 * surface_area;
      break;
   }
   case radv_bvh_node_triangle:
      stats->primitive_node_count++;
      FALLTHROUGH;
   default:
      stats->sah += 1.0 * surface_area;
      break;
   }
}

std::map<std::string, double>
gamma_get_bvh_stats_radv(const void *data)
{
   struct radv_accel_struct_header *header = (struct radv_accel_struct_header *)data;

   std::map<std::string, double> result;

   float extent[3] = {
      header->aabb.max.x - header->aabb.min.x,
      header->aabb.max.y - header->aabb.min.y,
      header->aabb.max.z - header->aabb.min.z,
   };
   float surface_area = 2 * (extent[0] * extent[1] + extent[0] * extent[2] + extent[1] * extent[2]);
   if (isinf(surface_area) || isnan(surface_area))
      surface_area = 0;

   if (header->bvh8) {
      struct radv_bvh_stats_gfx12 stats = {0};
      radv_gather_bvh_stats_gfx12((const uint8_t *)data + header->bvh_offset, RADV_BVH_ROOT_NODE, 1, surface_area,
                                  &stats);
      result["MaxDepth"] = stats.max_depth;
      result["BoxNodeCount"] = stats.box_node_count;
      result["PrimitiveNodeCount"] = stats.primitive_node_count;
      result["InstanceNodeCount"] = stats.instance_node_count;
      result["SAH"] = stats.sah;
   } else {
      struct radv_bvh_stats_gfx10_3 stats = {0};
      radv_gather_bvh_stats_gfx10_3((const uint8_t *)data + header->bvh_offset, RADV_BVH_ROOT_NODE, 1, surface_area,
                                    &stats);
      result["MaxDepth"] = stats.max_depth;
      result["Box16NodeCount"] = stats.box16_node_count;
      result["Box32NodeCount"] = stats.box32_node_count;
      result["TriangleNodeCount"] = stats.triangle_node_count;
      result["InstanceNodeCount"] = stats.instance_node_count;
      result["ProceduralNodeCount"] = stats.procedural_node_count;
      result["SAH"] = stats.sah;
   }

   result["IterationCount"] = header->iteration_count;

   return result;
}
