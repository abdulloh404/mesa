/*
 * Copyright (c) 2025 Texas Instruments Incorporated - https://www.ti.com/
 * SPDX-License-Identifier: MIT
 */

#include <assert.h>
#include <math.h>
#include <stdalign.h>
#include <string.h>

#include "util/macros.h"

#include "c7x_strm.h"
#include "thames_codegen.h"
#include "thames_emit.h"
#include "thames_kernel_buffer.h"
#include "thames_units.h"

#include "asm/assembler.h"

#define ADD_REG_LOOP_COUNT              A0
#define ADD_REG_INPUT0_BASE             A2
#define ADD_REG_INPUT1_BASE             A7
#define ADD_REG_STORE_BASE              D4
#define ADD_REG_GROUP0_CONTROL          VB0
#define ADD_REG_GROUP1_CONTROL          VB1
#define ADD_REG_GROUP2_CONTROL          VB2
#define ADD_REG_GROUP3_CONTROL          VB3
#define ADD_REG_MULTIPLIER0             VB4
#define ADD_REG_MULTIPLIER1             VB5
#define ADD_REG_BIAS                    VB6
#define ADD_REG_CLAMP_CEILING           VB7
#define ADD_REG_GROUP0_PRODUCT0         VB8
#define ADD_REG_GROUP1_PRODUCT0         VB9
#define ADD_REG_GROUP2_PRODUCT0         VB10
#define ADD_REG_GROUP3_PRODUCT0         VB11
#define ADD_REG_BIASED_PRODUCT1         VB12
#define ADD_REG_RESULT                  VB13
#define ADD_REG_SIGN_FLIP               VBL2
#define ADD_REG_CLAMP_FLOOR             VBL3
#define ADD_REG_GROUP0_SUM              VBL4
#define ADD_REG_GROUP1_SUM              VBL5
#define ADD_REG_GROUP2_SUM              VBL6
#define ADD_REG_GROUP3_SUM              VBL7
#define ADD_REG_INPUT0_UNSIGNED         VBM0
#define ADD_REG_INPUT1_UNSIGNED         VBM1
#define ADD_REG_EVEN_GROUP_INPUT0_WORDS VBM2
#define ADD_REG_EVEN_GROUP_INPUT1_WORDS VBM3
#define ADD_REG_ODD_GROUP_INPUT0_WORDS  VBM4
#define ADD_REG_ODD_GROUP_INPUT1_WORDS  VBM5
#define ADD_REG_EVEN_GROUP_PRODUCT1     VBM6
#define ADD_REG_ODD_GROUP_PRODUCT1      VBM7

#define ADD_FRACTION_BITS  16u
#define ADD_FACTOR_UNITY   (1 << (ADD_FRACTION_BITS / 2))
#define ADD_ROUNDING_STEP  4
#define ADD_ROUNDING_SCALE ((1 << ADD_FRACTION_BITS) / ADD_ROUNDING_STEP)

#define ADD_SIGN_FLIP   0x80808080u
#define ADD_SIGN_OFFSET 128

#define ADD_ZERO_LANE 0x40u

#define ADD_LOOP_CYCLES          8u
#define ADD_ITERATIONS_IN_FLIGHT 4u

#define ADD_STEADY_START_WORD 4u
#define ADD_STEADY_WORDS      44u

#define ADD_CONSTANTS_ALIGN THAMES_VECTOR_SIZE

_Static_assert(sizeof(__SA_TEMPLATE_v1) == 2u * THAMES_VECTOR_SIZE, "");
_Static_assert(sizeof(__SE_TEMPLATE_v1) == 2u * THAMES_VECTOR_SIZE, "");

struct add_constants {
   alignas(ADD_CONSTANTS_ALIGN) uint8_t control[ADD_GROUPS][THAMES_VECTOR_SIZE];
   int32_t multiplier[ADD_INPUTS][ADD_GROUP_ELEMENTS];
   int32_t bias[ADD_GROUP_ELEMENTS];

   alignas(ADD_CONSTANTS_ALIGN) __SA_TEMPLATE_v1 store_template;
   __SE_TEMPLATE_v1 input_template;
};

#define ADD_CONSTANTS_OFFSET(field) ((uint32_t)offsetof(struct add_constants, field))

static int32_t
calc_stepped_quotient(double real, int32_t m2)
{
   return ADD_ROUNDING_STEP * (int32_t)round(ADD_ROUNDING_SCALE * real / (double)m2);
}

