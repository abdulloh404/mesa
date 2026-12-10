/* SPDX-License-Identifier: MIT */

#undef NDEBUG
#include "../rkt_ml.h"
#include "../rkt_task.h"

static void
test_split_padding(unsigned height, unsigned stride, unsigned top, unsigned bottom,
                   unsigned min_tasks)
{
   struct rkt_operation operation = {
      .input = {.width = 64, .height = height, .channels = 64},
      .output = {
         .width = DIV_ROUND_UP(64, stride),
         .height = DIV_ROUND_UP(height + top + bottom, stride),
         .channels = 16,
      },
      .input2.index = -1,
      .conv = {
         .weights_width = 1, .weights_height = 1,
         .stride = stride, .padding_top = top, .padding_bottom = bottom,
      },
      .tasks = UTIL_DYNARRAY_INIT,
   };

   rkt_split_tasks(NULL, &operation);
   assert(util_dynarray_num_elements(&operation.tasks, struct split_task) >= min_tasks);

   unsigned rows = 0;
   util_dynarray_foreach(&operation.tasks, struct split_task, task) {
      assert(task->bottom_slice < height);
      assert((int64_t)task->top_slice - task->pad_top ==
             (int64_t)rows * stride - top);
      assert(task->convolutions == task->output_height);
      rows += task->output_height;
   }
   assert(rows == operation.output.height);
   util_dynarray_fini(&operation.tasks);
}

int
main(void)
{
   test_split_padding(256, 1, 1, 0, 2);
   test_split_padding(256, 2, 3, 0, 2);
   test_split_padding(81, 2, 1, 3, 1);
   return 0;
}
