/* SPDX-License-Identifier: MIT */

#undef NDEBUG
#include "../../frontends/teflon/tfl_device.c"

#include "rocket/rkt_ml.h"

struct pad_graph {
   struct teflon_node nodes[3];
   TfLiteDelegateParams partition;
};

static TfLiteIntArray *
make_array(unsigned count, const int *values)
{
   TfLiteIntArray *array = malloc(sizeof(*array) + count * sizeof(*values));
   assert(array);
   array->size = count;
   memcpy(array->data, values, count * sizeof(*values));
   return array;
}

static TfLiteStatus
get_node(TfLiteContext *context, int index, TfLiteNode **node,
         TfLiteRegistration **registration)
{
   struct pad_graph *graph = context->impl_;
   assert(index >= 0 && index < ARRAY_SIZE(graph->nodes));
   *node = &graph->nodes[index].node;
   *registration = &graph->nodes[index].registration;
   return kTfLiteOk;
}

static TfLiteStatus
preview(TfLiteContext *context, const TfLiteIntArray *nodes,
        TfLiteDelegateParams **partitions, int *count)
{
   struct pad_graph *graph = context->impl_;
   graph->partition.nodes_to_replace = (TfLiteIntArray *)nodes;
   *partitions = &graph->partition;
   *count = 1;
   return kTfLiteOk;
}

static struct pipe_ml_subgraph *
capture_conv(struct pipe_ml_device *device,
             const struct pipe_ml_operation *ops, unsigned count)
{
   assert(count == 1);
   assert(ops[0].type == PIPE_ML_OPERATION_TYPE_CONVOLUTION);
   assert(ops[0].input_tensors[0]->index == 0);
   assert(ops[0].output_tensors[0]->index == 5);
   assert(ops[0].conv.padding_top == 2 && ops[0].conv.padding_bottom == 3);
   assert(ops[0].conv.padding_left == 4 && ops[0].conv.padding_right == 5);
   static struct pipe_ml_subgraph subgraph;
   subgraph.device = device;
   return &subgraph;
}

int
main(void)
{
   const int plan_nodes[] = {0, 1, 2};
   const int pad_inputs[] = {0, 1}, conv_inputs[] = {2, 3, 4};
   const int padded = 2, output = 5, extra_output = 6;
   const unsigned ml_output = output;
   TfLiteConvParams params = {
      .padding = kTfLitePaddingSame,
      .stride_width = 2, .stride_height = 2,
      .dilation_width_factor = 1, .dilation_height_factor = 1,
   };
   struct pad_graph graph = {
      .nodes = {
         {
            .node = {
               .inputs = make_array(2, pad_inputs),
               .outputs = make_array(1, &padded),
            },
            .registration = {.builtin_code = kTfLiteBuiltinPad},
         },
         {
            .node = {
               .inputs = make_array(3, conv_inputs),
               .outputs = make_array(1, &output),
               .builtin_data = &params,
            },
            .registration = {.builtin_code = kTfLiteBuiltinConv2d, .version = 2},
         },
         {
            .node = {
               .inputs = make_array(1, &padded),
               .outputs = make_array(1, &extra_output),
            },
            .registration = {.builtin_code = kTfLiteBuiltinRelu},
         },
      },
      .partition.output_tensors = make_array(1, &output),
   };
   int32_t padding[] = {0, 0, 1, 2, 3, 4, 0, 0};
   const int pad_dims[] = {4, 2};
   const int zero_point = 128;
   TfLiteFloatArray *scale = malloc(sizeof(*scale) + sizeof(float));
   assert(scale);
   scale->size = 1;
   scale->data[0] = 0.5f;
   TfLiteAffineQuantization quantization = {
      .scale = scale, .zero_point = make_array(1, &zero_point),
   };
   TfLiteTensor tf_tensors[] = {
      {.type = kTfLiteUInt8},
      {.type = kTfLiteInt32, .allocation_type = kTfLiteMmapRo,
       .data.i32 = padding, .bytes = sizeof(padding),
       .dims = make_array(2, pad_dims)},
      {.type = kTfLiteUInt8},
      {.type = kTfLiteUInt8},
      {.type = kTfLiteInt32},
      {.type = kTfLiteUInt8, .quantization = {kTfLiteAffineQuantization, &quantization}},
      {.type = kTfLiteUInt8},
   };
   uint8_t weights[16 * 3 * 3 * 16] = {0};
   int32_t bias[16] = {0};
   struct pipe_tensor tensors[] = {
      {.dims = {1, 160, 80, 16}, .rank = 4, .index = 0, .type_size = 1,
       .scale = 0.5f, .zero_point = 128},
      {.index = 1},
      {.dims = {1, 163, 87, 16}, .rank = 4, .index = 2, .type_size = 1,
       .scale = 0.5f, .zero_point = 128},
      {.dims = {16, 3, 3, 16}, .rank = 4, .index = 3, .type_size = 1,
       .data = weights, .is_constant = true},
      {.dims = {1, 1, 1, 16}, .rank = 1, .index = 4, .type_size = 4,
       .data = (uint8_t *)bias, .is_constant = true},
      {.dims = {1, 82, 44, 16}, .rank = 4, .index = 5, .type_size = 1},
      {.index = 6},
   };
   struct pipe_ml_device device = {
      .fold_spatial_pad = true,
      .ml_operation_supported = rkt_ml_operation_supported,
      .ml_subgraph_create = capture_conv,
   };
   struct teflon_delegate delegate = {
      .ml_dev = &device, .tensors = tensors, .tensor_count = ARRAY_SIZE(tensors),
   };
   TfLiteContext context = {
      .tensors = tf_tensors, .tensors_size = ARRAY_SIZE(tf_tensors), .impl_ = &graph,
      .GetNodeAndRegistration = get_node, .PreviewDelegatePartitioning = preview,
   };
   TfLiteIntArray *plan = make_array(3, plan_nodes);
   TfLiteIntArray *supported = make_array(3, plan_nodes);
   plan->size = 2;
   supported->size = 1;
   supported->data[0] = 1;

   device.fold_spatial_pad = false;
   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 1);
   device.fold_spatial_pad = true;

   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 2 && supported->data[0] == 0 && supported->data[1] == 1);
   assert(create_subgraph(&delegate, &context, graph.nodes, &ml_output, 1, 2, false));

   supported->size = 1;
   supported->data[0] = 1;
   graph.partition.output_tensors->data[0] = padded;
   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 1);
   graph.partition.output_tensors->data[0] = output;

   plan->size = 3;
   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 1);
   plan->size = 2;

   tf_tensors[1].allocation_type = kTfLiteArenaRw;
   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 1);
   tf_tensors[1].allocation_type = kTfLiteMmapRo;

   tensors[0].dims[1]++;
   assert(!create_subgraph(&delegate, &context, graph.nodes, &ml_output, 1, 2, false));
   tensors[0].dims[1]--;
   padding[2] = 15;
   tensors[2].dims[1] = 177;
   tensors[5].dims[1] = 89;
   add_foldable_pads(&delegate, &context, plan, supported);
   assert(supported->size == 1);

   free(supported);
   free(plan);
   free(quantization.zero_point);
   free(scale);
   free(tf_tensors[1].dims);
   free(graph.partition.output_tensors);
   for (unsigned i = 0; i < ARRAY_SIZE(graph.nodes); i++) {
      free(graph.nodes[i].node.inputs);
      free(graph.nodes[i].node.outputs);
   }
   return 0;
}
