#include <stdarg.h>
#include "anv_bvh_validate_private.h"

const char *ANV_BVH_CPUTREE_EC_STRMAP[] = {
   FOREACH_ANV_BVH_CPUTREE_EC(GENERATE_ANV_BVH_CPUTREE_STRING)};

volatile enum anv_bvh_cputree_error_code __debug_ec;

static struct anv_bvh_cputree_error_reason *
anv_bvh_cputree_error_reasonvf(const struct anv_bvh_validation_context *ctx,
                               enum anv_bvh_cputree_error_code error_code,
                               const char *fmt, va_list args)
{
   const char *msg = ralloc_vasprintf(ctx->allocator, fmt, args);
   struct anv_bvh_cputree_error_reason *reason =
      ralloc(ctx->allocator, struct anv_bvh_cputree_error_reason);
   reason->info = msg;
   reason->next = NULL;
   reason->error_code = error_code;
   __debug_ec = error_code;
   return reason;
}

static struct anv_bvh_cputree_error_reason *
anv_bvh_cputree_error_reasonf(const struct anv_bvh_validation_context *ctx,
                              enum anv_bvh_cputree_error_code error_code,
                              const char *fmt, ...)
{
   va_list args;
   va_start(args, fmt);
   struct anv_bvh_cputree_error_reason *reason =
      anv_bvh_cputree_error_reasonvf(ctx, error_code, fmt, args);
   va_end(args);
   return reason;
}

void
anv_bvh_cputree_error_attach_reasonf(
   const struct anv_bvh_validation_context *ctx,
   struct anv_bvh_cputree_error_reason **reason,
   enum anv_bvh_cputree_error_code error_code, const char *fmt, ...)
{
   va_list args;
   va_start(args, fmt);
   struct anv_bvh_cputree_error_reason *new_reason =
      anv_bvh_cputree_error_reasonvf(ctx, error_code, fmt, args);
   va_end(args);
   new_reason->next = *reason;
   *reason = new_reason;
}

static void
anv_bvh_cputree_for_each_error_helper_error(
   anv_bvh_cputree_error_callback callback,
   struct anv_bvh_cputree_error_reason *error, void *target, bool is_base,
   void *context)
{
   while (error) {
      callback(error, is_base ? target : NULL, is_base ? NULL : target,
               context);
      error = error->next;
   }
}

static void
anv_bvh_cputree_for_each_error_helper_node(
   anv_bvh_cputree_error_callback callback, struct anv_bvh_cputree_node *node,
   void *context)
{
   anv_bvh_cputree_for_each_error_helper_error(callback, node->error, node,
                                               false, context);

   if (node->type == ANV_BVH_CPUTREE_NODE_TYPE_INTERNAL) {
      for (size_t i = 0; i < 6; i++) {
         if (!node->internal.children[i])
            continue;
         anv_bvh_cputree_for_each_error_helper_node(
            callback, node->internal.children[i], context);
      }
   }
}

void
anv_bvh_cputree_for_each_error(anv_bvh_cputree_error_callback callback,
                               struct anv_bvh_cputree_base *base, void *context)
{
   anv_bvh_cputree_for_each_error_helper_error(callback, base->error, base,
                                               true, context);
   if (base->root_node) {
      anv_bvh_cputree_for_each_error_helper_node(callback, base->root_node,
                                                 context);
   }
}

static void
anv_bvh_cputree_print_error(struct anv_bvh_cputree_error_reason *error,
                            struct anv_bvh_cputree_base *base,
                            struct anv_bvh_cputree_node *node, void *context)
{
   *(bool *)context = true;
   VkDeviceAddress daddr = base ? base->daddr : node->daddr;
   printf("(Device Addr = %" PRIx64 ") BVH Validation Error %d: %s\n", daddr,
          error->error_code, error->info);
}

bool
anv_bvh_cputree_print_all_errors(struct anv_bvh_cputree_base *base)
{
   bool has_errors = false;
   anv_bvh_cputree_for_each_error(anv_bvh_cputree_print_error, base,
                                  &has_errors);
   return has_errors;
}

void
collect_error_codes_callback(struct anv_bvh_cputree_error_reason *error,
                             struct anv_bvh_cputree_base *base,
                             struct anv_bvh_cputree_node *node, void *context)
{
   struct collect_error_codes_callback_context *ctx = context;
   struct error_code_list_item *ecli =
      ralloc(ctx->allocator, struct error_code_list_item);
   ecli->error_code = error->error_code;
   ecli->accounted_for = false;
   ecli->error = error;
   list_add(&ecli->link, ctx->ec_list);
}

void
collect_error_codes(struct list_head *bvhes, struct list_head *ec_list,
                    void *allocator)
{
   struct collect_error_codes_callback_context ctx = {.ec_list = ec_list,
                                                      .allocator = allocator};

   list_for_each_entry_safe (struct anv_bvh_cputree_base, bvh, bvhes, link) {
      anv_bvh_cputree_for_each_error(collect_error_codes_callback, bvh, &ctx);
   }
}

bool
validate_bvhes_and_expect_error_codes(struct list_head *dumps,
                                      bool enable_64b_rt, size_t argc, ...)
{
   struct list_head bvhes;
   void *allocator = ralloc_context(NULL);
   anv_bvh_validate_get_base_list_and_validate(dumps, enable_64b_rt, &bvhes,
                                               allocator);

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
         printf("Found unexpected error code %s: %s\n",
                ANV_BVH_CPUTREE_EC_STRMAP[ecli->error_code], ecli->error->info);
         ok = false;
      }
   }

   va_end(ap);
   ralloc_free(allocator);
   return ok;
}