static unsigned
choose_fine_input(const double scale[ADD_INPUTS])
{
   if (scale[0] < scale[1])
      return 0;

   return 1;
}

static bool
calc_factors_in_range(double fine_scale, double coarse_scale, double output_scale, int32_t *m1,
                      int32_t *m2)
{
   *m2 = (int32_t)round(ADD_FACTOR_UNITY * coarse_scale / output_scale);
   if (*m2 < ADD_FACTOR_UNITY / 2 || *m2 > ADD_FACTOR_UNITY - 1)
      return false;

   *m1 = calc_stepped_quotient(fine_scale / output_scale, *m2);
   if (*m1 < 1 || *m1 > ADD_FACTOR_UNITY - 1)
      return false;

   return true;
}

void
thames_add_calc_quant(struct thames_add *add,
                      const struct thames_tensor *input0,
                      const struct thames_tensor *input1,
                      const struct thames_tensor *output)
{
   const double scale[ADD_INPUTS] = {input0->scale, input1->scale};
   const int zero_point[ADD_INPUTS] = {input0->zero_point, input1->zero_point};
   const double output_scale = output->scale;
   double fine_bias, coarse_bias, bias;
   unsigned fine_input, coarse_input;
   int32_t m1, m2;
   ASSERTED bool factors_in_range;

   assert(scale[0] > 0.0 && scale[1] > 0.0 && output_scale > 0.0);

   fine_input = choose_fine_input(scale);
   coarse_input = 1 - fine_input;

   factors_in_range =
      calc_factors_in_range(scale[fine_input], scale[coarse_input], output_scale, &m1, &m2);
   assert(factors_in_range);

   fine_bias = (double)zero_point[fine_input] * scale[fine_input] / output_scale;
   coarse_bias = (double)zero_point[coarse_input] * scale[coarse_input] / output_scale;
   bias = (double)output->zero_point - fine_bias - coarse_bias;

   add->multiplier[fine_input] = m1 * m2;
   add->multiplier[coarse_input] = ADD_FACTOR_UNITY * m2;
   add->bias = calc_stepped_quotient(bias, m2) * m2;
}

bool
thames_add_is_supported(const struct pipe_ml_operation *operation)
{
   const struct pipe_tensor *input0, *input1, *output;
   double scale[ADD_INPUTS];
   unsigned plane_size;
   unsigned fine_input;
   int32_t m1, m2;

   if (operation->input_count != ADD_INPUTS || operation->output_count != 1)
      return false;

   input0 = operation->input_tensors[0];
   input1 = operation->input_tensors[1];
   output = operation->output_tensors[0];

   if (input0->data || input1->data) {
      DBG("add: a constant input is not supported\n");
      return false;
   }

   if (!thames_tensor_is_per_tensor_int8(input0))
      return false;

   if (!thames_tensor_is_per_tensor_int8(input1))
      return false;

   if (!thames_tensor_is_per_tensor_int8(output))
      return false;

   if (operation->add.relu)
      return false;

   plane_size = output->dims[1] * output->dims[2];
   if (ALIGN_POT(plane_size, ADD_ELEMENTS_PER_TRIP) > thames_calc_channel_pitch(plane_size))
      return false;

   scale[0] = input0->scale;
   scale[1] = input1->scale;
   if (!(scale[0] > 0.0 && scale[1] > 0.0 && output->scale > 0.0))
      return false;

   fine_input = choose_fine_input(scale);
   if (!calc_factors_in_range(scale[fine_input], scale[1 - fine_input], output->scale, &m1, &m2))
      return false;

   return true;
}

static void
emit_constant_loads(struct thames_emitter *emitter)
{
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(control[0]), ADD_REG_GROUP0_CONTROL));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(control[1]), ADD_REG_GROUP1_CONTROL));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(control[2]), ADD_REG_GROUP2_CONTROL));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(control[3]), ADD_REG_GROUP3_CONTROL));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(multiplier[0]), ADD_REG_MULTIPLIER0));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(multiplier[1]), ADD_REG_MULTIPLIER1));
   EMIT(VLD32B(D1, THAMES_UNITS_REG_CONFIGS_BASE, ADD_CONSTANTS_OFFSET(bias), ADD_REG_BIAS));

   EMIT(VMVK32(L2, ADD_SIGN_FLIP, ADD_REG_SIGN_FLIP));
   EMIT(VMVK32(L2, (uint32_t)INT8_MIN, ADD_REG_CLAMP_FLOOR));
   EMIT(VMVK32(L2, (uint32_t)INT8_MAX, ADD_REG_CLAMP_CEILING));
   thames_emit_nop(emitter, THAMES_EMIT_DELAY_LOAD);
}

