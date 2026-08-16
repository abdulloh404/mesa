/*
 * Copyright (c) 2024 Tomeu Vizoso <tomeu@tomeuvizoso.net>
 * Copyright (c) 2026 Jiaxing Hu <gahing@gahingwoo.com>
 * SPDX-License-Identifier: MIT
 */

#ifndef RKT_ML_H
#define RKT_ML_H

#include <util/u_dynarray.h>

#include "rkt_device.h"

// http://nvdla.org/hw/v1/ias/unit_description.html#convolution-buffer
#define CBUF_BANK_SIZE        32768
#define CBUF_BANKS            12
#define CBUF_ENTRIES_PER_BANK 256
#define CBUF_ENTRY_SIZE       (CBUF_BANK_SIZE / CBUF_ENTRIES_PER_BANK)
#define FEATURE_ATOMIC_SIZE   16
#define WEIGHT_ATOMIC_SIZE    32
#define ATOMIC_K_SIZE         16

struct split_task {
   unsigned num;

   unsigned top_slice;
   unsigned bottom_slice;
   unsigned num_overlap_slices;
   unsigned num_retain_slices;
   unsigned convolutions;

   unsigned pad_top;
   unsigned pad_bottom;
   unsigned pad_left;
   unsigned pad_right;

   unsigned stride_x;
   unsigned stride_y;

   unsigned input_width;
   unsigned input_height;
   unsigned input_channels;
   unsigned input_channels_real;
   unsigned input_zero_point;
   float input_scale;
   unsigned input_data_entries;
   int input_line_stride;
   int input_surface_stride;
   unsigned input_offset;

   unsigned output_width;
   unsigned output_height;
   unsigned output_channels;
   unsigned output_channels_real;
   unsigned output_zero_point;
   float output_scale;
   int output_surface_stride;
   unsigned output_offset;

   unsigned weights_width;
   unsigned weights_height;
   unsigned weights_kernels;
   unsigned weights_zero_point;
   float weights_scale;

   unsigned input_banks;
   unsigned weights_banks;

   unsigned atomic_count;
   unsigned surfaces_per_row;

   unsigned regcfg_amount;
   uint32_t regcfg_addr;
};

/*
 * How many convolution buffer entries one row of the input surface takes. An
 * entry holds four feature atoms, and a row that ends in three atoms takes a
 * whole entry per column rather than three quarters of one.
 */
static inline unsigned
rkt_entries_per_slice(unsigned input_width, unsigned input_channels)
{
   const unsigned atomics_per_entry = 4;
   unsigned total = DIV_ROUND_UP(input_channels, FEATURE_ATOMIC_SIZE);
   unsigned last = total % atomics_per_entry;

   return (total / atomics_per_entry) * input_width +
          (last == 3 ? input_width
                     : DIV_ROUND_UP(last * input_width, atomics_per_entry));
}

struct rkt_operation {
   struct pipe_resource *regcmd;
   struct pipe_resource *weights;
   struct pipe_resource *biases;

   /*
    * Copied from the screen so the task split and the register encoders do not
    * have to reach back through the context for something that cannot change
    * during a subgraph.
    */
   enum rkt_soc soc;
   unsigned cbuf_banks;
   unsigned cbuf_entries_per_bank;

   bool depthwise;
   bool reuse_weights_cbuf;
   unsigned truncate_bits;
   unsigned padding_top;
   unsigned padding_bottom;
   unsigned padding_left;
   unsigned padding_right;
   unsigned stride;

   bool addition_input;
   int addition_offset;
   float addition_scale;

   unsigned input_index;
   unsigned input_width;
   unsigned input_height;
   unsigned input_channels;
   uint8_t input_zero_point;
   float input_scale;

   unsigned output_index;
   unsigned output_width;
   unsigned output_height;
   unsigned output_channels;
   uint8_t output_zero_point;
   float output_scale;

   unsigned weights_width;
   unsigned weights_height;
   uint8_t weights_zero_point;
   float weights_scale;

   int add_tensor;

   struct util_dynarray tasks; /* struct split_task */
};

struct rkt_ml_subgraph {
   struct pipe_ml_subgraph base;

   struct pipe_context *context;
   struct util_dynarray operations; /* rkt_operation */
   struct util_dynarray tensors;    /* pipe_resource* */
};

bool
rkt_ml_operation_supported(struct pipe_ml_device *pdevice, const struct pipe_ml_operation *operation);

struct pipe_ml_subgraph *
rkt_ml_subgraph_create(struct pipe_ml_device *pdevice,
                       const struct pipe_ml_operation *poperations,
                       unsigned count);

void rkt_ml_subgraph_invoke(struct pipe_context *pcontext,
                            struct pipe_ml_subgraph *psubgraph,
                            unsigned inputs_count, unsigned input_idxs[],
                            void *inputs[], bool is_signed[]);

void rkt_ml_subgraph_read_outputs(struct pipe_context *pcontext,
                                  struct pipe_ml_subgraph *psubgraph,
                                  unsigned outputs_count,
                                  unsigned output_idxs[], void *outputs[],
                                  bool is_signed[]);

void rkt_ml_subgraph_destroy(struct pipe_ml_device *pdevice,
                             struct pipe_ml_subgraph *psubgraph);

struct rkt_resource *rkt_get_tensor(struct rkt_ml_subgraph *subgraph,
                                    unsigned idx);

bool rkt_is_depthwise(const struct pipe_ml_operation *poperation);

void rkt_dump_buffer(const uint8_t *ptr, char *name, int operation_nr,
                     int suboperation_nr, int offset, unsigned size);

/*
 * The lift, in the requant domain, that keeps a two sided result off the output
 * stage's floor. rkt_fill_biases adds it to A and rkt_fill_regcmd takes the
 * same amount back out of the output offset; the reasoning is at the former.
 *
 * It is the output zero point rather than a constant. A valid uint8 output
 * means the requantised value lies in [-out_zp, 255 - out_zp], so out_zp is the
 * smallest lift that clears the floor, and it is zero exactly where the floor
 * could not have moved a pixel anyway. That matters because the lift costs a
 * rounding: it enters A as an integer while out_zp/mult is not one, which is
 * invisible on a single operation and accumulates along a chain.
 */
#define RKT_OUT_LIFT(out_zp) ((out_zp) > 0 ? (int32_t)(out_zp) : 0)

#endif /* RKT_ML_H */
