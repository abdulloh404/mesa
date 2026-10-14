/*
 * Copyright © 2026 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include "gamma_file_view.h"

#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <imgui.h>
#include <memory>
#include <stdint.h>
#include <vector>
#include <unordered_set>

#include "imgui_internal.h"

#include "shaders/gamma_shader_interface.h"
#include "util/gamma_format.h"
#include "util/macros.h"
#include "vulkan/vulkan_core.h"

#include "compiler/spirv/spirv.h"

#include "gamma_app.h"
#include "gamma_util.h"
#include "lvp_acceleration_structure.h"

static gamma_aabb
vk_aabb_to_gamma(vk_aabb aabb)
{
   return {
      .min = {aabb.min.x, aabb.min.y, aabb.min.z},
      .max = {aabb.max.x, aabb.max.y, aabb.max.z},
   };
}

static inline gamma_mat4
mat3x4_to_gamma(mat3x4 m)
{
   gamma_mat4 result;
   for (uint32_t i = 0; i < 3; i++) {
      for (uint32_t j = 0; j < 4; j++) {
         result.elements[i + j * 4] = m.values[i][j];
      }
   }
   return result;
}

static const char *node_type_names[4] = {
   "triangle",
   "box",
   "instance",
   "aabb",
};

struct gamma_acceleration_structure_lavapipe : public gamma_acceleration_structure {
   gamma_acceleration_structure_lavapipe(gamma_file_view *view): gamma_acceleration_structure(view)
   {
   }

   struct {
      uint32_t selected_node_id = LVP_BVH_INVALID_NODE;
      bool scroll_to_selected_node = false;
      std::unordered_set<uint32_t> open_path;
   } lavapipe_ui;

   const uint8_t *bvh;

   uint32_t first_vertex;
   uint32_t wireframe_first_vertex;

   virtual char *write_build_info(char *dst) override;
};

struct gamma_file_view_lavapipe : public gamma_file_view {
   virtual std::unique_ptr<gamma_acceleration_structure> create_acceleration_structure() override;

   virtual void load(FILE *file, const gamma_header *header) override;

   virtual void load_driver_specific(FILE *file, const gamma_chunk_header *chunk_header,
                                     const gamma_header *header) override;

   virtual void dock_driver_specific(uint32_t left_top, uint32_t left_bottom, uint32_t center, uint32_t right_top,
                                     uint32_t right_bottom) override;

   virtual float handle_mouse_click(gamma_acceleration_structure *acceleration_structure, gamma_ray ray,
                                    bool select) override;

   virtual void run() override;

   void bvh_traverse(gamma_acceleration_structure_lavapipe *acceleration_structure, gamma_ray ray, uint32_t id,
                     float *tmax, const std::unordered_set<uint32_t> &path, bool select);

   void get_vertices(gamma_acceleration_structure_lavapipe *acceleration_structure, uint32_t id, gamma_vertex *vertices,
                     gamma_vertex *wireframe_vertices);

   void get_instances(gamma_acceleration_structure_lavapipe *tlas, uint32_t id);

   void render_selection(gamma_acceleration_structure_lavapipe *acceleration_structure);

   void draw(gamma_acceleration_structure_lavapipe *acceleration_structure, uint32_t id);

   void draw_node_info(const gamma_acceleration_structure_lavapipe *acceleration_structure, uint32_t id);
};

static gamma_acceleration_structure_lavapipe *
lvp_bvh_instance_node_get_blas(gamma_file_view *view, const lvp_bvh_instance_node *node)
{
   return (gamma_acceleration_structure_lavapipe *)view->addr_to_acceleration_structure(node->bvh_ptr);
}

std::unique_ptr<gamma_acceleration_structure>
gamma_file_view_lavapipe::create_acceleration_structure()
{
   return std::make_unique<gamma_acceleration_structure_lavapipe>(this);
}

char *
gamma_acceleration_structure_lavapipe::write_build_info(char *dst)
{
   return nullptr;
}

void
gamma_file_view_lavapipe::bvh_traverse(gamma_acceleration_structure_lavapipe *acceleration_structure, gamma_ray ray,
                                       uint32_t id, float *tmax, const std::unordered_set<uint32_t> &path, bool select)
{
   uint32_t offset = id & (~0x3);

   std::unordered_set<uint32_t> path_copy = path;
   if (select)
      path_copy.insert(id);

   const lvp_bvh_box_node *node = (const lvp_bvh_box_node *)(acceleration_structure->bvh + offset);
   for (uint32_t i = 0; i < 2; i++) {
      if (node->children[i] == LVP_BVH_INVALID_NODE)
         continue;

      uint32_t child_offset = node->children[i] & (~0x3);
      uint32_t child_type = node->children[i] & 0x3;
      gamma_aabb aabb = vk_aabb_to_gamma(node->bounds[i]);
      float t = gamma_aabb::intersect_ray(aabb, ray);
      if (t >= *tmax)
         continue;

      if (child_type == lvp_bvh_node_internal) {
         bvh_traverse(acceleration_structure, ray, node->children[i], tmax, path_copy, select);
      } else if (child_type == lvp_bvh_node_triangle) {
         const lvp_bvh_triangle_node *triangle_node =
            (const lvp_bvh_triangle_node *)(acceleration_structure->bvh + child_offset);

         gamma_triangle triangle;
         for (uint32_t j = 0; j < 3; j++) {
            triangle.vertices[j] = {triangle_node->coords[j][0], triangle_node->coords[j][1],
                                    triangle_node->coords[j][2]};
         }

         t = gamma_triangle::intersect_ray(triangle, ray);

         if (t < *tmax) {
            *tmax = t;
            if (select) {
               acceleration_structure->lavapipe_ui.selected_node_id = node->children[i];
               acceleration_structure->lavapipe_ui.open_path = path_copy;
               acceleration_structure->lavapipe_ui.scroll_to_selected_node = true;
            }
         }
      } else if (child_type == lvp_bvh_node_aabb) {
         if (t < *tmax) {
            *tmax = t;
            if (select) {
               acceleration_structure->lavapipe_ui.selected_node_id = node->children[i];
               acceleration_structure->lavapipe_ui.open_path = path_copy;
               acceleration_structure->lavapipe_ui.scroll_to_selected_node = true;
            }
         }
      } else {
         const lvp_bvh_instance_node *instance =
            (const lvp_bvh_instance_node *)(acceleration_structure->bvh + child_offset);
         gamma_ray object_ray = gamma_ray::transform(ray, mat3x4_to_gamma(instance->wto_matrix));
         gamma_acceleration_structure_lavapipe *blas = lvp_bvh_instance_node_get_blas(this, instance);
         float blas_tmax = INFINITY;
         std::unordered_set<uint32_t> blas_path;
         bvh_traverse(blas, object_ray, LVP_BVH_ROOT_NODE, &blas_tmax, blas_path, false);
         if (blas_tmax < INFINITY) {
            if (select) {
               acceleration_structure->lavapipe_ui.selected_node_id = node->children[i];
               acceleration_structure->lavapipe_ui.open_path = path_copy;
               acceleration_structure->lavapipe_ui.scroll_to_selected_node = true;
            }
            *tmax = blas_tmax;
         }
      }
   }
}

void
gamma_file_view_lavapipe::get_vertices(gamma_acceleration_structure_lavapipe *acceleration_structure, uint32_t id,
                                       gamma_vertex *vertices, gamma_vertex *wireframe_vertices)
{
   uint32_t offset = id & (~0x3);
   const lvp_bvh_box_node *box_node = (const lvp_bvh_box_node *)(acceleration_structure->bvh + offset);
   for (uint32_t i = 0; i < 2; i++) {
      if (box_node->children[i] == LVP_BVH_INVALID_NODE)
         continue;

      uint32_t child_offset = box_node->children[i] & (~0x3);
      uint32_t child_type = box_node->children[i] & 0x3;
      if (child_type == lvp_bvh_node_internal) {
         get_vertices(acceleration_structure, box_node->children[i], vertices, wireframe_vertices);
      } else if (child_type == lvp_bvh_node_triangle) {
         const lvp_bvh_triangle_node *node =
            (const lvp_bvh_triangle_node *)(acceleration_structure->bvh + child_offset);

         uint32_t geometry_index = node->geometry_id_and_flags & 0xffffff;

         uint32_t dst_index =
            acceleration_structure->primitive_counts_exclusive_sum[node->geometry_id_and_flags & 0xfffffff] +
            node->primitive_id;
         for (uint32_t j = 0; j < 3; j++) {
            vertices[dst_index * 3 + j].position = {node->coords[j][0], node->coords[j][1], node->coords[j][2]};
            vertices[dst_index * 3 + j].geometry_index = geometry_index;
            vertices[dst_index * 3 + j].primitive_index = node->primitive_id;
         }
      } else if (child_type == lvp_bvh_node_aabb) {
         const lvp_bvh_aabb_node *node = (const lvp_bvh_aabb_node *)(acceleration_structure->bvh + child_offset);
         uint32_t dst_index =
            acceleration_structure->primitive_counts_exclusive_sum[node->geometry_id_and_flags & 0xfffffff] +
            node->primitive_id;
         gamma_aabb aabb = vk_aabb_to_gamma(box_node->bounds[i]);
         gamma_generate_cube_vertices(wireframe_vertices + dst_index * GAMMA_CUBE_VERTEX_COUNT, aabb);
         gamma_generate_filled_cube_vertices(vertices + dst_index * GAMMA_FILLED_CUBE_VERTEX_COUNT, aabb,
                                             node->geometry_id_and_flags & 0xffffff, node->primitive_id);
      }
   }
}

void
gamma_file_view_lavapipe::get_instances(gamma_acceleration_structure_lavapipe *tlas, uint32_t id)
{
   uint32_t offset = id & (~0x3);
   uint32_t type = id & 0x3;

   if (type == lvp_bvh_node_internal) {
      const lvp_bvh_box_node *node = (const lvp_bvh_box_node *)(tlas->bvh + offset);
      for (uint32_t i = 0; i < 2; i++)
         if (node->children[i] != LVP_BVH_INVALID_NODE)
            get_instances(tlas, node->children[i]);
   } else if (type == lvp_bvh_node_instance) {
      const lvp_bvh_instance_node *node = (const lvp_bvh_instance_node *)(tlas->bvh + offset);
      gamma_acceleration_structure_lavapipe *blas = lvp_bvh_instance_node_get_blas(this, node);

      uint32_t primitive_vertex_count =
         blas->header.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR ? 3 : GAMMA_FILLED_CUBE_VERTEX_COUNT;

      gamma_render_task solid_task;
      solid_task.vertex_buffer = blas->ui.vertex_buffer.get();
      solid_task.first_vertex = blas->first_vertex;
      solid_task.vertex_count = blas->primitive_count * primitive_vertex_count;
      solid_task.params.transform = mat3x4_to_gamma(node->otw_matrix);
      solid_task.params.color = gamma_index_to_color(node->instance_id);
      solid_task.flags = GAMMA_RENDERER_COLOR_PUSH_CONSTANT;
      tlas->ui.instance_render_list->add(solid_task);
   }
}

void
gamma_file_view_lavapipe::draw(gamma_acceleration_structure_lavapipe *acceleration_structure, uint32_t id)
{
   uint32_t offset = id & (~0x3);
   uint32_t type = id & 0x3;

   bool selected = acceleration_structure->lavapipe_ui.selected_node_id == id;

   ImGuiTreeNodeFlags node_flags =
      ImGuiTreeNodeFlags_SpanAllColumns | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
   if (type != lvp_bvh_node_internal)
      node_flags |= ImGuiTreeNodeFlags_Leaf;
   if (selected)
      node_flags |= ImGuiTreeNodeFlags_Selected;

   ImGui::TableNextRow();
   ImGui::TableNextColumn();

   if (acceleration_structure->lavapipe_ui.open_path.find(id) != acceleration_structure->lavapipe_ui.open_path.end())
      ImGui::SetNextItemOpen(true);

   char tree_node_id[32];
   sprintf(tree_node_id, "%x %x", type, offset);

   bool open = ImGui::TreeNodeEx(tree_node_id, node_flags, "%s", node_type_names[type]);

   if (ImGui::IsItemClicked())
      acceleration_structure->lavapipe_ui.selected_node_id = id;

   ImGui::TableNextColumnText("0x%x", offset);

   if (open) {
      if (type == lvp_bvh_node_internal) {
         const lvp_bvh_box_node *box_node = (const lvp_bvh_box_node *)(acceleration_structure->bvh + offset);
         for (uint32_t i = 0; i < 2; i++) {
            if (box_node->children[i] != LVP_BVH_INVALID_NODE)
               draw(acceleration_structure, box_node->children[i]);
         }
      }
      ImGui::TreePop();
   }

   if (acceleration_structure->lavapipe_ui.scroll_to_selected_node && selected) {
      ImGui::SetScrollHereY();
      acceleration_structure->lavapipe_ui.scroll_to_selected_node = false;
   }
}

void
gamma_file_view_lavapipe::draw_node_info(const gamma_acceleration_structure_lavapipe *acceleration_structure,
                                         uint32_t id)
{

   uint32_t offset = acceleration_structure->lavapipe_ui.selected_node_id & (~0x3);
   uint32_t type = acceleration_structure->lavapipe_ui.selected_node_id & 0x3;

   if (type == lvp_bvh_node_internal) {
      const lvp_bvh_box_node *node = (const lvp_bvh_box_node *)(acceleration_structure->bvh + offset);

      char tmp[64];
      sprintf(tmp, "box node (0x%x)", offset);

      ImGui::SeparatorText(tmp);

      for (uint32_t i = 0; i < 2; i++) {
         sprintf(tmp, "child[%u]", i);
         ImGui::SeparatorText(tmp);

         sprintf(tmp, "child[%u] properties", i);

         if (ImGui::BeginTable(tmp, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
            ImGui::TableNextColumnText("id");
            ImGui::TableNextColumnText("0x%x", node->children[i]);

            ImGui::TableNextColumnText("aabb");
            ImGui::TableNextColumnText("(%f, %f, %f)   (%f, %f, %f)", node->bounds[i].min.x, node->bounds[i].min.y,
                                       node->bounds[i].min.z, node->bounds[i].max.x, node->bounds[i].max.y,
                                       node->bounds[i].max.z);

            ImGui::EndTable();
         }
      }
   } else if (type == lvp_bvh_node_instance) {
      const lvp_bvh_instance_node *node = (const lvp_bvh_instance_node *)(acceleration_structure->bvh + offset);

      char tmp[64];
      sprintf(tmp, "instance node (0x%x)", offset);

      ImGui::SeparatorText(tmp);

      if (ImGui::BeginTable("instance node properties", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
         ImGui::TableNextColumnText("bvh_ptr");
         ImGui::TableNextColumn();
         sprintf(tmp, "0x%" PRIx64, node->bvh_ptr);
         if (ImGui::TextLink(tmp)) {
            gamma_acceleration_structure_lavapipe *blas = lvp_bvh_instance_node_get_blas(this, node);
            if (blas->ui.opened)
               blas->ui.request_focus = true;
            blas->ui.opened = true;
         }

         for (uint32_t i = 0; i < 3; i++) {
            ImGui::TableNextColumnText("wto_matrix.row[%u]", i);
            ImGui::TableNextColumnText("(%f, %f, %f, %f)", node->wto_matrix.values[i][0], node->wto_matrix.values[i][1],
                                       node->wto_matrix.values[i][2], node->wto_matrix.values[i][3]);
         }

         for (uint32_t i = 0; i < 3; i++) {
            ImGui::TableNextColumnText("otw_matrix.row[%u]", i);
            ImGui::TableNextColumnText("(%f, %f, %f, %f)", node->otw_matrix.values[i][0], node->otw_matrix.values[i][1],
                                       node->otw_matrix.values[i][2], node->otw_matrix.values[i][3]);
         }

         ImGui::TableNextColumnText("user_data");
         ImGui::TableNextColumnText("0x%x", node->custom_instance_and_mask & 0xFFFFFF);

         ImGui::TableNextColumnText("mask");
         ImGui::TableNextColumnText("0x%x", node->custom_instance_and_mask >> 24);

         ImGui::TableNextColumnText("sbt_offset");
         ImGui::TableNextColumnText("0x%x", node->sbt_offset_and_flags & 0xFFFFFF);

         ImGui::TableNextColumnText("flags");
         ImGui::TableNextColumnText(
            "%s%s%s%s", (node->sbt_offset_and_flags & LVP_INSTANCE_FORCE_OPAQUE) ? "force_opaque " : "",
            (node->sbt_offset_and_flags & LVP_INSTANCE_NO_FORCE_NOT_OPAQUE) ? "no_force_not_opaque " : "",
            (node->sbt_offset_and_flags & LVP_INSTANCE_TRIANGLE_FACING_CULL_DISABLE) ? "triangle_facing_cull_disable "
                                                                                     : "",
            (node->sbt_offset_and_flags & LVP_INSTANCE_TRIANGLE_FLIP_FACING) ? "triangle_flip_facing " : "");

         ImGui::TableNextColumnText("instance_id");
         ImGui::TableNextColumnText("%u", node->instance_id);

         ImGui::EndTable();
      }
   } else if (type == lvp_bvh_node_triangle) {
      const lvp_bvh_triangle_node *node = (const lvp_bvh_triangle_node *)(acceleration_structure->bvh + offset);

      char tmp[64];
      sprintf(tmp, "triangle node (0x%x)", offset);

      ImGui::SeparatorText(tmp);

      if (ImGui::BeginTable("triangle node properties", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
         for (uint32_t i = 0; i < 3; i++) {
            ImGui::TableNextColumnText("v%u", i);
            ImGui::TableNextColumnText("(%f, %f, %f)", node->coords[i][0], node->coords[i][1], node->coords[i][2]);
         }

         ImGui::TableNextColumnText("triangle_id");
         ImGui::TableNextColumnText("%u", node->primitive_id);

         ImGui::TableNextColumnText("geometry_id");
         ImGui::TableNextColumnText("%u", node->geometry_id_and_flags & 0xfffffff);

         ImGui::TableNextColumnText("flags");
         ImGui::TableNextColumnText("%s", (node->geometry_id_and_flags & LVP_GEOMETRY_OPAQUE) ? "opaque " : "");

         ImGui::EndTable();
      }
   } else {
      const lvp_bvh_aabb_node *node = (const lvp_bvh_aabb_node *)(acceleration_structure->bvh + offset);

      char tmp[64];
      sprintf(tmp, "aabb node (0x%x)", offset);

      ImGui::SeparatorText(tmp);

      if (ImGui::BeginTable("aabb node properties", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
         ImGui::TableNextColumnText("primitive_id");
         ImGui::TableNextColumnText("%u", node->primitive_id);

         ImGui::TableNextColumnText("geometry_id");
         ImGui::TableNextColumnText("%u", node->geometry_id_and_flags & 0xfffffff);

         ImGui::TableNextColumnText("flags");
         ImGui::TableNextColumnText("%s", (node->geometry_id_and_flags & LVP_GEOMETRY_OPAQUE) ? "opaque " : "");

         ImGui::EndTable();
      }
   }
}

void
gamma_file_view_lavapipe::render_selection(gamma_acceleration_structure_lavapipe *acceleration_structure)
{
   gamma_render_task selection_task;
   selection_task.type = gamma_render_task_type_thick_wireframe;
   selection_task.vertex_buffer = acceleration_structure->ui.vertex_buffer.get();
   selection_task.vertex_count = 3;
   selection_task.params.color = app->selection_color;
   selection_task.flags = GAMMA_RENDERER_COLOR_PUSH_CONSTANT;
   selection_task.wait_for_prev = true;

   if (acceleration_structure->wireframe_first_vertex != acceleration_structure->first_vertex) {
      selection_task.type = gamma_render_task_type_thick_lines;
      selection_task.vertex_count = GAMMA_CUBE_VERTEX_COUNT;
   }

   uint32_t offset = acceleration_structure->lavapipe_ui.selected_node_id & (~0x3);
   uint32_t type = acceleration_structure->lavapipe_ui.selected_node_id & 0x3;

   if (type == lvp_bvh_node_internal) {
      const lvp_bvh_box_node *node = (const lvp_bvh_box_node *)(acceleration_structure->bvh + offset);
      for (uint32_t i = 0; i < 2; i++) {
         if (node->children[i] != LVP_BVH_INVALID_NODE) {
            render_aabb(selection_task, vk_aabb_to_gamma(node->bounds[i]));
            selection_task.wait_for_prev = false;
         }
      }
   } else if (type == lvp_bvh_node_triangle) {
      const lvp_bvh_triangle_node *node = (const lvp_bvh_triangle_node *)(acceleration_structure->bvh + offset);
      uint32_t index = acceleration_structure->primitive_counts_exclusive_sum[node->geometry_id_and_flags & 0xfffffff] +
                       node->primitive_id;
      selection_task.first_vertex = acceleration_structure->wireframe_first_vertex + index * 3;
      render(selection_task);
      selection_task.wait_for_prev = false;
   } else if (type == lvp_bvh_node_aabb) {
      const lvp_bvh_aabb_node *node = (const lvp_bvh_aabb_node *)(acceleration_structure->bvh + offset);
      uint32_t index = acceleration_structure->primitive_counts_exclusive_sum[node->geometry_id_and_flags & 0xfffffff] +
                       node->primitive_id;
      selection_task.first_vertex = acceleration_structure->wireframe_first_vertex + index * GAMMA_CUBE_VERTEX_COUNT;
      render(selection_task);
      selection_task.wait_for_prev = false;
   } else {
      const lvp_bvh_instance_node *node = (const lvp_bvh_instance_node *)(acceleration_structure->bvh + offset);
      selection_task.params.transform = mat3x4_to_gamma(node->otw_matrix);
      render_aabb(selection_task, lvp_bvh_instance_node_get_blas(this, node)->aabb);
   }
}

float
gamma_file_view_lavapipe::handle_mouse_click(gamma_acceleration_structure *_acceleration_structure, gamma_ray ray,
                                             bool select)
{
   gamma_acceleration_structure_lavapipe *acceleration_structure =
      (gamma_acceleration_structure_lavapipe *)_acceleration_structure;

   float tmax = INFINITY;

   if (select)
      acceleration_structure->lavapipe_ui.selected_node_id = LVP_BVH_INVALID_NODE;

   std::unordered_set<uint32_t> path;
   bvh_traverse(acceleration_structure, ray, LVP_BVH_ROOT_NODE, &tmax, path, select);

   return tmax;
}

void
gamma_file_view_lavapipe::load(FILE *file, const gamma_header *header)
{
   gamma_file_view::load(file, header);

   uint32_t vertex_count = 0;
   for (uint32_t i = 0; i < acceleration_structures.size(); i++) {
      gamma_acceleration_structure_lavapipe *acceleration_structure =
         (gamma_acceleration_structure_lavapipe *)acceleration_structures[i].get();

      uint32_t primitive_vertex_count = acceleration_structure->header.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR
                                           ? 3
                                           : GAMMA_FILLED_CUBE_VERTEX_COUNT;

      if (acceleration_structure->header.geometry_type != VK_GEOMETRY_TYPE_INSTANCES_KHR) {
         acceleration_structure->first_vertex = vertex_count;
         acceleration_structure->wireframe_first_vertex = vertex_count;
         vertex_count += primitive_vertex_count * acceleration_structure->primitive_count;

         if (acceleration_structure->header.geometry_type == VK_GEOMETRY_TYPE_AABBS_KHR) {
            acceleration_structure->wireframe_first_vertex = vertex_count;
            vertex_count += GAMMA_CUBE_VERTEX_COUNT * acceleration_structure->primitive_count;
         }
      }
   }

   gamma_vertex *vertices = nullptr;
   std::shared_ptr<gamma_backed_buffer> vertex_buffer = nullptr;
   if (vertex_count) {
      vertex_buffer =
         gamma_create_backed_buffer(app, vertex_count * sizeof(gamma_vertex), gamma_memory_type_device_local,
                                    VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, false);
      vertices = (gamma_vertex *)app->upload_memory(vertex_buffer);
   }

   for (uint32_t i = 0; i < acceleration_structures.size(); i++) {
      gamma_acceleration_structure_lavapipe *acceleration_structure =
         (gamma_acceleration_structure_lavapipe *)acceleration_structures[i].get();

      acceleration_structure->bvh = (const uint8_t *)acceleration_structure->data;
      acceleration_structure->aabb =
         vk_aabb_to_gamma(((const struct lvp_bvh_header *)acceleration_structure->data)->bounds);

      acceleration_structure->init_camera();

      if (acceleration_structure->header.geometry_type != VK_GEOMETRY_TYPE_INSTANCES_KHR &&
          acceleration_structure->primitive_count) {
         acceleration_structure->ui.vertex_buffer = vertex_buffer;

         get_vertices(acceleration_structure, LVP_BVH_ROOT_NODE, vertices + acceleration_structure->first_vertex,
                      vertices + acceleration_structure->wireframe_first_vertex);
      }
   }

   app->flush_upload_memory();

   bool is_first_tlas = true;
   for (uint32_t i = 0; i < acceleration_structures.size(); i++) {
      gamma_acceleration_structure_lavapipe *acceleration_structure =
         (gamma_acceleration_structure_lavapipe *)acceleration_structures[i].get();

      if (acceleration_structure->header.geometry_type != VK_GEOMETRY_TYPE_INSTANCES_KHR)
         continue;

      if (is_first_tlas) {
         acceleration_structure->ui.opened = true;
         acceleration_structure->ui.request_focus = true;
         is_first_tlas = false;
      }

      acceleration_structure->ui.instance_render_list = std::make_shared<gamma_render_list>(app);

      get_instances(acceleration_structure, LVP_BVH_ROOT_NODE);

      acceleration_structure->ui.instance_render_list->build();
   }

   app->finish_upload_memory();
}

void
gamma_file_view_lavapipe::load_driver_specific(FILE *file, const gamma_chunk_header *chunk_header,
                                               const gamma_header *header)
{
}

void
gamma_file_view_lavapipe::dock_driver_specific(uint32_t left_top, uint32_t left_bottom, uint32_t center,
                                               uint32_t right_top, uint32_t right_bottom)
{
}

void
gamma_file_view_lavapipe::run()
{
   begin();

   for (auto &_acceleration_structure : acceleration_structures) {
      gamma_acceleration_structure_lavapipe *acceleration_structure =
         (gamma_acceleration_structure_lavapipe *)_acceleration_structure.get();

      if (begin_viewport(acceleration_structure)) {
         uint32_t primitive_vertex_count =
            acceleration_structure->header.geometry_type == VK_GEOMETRY_TYPE_TRIANGLES_KHR
               ? 3
               : GAMMA_FILLED_CUBE_VERTEX_COUNT;

         if (acceleration_structure->ui.vertex_buffer) {
            gamma_render_task solid_task;
            solid_task.vertex_buffer = acceleration_structure->ui.vertex_buffer.get();
            solid_task.first_vertex = acceleration_structure->first_vertex;
            solid_task.vertex_count = acceleration_structure->primitive_count * primitive_vertex_count;
            solid_task.flags =
               gamma_visualization_color_to_renderer_color(acceleration_structure->ui.visualization_color);
            render(solid_task);

            if (acceleration_structure->wireframe_first_vertex != acceleration_structure->first_vertex) {
               gamma_render_task wireframe_task;
               wireframe_task.type = gamma_render_task_type_lines;
               wireframe_task.vertex_buffer = acceleration_structure->ui.vertex_buffer.get();
               wireframe_task.first_vertex = acceleration_structure->wireframe_first_vertex;
               wireframe_task.vertex_count = acceleration_structure->primitive_count * GAMMA_CUBE_VERTEX_COUNT;
               wireframe_task.flags = GAMMA_RENDERER_COLOR_PUSH_CONSTANT;
               wireframe_task.wait_for_prev = true;
               render(wireframe_task);
            } else {
               gamma_render_task wireframe_task = solid_task;
               wireframe_task.type = gamma_render_task_type_wireframe;
               wireframe_task.flags = GAMMA_RENDERER_COLOR_PUSH_CONSTANT;
               wireframe_task.wait_for_prev = true;
               render(wireframe_task);
            }
         } else {
            gamma_render_task tlas_task;
            tlas_task.type = gamma_render_task_type_render_list;
            tlas_task.render_list = acceleration_structure->ui.instance_render_list.get();
            tlas_task.flags =
               gamma_visualization_color_to_renderer_color(acceleration_structure->ui.visualization_color);
            tlas_task.override_flags = true;
            render(tlas_task);
         }

         gamma_render_task scene_aabb_task;
         scene_aabb_task.flags = GAMMA_RENDERER_COLOR_PUSH_CONSTANT;
         render_aabb(scene_aabb_task, acceleration_structure->aabb);

         if (acceleration_structure->lavapipe_ui.selected_node_id != LVP_BVH_INVALID_NODE)
            render_selection(acceleration_structure);

         render_viewport();
      }
      end_viewport();
   }

   gamma_acceleration_structure_lavapipe *acceleration_structure =
      (gamma_acceleration_structure_lavapipe *)ui.focused_acceleration_structure;

   begin_bvh_tree();
   if (acceleration_structure) {

      if (ImGui::BeginTable("BVH", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_RowBg)) {
         ImGui::TableSetupColumn("node type");
         ImGui::TableSetupColumn("offset");
         ImGui::TableHeadersRow();

         draw(acceleration_structure, LVP_BVH_ROOT_NODE);

         ImGui::EndTable();
      }

      acceleration_structure->lavapipe_ui.open_path.clear();
   }
   end_bvh_tree();

   begin_node_info();

   if (acceleration_structure && acceleration_structure->lavapipe_ui.selected_node_id != LVP_BVH_INVALID_NODE) {
      draw_node_info(acceleration_structure, acceleration_structure->lavapipe_ui.selected_node_id);
   }

   end_node_info();

   end();
}

std::unique_ptr<gamma_file_view>
gamma_create_file_view_lavapipe()
{
   return std::make_unique<gamma_file_view_lavapipe>();
}
