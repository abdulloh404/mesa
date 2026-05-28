#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "util/hash_table.h"
#include "anv_private.h"

#ifndef ANV_BVH_VALIDATE_PRIVATE_H
#define ANV_BVH_VALIDATE_PRIVATE_H

struct anv_bvh_validation_context {
   struct list_head *bvh_dumps;
   bool enable_64b_rt;
   void *allocator;
};

struct anv_bvh_validation_link_instances_context {
   struct hash_table *instance_node_to_blas;
   struct list_head *bvhes;
};

struct anv_bvh_resolved_ptr {
   struct anv_bvh_dump *dump;
   void *ptr;
   uint64_t size;
};

VkDeviceAddress
anv_bvh_decode_start_node_ptr(const struct anv_bvh_validation_context *ctx,
                              VkDeviceAddress ptr);

struct anv_bvh_resolved_ptr
anv_bvh_try_resolve_ptr(const struct anv_bvh_validation_context *ctx,
                        VkDeviceAddress device_addr);

enum anv_bvh_cputree_base_type { ANV_BVH_CPUTREE_TLAS, ANV_BVH_CPUTREE_BLAS };

/* https://stackoverflow.com/questions/9907160/how-to-convert-enum-names-to-string-in-c
 */
#define FOREACH_ANV_BVH_CPUTREE_EC(CB)                                         \
   /* bad pointers to headers */                                               \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_INVALID)                            \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_ENOUGH_SPACE)                   \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_HEADER_NOT_AT_START)                       \
                                                                               \
   /* header issues */                                                         \
   CB(ANV_BVH_CPUTREE_EC_HEADER_SELF_PTR_INVALID)                              \
   CB(ANV_BVH_CPUTREE_EC_HEADER_OVERLAPS_ROOT_NODE)                            \
   CB(ANV_BVH_CPUTREE_EC_HEADER_SIZE_TOO_SMALL)                                \
   CB(ANV_BVH_CPUTREE_EC_HEADER_SIZE_LARGER_THAN_DUMP)                         \
   CB(ANV_BVH_CPUTREE_EC_HEADER_COMPACTED_SIZE_LARGER_THAN_REGULAR_SIZE)       \
   CB(ANV_BVH_CPUTREE_EC_HEADER_SERIALIZATION_SIZE_SMALLER_THAN_REGULAR_SIZE)  \
   CB(ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_TOO_LARGE)                \
   CB(ANV_BVH_CPUTREE_EC_HEADER_INSTANCE_LEAF_OFFSET_NOT_ALIGNED)              \
   CB(ANV_BVH_CPUTREE_EC_HEADER_ROOT_NODE_NOT_IMMEDIATELY_AFTER_HEADER)        \
   CB(ANV_BVH_CPUTREE_EC_HEADER_TLAS_HAS_WRONG_GEO_TYPE)                       \
   CB(ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_WRONG_GEO_TYPE)                       \
   CB(ANV_BVH_CPUTREE_EC_HEADER_TLAS_HAS_NO_INSTANCE_LEAF_OFFSET)              \
   CB(ANV_BVH_CPUTREE_EC_HEADER_BLAS_HAS_NONZERO_INSTANCE_COUNT)               \
   CB(ANV_BVH_CPUTREE_EC_HEADER_64B_RT_MISMATCH)                               \
                                                                               \
   /* bad pointers to nodes */                                                 \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_INVALID)                              \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_NOT_ENOUGH_SPACE)                     \
   CB(ANV_BVH_CPUTREE_EC_POINTER_TO_NODE_NOT_ALIGNED)                          \
                                                                               \
   /* node issues */                                                           \
   CB(ANV_BVH_CPUTREE_EC_NODE_TYPE_INVALID)                                    \
   CB(ANV_BVH_CPUTREE_EC_NODE_RECURSION_LIMIT_REACHED)                         \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_LEAF_IN_BLAS)                                \
   CB(ANV_BVH_CPUTREE_EC_NON_INSTANCE_LEAF_IN_TLAS)                            \
                                                                               \
   /* aabb issues */                                                           \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_NODE_BOUNDS)            \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_NODE_BOUNDS)            \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_BLAS_ROOT_BOUNDS)            \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_EXTENDS_BEYOND_TLAS_ROOT_BOUNDS)            \
   CB(ANV_BVH_CPUTREE_EC_NODE_AABB_WRONG_MIN_MAX_ORDERING)                     \
   CB(ANV_BVH_CPUTREE_EC_HEADER_AABB_WRONG_MIN_MAX_ORDERING)                   \
                                                                               \
   /* instance table issues */                                                 \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_INVALID)                       \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_SIZE_MISMATCH)                         \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_DEVICE_ADDR_MISMATCH)          \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_TABLE_POINTER_IN_WRONG_BVH)                  \
                                                                               \
   /* quad leaf issues */                                                      \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_INFINITY_VERTEX)                            \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_NAN_VERTEX)                                 \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_DEGENERATE_SECOND_TRIANGLE)                 \
   CB(ANV_BVH_CPUTREE_EC_QUAD_LEAF_OUT_OF_RANGE_PRIMITIVE)                     \
                                                                               \
   /* instance leaf issues*/                                                   \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_WORLD2OBJ_NOT_INVERSE_OF_OBJ2WORLD)          \
   CB(ANV_BVH_CPUTREE_EC_INSTANCE_WRONG_START_NODE_POINTER)                    \
                                                                               \
   /* other */                                                                 \
   CB(ANV_BVH_CPUTREE_EC_NONZERO_RESERVED_SECTION)