static void
emit_cycle(struct thames_emitter *emitter, unsigned cycle, unsigned iterations)
{
   assert(cycle < ADD_LOOP_CYCLES);

   switch (cycle) {
   case 0:
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VPERM(C2, ADD_REG_GROUP3_CONTROL, ADD_REG_INPUT1_UNSIGNED, ADD_REG_ODD_GROUP_INPUT1_WORDS, 1u));
         EMIT(VMPYWW(N2, ADD_REG_ODD_GROUP_INPUT1_WORDS, ADD_REG_MULTIPLIER1, ADD_REG_ODD_GROUP_PRODUCT1, 1u));
      }
      if (iterations & BITFIELD_BIT(3)) {
         EMIT(VADDW(M2, ADD_REG_ODD_GROUP_PRODUCT1, ADD_REG_BIAS, ADD_REG_BIASED_PRODUCT1, 1u));
         EMIT(VSHRRW_I(L2, ADD_REG_GROUP2_SUM, ADD_FRACTION_BITS, ADD_REG_GROUP2_SUM, 1u));
         EMIT(VMINW(S2, ADD_REG_GROUP1_SUM, ADD_REG_CLAMP_CEILING, ADD_REG_GROUP1_SUM, 1u));
         EMIT(VSTWSVPACKB(D2, ADD_REG_RESULT, ADD_REG_STORE_BASE, 1u));
      }
      break;
   case 1:
      if (iterations & BITFIELD_BIT(1)) {
         EMIT(VPERM(C2, ADD_REG_GROUP0_CONTROL, ADD_REG_INPUT0_UNSIGNED, ADD_REG_EVEN_GROUP_INPUT0_WORDS, 1u));
         EMIT(VXORW(S2, SE1PP, ADD_REG_SIGN_FLIP, ADD_REG_INPUT1_UNSIGNED, 1u));
      }
      if (iterations & BITFIELD_BIT(2))
         EMIT(VMPYWW(N2, ADD_REG_EVEN_GROUP_INPUT0_WORDS, ADD_REG_MULTIPLIER0, ADD_REG_GROUP2_PRODUCT0, 1u));
      if (iterations & BITFIELD_BIT(3)) {
         EMIT(VADDW(M2, ADD_REG_BIASED_PRODUCT1, ADD_REG_GROUP3_PRODUCT0, ADD_REG_GROUP3_SUM, 1u));
         EMIT(VMAXW(L2, ADD_REG_GROUP1_SUM, ADD_REG_CLAMP_FLOOR, ADD_REG_RESULT, 1u));
      }
      break;
   case 2:
      if (iterations & BITFIELD_BIT(1))
         EMIT(VPERM(C2, ADD_REG_GROUP0_CONTROL, ADD_REG_INPUT1_UNSIGNED, ADD_REG_EVEN_GROUP_INPUT1_WORDS, 1u));
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VMPYWW(N2, ADD_REG_EVEN_GROUP_INPUT1_WORDS, ADD_REG_MULTIPLIER1, ADD_REG_EVEN_GROUP_PRODUCT1, 1u));
         EMIT(VADDW(M2, ADD_REG_EVEN_GROUP_PRODUCT1, ADD_REG_BIAS, ADD_REG_BIASED_PRODUCT1, 1u));
      }
      if (iterations & BITFIELD_BIT(3)) {
         EMIT(VSHRRW_I(L2, ADD_REG_GROUP3_SUM, ADD_FRACTION_BITS, ADD_REG_GROUP3_SUM, 1u));
         EMIT(VMINW(S2, ADD_REG_GROUP2_SUM, ADD_REG_CLAMP_CEILING, ADD_REG_GROUP2_SUM, 1u));
         EMIT(VSTWSVPACKB(D2, ADD_REG_RESULT, ADD_REG_STORE_BASE, 1u));
      }
      break;
   case 3:
      if (iterations & BITFIELD_BIT(1))
         EMIT(VPERM(C2, ADD_REG_GROUP1_CONTROL, ADD_REG_INPUT0_UNSIGNED, ADD_REG_ODD_GROUP_INPUT0_WORDS, 1u));
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VMPYWW(N2, ADD_REG_ODD_GROUP_INPUT0_WORDS, ADD_REG_MULTIPLIER0, ADD_REG_GROUP3_PRODUCT0, 1u));
         EMIT(VADDW(M2, ADD_REG_BIASED_PRODUCT1, ADD_REG_GROUP0_PRODUCT0, ADD_REG_GROUP0_SUM, 1u));
      }
      if (iterations & BITFIELD_BIT(3))
         EMIT(VMAXW(L2, ADD_REG_GROUP2_SUM, ADD_REG_CLAMP_FLOOR, ADD_REG_RESULT, 1u));
      break;
   case 4:
      if (iterations & BITFIELD_BIT(1))
         EMIT(VPERM(C2, ADD_REG_GROUP1_CONTROL, ADD_REG_INPUT1_UNSIGNED, ADD_REG_ODD_GROUP_INPUT1_WORDS, 1u));
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VMPYWW(N2, ADD_REG_ODD_GROUP_INPUT1_WORDS, ADD_REG_MULTIPLIER1, ADD_REG_ODD_GROUP_PRODUCT1, 1u));
         EMIT(VADDW(M2, ADD_REG_ODD_GROUP_PRODUCT1, ADD_REG_BIAS, ADD_REG_BIASED_PRODUCT1, 1u));
         EMIT(VSHRRW_I(L2, ADD_REG_GROUP0_SUM, ADD_FRACTION_BITS, ADD_REG_GROUP0_SUM, 1u));
      }
      if (iterations & BITFIELD_BIT(3)) {
         EMIT(VMINW(S2, ADD_REG_GROUP3_SUM, ADD_REG_CLAMP_CEILING, ADD_REG_GROUP3_SUM, 1u));
         EMIT(VSTWSVPACKB(D2, ADD_REG_RESULT, ADD_REG_STORE_BASE, 1u));
      }
      break;
   case 5:
      if (iterations & BITFIELD_BIT(1)) {
         EMIT(VPERM(C2, ADD_REG_GROUP2_CONTROL, ADD_REG_INPUT0_UNSIGNED, ADD_REG_EVEN_GROUP_INPUT0_WORDS, 1u));
         EMIT(VMPYWW(N2, ADD_REG_EVEN_GROUP_INPUT0_WORDS, ADD_REG_MULTIPLIER0, ADD_REG_GROUP0_PRODUCT0, 1u));
      }
      if (iterations & BITFIELD_BIT(2))
         EMIT(VADDW(M2, ADD_REG_BIASED_PRODUCT1, ADD_REG_GROUP1_PRODUCT0, ADD_REG_GROUP1_SUM, 1u));
      if (iterations & BITFIELD_BIT(3))
         EMIT(VMAXW(L2, ADD_REG_GROUP3_SUM, ADD_REG_CLAMP_FLOOR, ADD_REG_RESULT, 1u));
      break;
   case 6:
      if (iterations & BITFIELD_BIT(1)) {
         EMIT(VPERM(C2, ADD_REG_GROUP2_CONTROL, ADD_REG_INPUT1_UNSIGNED, ADD_REG_EVEN_GROUP_INPUT1_WORDS, 1u));
         EMIT(VMPYWW(N2, ADD_REG_EVEN_GROUP_INPUT1_WORDS, ADD_REG_MULTIPLIER1, ADD_REG_EVEN_GROUP_PRODUCT1, 1u));
      }
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VADDW(M2, ADD_REG_EVEN_GROUP_PRODUCT1, ADD_REG_BIAS, ADD_REG_BIASED_PRODUCT1, 1u));
         EMIT(VSHRRW_I(L2, ADD_REG_GROUP1_SUM, ADD_FRACTION_BITS, ADD_REG_GROUP1_SUM, 1u));
         EMIT(VMINW(S2, ADD_REG_GROUP0_SUM, ADD_REG_CLAMP_CEILING, ADD_REG_GROUP0_SUM, 1u));
      }
      if (iterations & BITFIELD_BIT(3))
         EMIT(VSTWSVPACKB(D2, ADD_REG_RESULT, ADD_REG_STORE_BASE, 1u));
      break;
   case 7:
      if (iterations & BITFIELD_BIT(0))
         EMIT(VXORW(S2, SE0PP, ADD_REG_SIGN_FLIP, ADD_REG_INPUT0_UNSIGNED, 1u));
      if (iterations & BITFIELD_BIT(1)) {
         EMIT(VPERM(C2, ADD_REG_GROUP3_CONTROL, ADD_REG_INPUT0_UNSIGNED, ADD_REG_ODD_GROUP_INPUT0_WORDS, 1u));
         EMIT(VMPYWW(N2, ADD_REG_ODD_GROUP_INPUT0_WORDS, ADD_REG_MULTIPLIER0, ADD_REG_GROUP1_PRODUCT0, 1u));
      }
      if (iterations & BITFIELD_BIT(2)) {
         EMIT(VADDW(M2, ADD_REG_BIASED_PRODUCT1, ADD_REG_GROUP2_PRODUCT0, ADD_REG_GROUP2_SUM, 1u));
         EMIT(VMAXW(L2, ADD_REG_GROUP0_SUM, ADD_REG_CLAMP_FLOOR, ADD_REG_RESULT, 1u));
      }
      break;
   }
}