#define ANV_BVH_CPUTREE_RECURSION_DEPTH_LIMIT 64

#define GENERATE_ANV_BVH_CPUTREE_ENUM(E)   E,
#define GENERATE_ANV_BVH_CPUTREE_STRING(S) #S,

enum anv_bvh_cputree_error_code {
   FOREACH_ANV_BVH_CPUTREE_EC(GENERATE_ANV_BVH_CPUTREE_ENUM)
};

extern const char *ANV_BVH_CPUTREE_EC_STRMAP[];

struct anv_bvh_cputree_error_reason {
   struct anv_bvh_cputree_error_reason *next;
   const char *info;
   enum anv_bvh_cputree_error_code error_code;
};

struct anv_bvh_cputree_base {
   enum anv_bvh_cputree_base_type type;
   struct anv_accel_struct_header *header;
   struct anv_bvh_cputree_node *root_node;
   VkDeviceAddress daddr;
   struct anv_bvh_cputree_error_reason *error;
   struct anv_bvh_dump *dump;
   struct list_head link;
};

enum anv_bvh_cputree_node_type {
   ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL,
   ANV_BVH_CPUTREE_NODE_TYPE_LEAF,
   ANV_BVH_CPUTREE_NODE_TYPE_ERROR
};

struct anv_bvh_cputree_node_internal {
   struct anv_internal_node *internal_data;
   struct anv_bvh_cputree_node *children[6];
};

struct anv_bvh_cputree_node_leaf {
   uint32_t leaf_type;
   uint32_t leaf_count;
   union {
      struct anv_quad_leaf_node *quad_data;
      struct anv_procedural_leaf *procedural_data;
      struct anv_instance_leaf *instance_data;
      void *leaf_data;
   };
};

struct anv_bvh_cputree_node {
   enum anv_bvh_cputree_node_type type;
   union {
      struct anv_bvh_cputree_node_internal internal;
      struct anv_bvh_cputree_node_leaf leaf;
   };
   VkDeviceAddress daddr;
   struct anv_bvh_cputree_error_reason *error;
};

struct anv_bvh_cputree_base *
anv_bvh_cputree_create(struct anv_bvh_validation_context *ctx,
                       struct anv_bvh_dump *dump,
                       enum anv_bvh_cputree_base_type type);

void
anv_bvh_cputree_error_attach_reasonf(
   const struct anv_bvh_validation_context *ctx,
   struct anv_bvh_cputree_error_reason **reason,
   enum anv_bvh_cputree_error_code error_code, const char *fmt, ...);

typedef void (*anv_bvh_cputree_error_callback)(
   struct anv_bvh_cputree_error_reason *error,
   struct anv_bvh_cputree_base *base, struct anv_bvh_cputree_node *node,
   void *context);

void
anv_bvh_cputree_for_each_error(anv_bvh_cputree_error_callback callback,
                               struct anv_bvh_cputree_base *base,
                               void *context);
bool
anv_bvh_cputree_print_all_errors(struct anv_bvh_cputree_base *base);

size_t
anv_bvh_get_node_size(uint32_t node_type);
bool
anv_bvh_node_type_valid(uint32_t node_type);

#define BITS(hi, lo, x) (((x) >> (lo)) & ((1 << ((hi) - (lo))) - 1))

void
anv_bvh_validate_get_base_list(struct anv_bvh_validation_context *ctx,
                               struct list_head *bvhes);

void
anv_bvh_validate_get_base_list_and_validate(struct list_head *list,
                                            bool enable_64b_rt,
                                            struct list_head *bvhes,
                                            void *allocator);

void
anv_bvh_validate_pass_link_instances(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_node_types(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_aabbs(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_header(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_instance_table(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_quad_leaf(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_instance_leaf(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

void
anv_bvh_validate_pass_reserved_fields(
   struct anv_bvh_validation_context *ctx,
   struct anv_bvh_validation_link_instances_context *lctx);

struct error_code_list_item {
   enum anv_bvh_cputree_error_code error_code;
   bool accounted_for;
   struct list_head link;
   struct anv_bvh_cputree_error_reason *error;
};

struct collect_error_codes_callback_context {
   struct list_head *ec_list;
   void *allocator;
};

void
collect_error_codes_callback(struct anv_bvh_cputree_error_reason *error,
                             struct anv_bvh_cputree_base *base,
                             struct anv_bvh_cputree_node *node, void *context);

void
collect_error_codes(struct list_head *bvhes, struct list_head *ec_list,
                    void *allocator);

bool
validate_bvhes_and_expect_error_codes(struct list_head *dumps,
                                      bool enable_64b_rt, size_t argc, ...);

bool
quad_node_has_second_tri(struct anv_quad_leaf_node *node);

uint32_t
quad_node_point_count(struct anv_quad_leaf_node *node);

#endif