static void
close_packet(struct thames_emitter *emitter)
{
   struct packet_state *packet = &emitter->packet;

   if (!packet->count)
      return;

   packet->slots[packet->count - 1].packet_continue = 0;
   packet_flush(packet, emitter->buf);
}

static void
emit_loop_packets(struct thames_emitter *emitter, unsigned iterations)
{
   for (unsigned cycle = 0; cycle < ADD_LOOP_CYCLES; cycle++) {
      emit_cycle(emitter, cycle, iterations);
      close_packet(emitter);
   }
}

static void
emit_ramp(struct thames_emitter *emitter)
{
   for (unsigned started = 1; started < ADD_ITERATIONS_IN_FLIGHT; started++)
      emit_loop_packets(emitter, BITFIELD_MASK(started));
}

static void
emit_steady(struct thames_emitter *emitter)
{
   const unsigned last_cycle = ADD_LOOP_CYCLES - 1u;
   const unsigned iterations = BITFIELD_MASK(ADD_ITERATIONS_IN_FLIGHT);
   unsigned loop;

   while (thames_emit_position(emitter) % THAMES_EMIT_FETCH_PACKET_WORDS != ADD_STEADY_START_WORD)
      thames_emit_nop(emitter, 1u);

   loop = thames_emit_position(emitter);

   EMIT(ADDW_I(D1, ADD_REG_LOOP_COUNT, (-1), ADD_REG_LOOP_COUNT, 1u));
   for (unsigned cycle = 0; cycle < last_cycle; cycle++) {
      emit_cycle(emitter, cycle, iterations);
      close_packet(emitter);
   }

   emit_cycle(emitter, last_cycle, iterations);
   EMIT(B_P(PRED(ADD_REG_LOOP_COUNT), B1, 0, 0u));
   thames_emit_patch_branch(emitter, thames_emit_position(emitter) - 1, loop);

   assert(thames_emit_position(emitter) - loop == ADD_STEADY_WORDS);
}

static void
emit_drain(struct thames_emitter *emitter)
{
   for (unsigned finished = 1; finished < ADD_ITERATIONS_IN_FLIGHT; finished++)
      emit_loop_packets(emitter, BITFIELD_RANGE(finished, ADD_ITERATIONS_IN_FLIGHT - finished));
}

static void
emit_add(struct thames_emitter *emitter, const struct thames_subgraph *subgraph,
         const struct thames_operation *operation,
         const struct thames_tensor *input0,
         const struct thames_tensor *input1,
         const struct thames_tensor *output)
{
   const struct thames_add *add = &operation->add;
   const uint32_t template_offset = ADD_CONSTANTS_OFFSET(input_template);
   const unsigned trips = operation->ofm.channels * add->plane_trips;
   const unsigned steady_passes = trips - (ADD_ITERATIONS_IN_FLIGHT - 1u);

   assert(trips >= ADD_ITERATIONS_IN_FLIGHT);

   EMIT(ADDD_I(D1, THAMES_REG_CONSTANTS_BASE, emitter->constants_slot, THAMES_UNITS_REG_CONFIGS_BASE));
   THAMES_EMIT_ADDRESS_RANGE_BASE(ADD_REG_INPUT0_BASE, &input0->address_range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(ADD_REG_INPUT1_BASE, &input1->address_range);
   THAMES_EMIT_ADDRESS_RANGE_BASE(ADD_REG_STORE_BASE, &output->address_range);

   emit_constant_loads(emitter);

   thames_units_open_store(emitter, ADD_CONSTANTS_OFFSET(store_template));
   THAMES_UNITS_OPEN_SE0(template_offset, ADD_REG_INPUT0_BASE);
   THAMES_UNITS_OPEN_SE1(template_offset, ADD_REG_INPUT1_BASE);

   EMIT(MVKU32(L1, steady_passes, ADD_REG_LOOP_COUNT));

   emit_ramp(emitter);
   emit_steady(emitter);
   emit_drain(emitter);

   EMIT(SACLOSE(C2, 0u));
   EMIT(SECLOSE(D2, 0u));
   EMIT(SECLOSE(D2, 1u));
}

static void
broadcast(int32_t lanes[ADD_GROUP_ELEMENTS], int32_t value)
{
   for (unsigned i = 0; i < ADD_GROUP_ELEMENTS; i++)
      lanes[i] = value;
}

static void
build_group_control(uint8_t control[THAMES_VECTOR_SIZE], unsigned group)
{
   memset(control, ADD_ZERO_LANE, THAMES_VECTOR_SIZE);

   for (unsigned i = 0; i < ADD_GROUP_ELEMENTS; i++)
      control[i * sizeof(int32_t)] = group * ADD_GROUP_ELEMENTS + i;
}

static void
build_plane_template(__SA_TEMPLATE_v1 *template, const struct thames_operation *operation, __SA_VECLEN veclen)
{
   const struct thames_add *add = &operation->add;

   template->ICNT0 = add->plane_walk;
   template->ICNT1 = operation->ofm.channels;
   template->DIM1 = add->plane_stride;
   template->ICNT2 = 1;
   template->ICNT3 = 1;
   template->ICNT4 = 1;
   template->ICNT5 = 1;
   template->VECLEN = veclen;
   template->DIMFMT = __SA_DIMFMT_2D;
}

static void
build_input_template(__SE_TEMPLATE_v1 *template, const struct thames_operation *operation)
{
   const struct thames_add *add = &operation->add;

   template->ICNT0 = add->plane_walk;
   template->ICNT1 = operation->ofm.channels;
   template->DIM1 = add->plane_stride;
   template->ICNT2 = 1;
   template->ICNT3 = 1;
   template->ICNT4 = 1;
   template->ICNT5 = 1;
   template->ELETYPE = __SE_ELETYPE_8BIT;
   template->VECLEN = __SE_VECLEN_32ELEMS;
   template->DIMFMT = __SE_DIMFMT_2D;
   template->TEMPLATE_FMT = __SE_TEMPLATE_FMT_v1;
}

static void
build_constants(struct thames_subgraph *subgraph, struct thames_operation *operation)
{
   struct thames_add *add = &operation->add;
   const int32_t sign_correction = ADD_SIGN_OFFSET * (add->multiplier[0] + add->multiplier[1]);
   struct add_constants *constants;
   uint8_t *data;

   operation->constants_size = sizeof(*constants);
   operation->constants_slot = thames_allocate_constants(subgraph, operation->constants_size, ADD_CONSTANTS_ALIGN);

   data = subgraph->constants_data + operation->constants_slot;
   constants = (struct add_constants *)data;

   for (unsigned i = 0; i < ADD_GROUPS; i++)
      build_group_control(constants->control[i], i);

   for (unsigned i = 0; i < ADD_INPUTS; i++)
      broadcast(constants->multiplier[i], add->multiplier[i]);
   broadcast(constants->bias, add->bias - sign_correction);

   build_plane_template(&constants->store_template, operation, __SA_VECLEN_8ELEMS);
   build_input_template(&constants->input_template, operation);
}

void
thames_compile_add(struct thames_subgraph *subgraph,
                   struct thames_operation *operation,
                   struct thames_kernel_buffer *kernel)
{
   const struct thames_tensor *input0;
   const struct thames_tensor *input1;
   const struct thames_tensor *output;
   struct thames_emitter emitter = {0};

   input0 = thames_find_tensor(subgraph, operation->input_idx[0]);
   input1 = thames_find_tensor(subgraph, operation->input_idx[1]);
   output = thames_find_tensor(subgraph, operation->output_idx);

   assert(input0 && input1 && output);
   assert(!thames_tensor_is_host_edge(subgraph, input0));
   assert(!thames_tensor_is_host_edge(subgraph, input1));
   assert(!thames_tensor_is_host_edge(subgraph, output));

   build_constants(subgraph, operation);

   emitter.buf = kernel;
   emitter.constants_slot = operation->constants_slot;

   emit_add(&emitter, subgraph, operation, input0, input1, output);
}
