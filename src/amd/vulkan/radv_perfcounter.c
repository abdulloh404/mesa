/*
 * Copyright © 2021 Valve Corporation
 *
 * SPDX-License-Identifier: MIT
 */

#include <inttypes.h>

#include "tools/radv_sqtt.h"
#include "ac_perfcounter.h"
#include "amdgfxregs.h"
#include "radv_cs.h"
#include "radv_entrypoints.h"
#include "radv_perfcounter.h"
#include "sid.h"

static void
radv_emit_windowed_counters(struct radv_device *device, struct radv_cmd_stream *cs, bool enable)
{
   radeon_begin(cs);

   if (cs->hw_ip == AMD_IP_GFX) {
      radeon_event_write(enable ? V_028A90_PERFCOUNTER_START : V_028A90_PERFCOUNTER_STOP);
   }

   radeon_set_sh_reg(R_00B82C_COMPUTE_PERFCOUNT_ENABLE, S_00B82C_PERFCOUNT_ENABLE(enable));

   radeon_end();
}

static void
radv_perfcounter_emit_reset(struct radv_cmd_stream *cs)
{
   radeon_begin(cs);
   radeon_set_uconfig_reg(R_036020_CP_PERFMON_CNTL,
                          S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_DISABLE_AND_RESET));
   radeon_end();
}

static void
radv_perfcounter_emit_start(struct radv_cmd_stream *cs)
{
   radeon_begin(cs);
   radeon_set_uconfig_reg(R_036020_CP_PERFMON_CNTL, S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_START_COUNTING));
   radeon_end();
}

static void
radv_perfcounter_emit_stop(struct radv_cmd_stream *cs)
{
   radeon_begin(cs);
   radeon_set_uconfig_reg(R_036020_CP_PERFMON_CNTL, S_036020_PERFMON_STATE(V_036020_CP_PERFMON_STATE_STOP_COUNTING) |
                                                       S_036020_PERFMON_SAMPLE_ENABLE(1));
   radeon_end();
}

/* A counter's value is computed by a small stack program in reverse Polish
 * notation. A value on the stack is either a scalar or a vector with one
 * element per instance of a hardware block. The arithmetic operations pop
 * their operands (a, then b on top) and push the result of a op b, element by
 * element, with a scalar operand applying to every element of the other.
 * Division by zero yields zero, so that ratios of idle units read as zero
 * rather than NaN.
 */
enum radv_pc_op {
   /* Push the sum over all instances of the change of the register in arg. */
   RADV_PC_OP_SUM,
   /* Push the maximum over all instances of the end value of the register in arg. */
   RADV_PC_OP_MAX_END,
   /* Push the change of the register in arg as a vector over its instances. */
   RADV_PC_OP_INST,
   /* Push arg. */
   RADV_PC_OP_CONST,
   /* Push the GPU timestamp in arg, a radv_pc_timestamp, in ticks. */
   RADV_PC_OP_TIMESTAMP,
   /* Pop a vector and push the sum or the maximum of its elements. */
   RADV_PC_OP_REDUCE_SUM,
   RADV_PC_OP_REDUCE_MAX,
   RADV_PC_OP_ADD,
   RADV_PC_OP_SUB,
   RADV_PC_OP_MUL,
   RADV_PC_OP_DIV,
   RADV_PC_OP_MIN,
   RADV_PC_OP_MAX,
   /* Pop a, b and c, and push b where c is not zero and a elsewhere. */
   RADV_PC_OP_IFNZ,
};

/* The timestamps written around the commands of a query. They follow the
 * GPUTime counters of AMD's GPU Performance API: TOP_START is written when the
 * CP reaches the beginning of the query, before waiting for earlier commands,
 * BOTTOM_START once they are done and the counters start, and END once the
 * commands of the query are done.
 */
enum radv_pc_timestamp {
   RADV_PC_TIMESTAMP_TOP_START,
   RADV_PC_TIMESTAMP_BOTTOM_START,
   RADV_PC_TIMESTAMP_END,
   RADV_PC_TIMESTAMP_COUNT,
};

#define RADV_PC_MAX_STACK 8
/* The number of vector elements the stack can hold. */
#define RADV_PC_MAX_ELEMS 512

struct radv_pc_insn {
   enum radv_pc_op op;
   /* For SUM, MAX_END and INST, the register as CTR(block, selector) in
    * counter descriptions, and an index into the pool's registers in a query
    * pool.
    */
   uint32_t arg;
};

/* The instructions of each counter in a query pool. */
struct radv_pc_counter {
   unsigned first_insn;
   unsigned num_insns;
};

/* Where the samples of a register are stored in a query result. */
struct radv_pc_reg_layout {
   /* In units of uint64_t. */
   unsigned offset;
   unsigned num_instances;
};

#define S_REG_SEL(x)   ((x) & 0xFFFF)
#define S_REG_BLOCK(x) ((x) << 16)
#define G_REG_BLOCK(x) (((x) >> 16) & 0x7FFF)

/* Only append to this list, never insert into the middle or remove (but can rename).
 *
 * The invariant we're trying to get here is counters that have the same meaning, so
 * these can be shared between counters that have different implementations on different
 * GPUs, but should be unique within a GPU.
 */
enum radv_perfcounter_uuid {
   RADV_PC_UUID_GPU_CYCLES,
   RADV_PC_UUID_SHADER_WAVES,
   RADV_PC_UUID_SHADER_INSTRUCTIONS,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_VALU,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_SALU,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_VMEM_LOAD,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_SMEM_LOAD,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_VMEM_STORE,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_LDS,
   RADV_PC_UUID_SHADER_INSTRUCTIONS_GDS,
   RADV_PC_UUID_SHADER_VALU_BUSY,
   RADV_PC_UUID_SHADER_SALU_BUSY,
   RADV_PC_UUID_VRAM_READ_SIZE,
   RADV_PC_UUID_VRAM_WRITE_SIZE,
   RADV_PC_UUID_L0_CACHE_HIT_RATIO,
   RADV_PC_UUID_L1_CACHE_HIT_RATIO,
   RADV_PC_UUID_L2_CACHE_HIT_RATIO,
};

struct radv_perfcounter_desc {
   const struct radv_pc_insn *insns;
   unsigned num_insns;

   VkPerformanceCounterUnitKHR unit;

   char name[VK_MAX_DESCRIPTION_SIZE];
   char category[VK_MAX_DESCRIPTION_SIZE];
   char description[VK_MAX_DESCRIPTION_SIZE];
   uint8_t uuid[VK_UUID_SIZE];
};

/* Collects the counter descriptions. With descs and insns NULL, only counts them. */
struct radv_pc_desc_builder {
   const struct radv_physical_device *pdev;
   struct radv_perfcounter_desc *descs;
   struct radv_pc_insn *insns;
   unsigned num_descs;
   unsigned num_insns;
};

static unsigned
radv_pc_op_num_operands(enum radv_pc_op op)
{
   switch (op) {
   case RADV_PC_OP_SUM:
   case RADV_PC_OP_MAX_END:
   case RADV_PC_OP_INST:
   case RADV_PC_OP_CONST:
   case RADV_PC_OP_TIMESTAMP:
      return 0;
   case RADV_PC_OP_REDUCE_SUM:
   case RADV_PC_OP_REDUCE_MAX:
      return 1;
   case RADV_PC_OP_ADD:
   case RADV_PC_OP_SUB:
   case RADV_PC_OP_MUL:
   case RADV_PC_OP_DIV:
   case RADV_PC_OP_MIN:
   case RADV_PC_OP_MAX:
      return 2;
   case RADV_PC_OP_IFNZ:
      return 3;
   }
   UNREACHABLE("unhandled performance counter operation");
}

static bool
radv_pc_op_reads_reg(enum radv_pc_op op)
{
   return op == RADV_PC_OP_SUM || op == RADV_PC_OP_MAX_END || op == RADV_PC_OP_INST;
}

static unsigned
radv_pc_get_num_scoped_instances(const struct radv_physical_device *pdev, struct ac_pc_block *ac_block)
{
   unsigned num_instances = ac_block->num_scoped_instances;

   if (ac_block->b->b->flags & AC_PC_BLOCK_SE)
      num_instances *= pdev->info.max_se;
   if (ac_block->b->b->distribution == AC_PC_PER_SHADER_ARRAY)
      num_instances *= pdev->info.max_sa_per_se;

   return num_instances;
}

/* Checks that a program is well formed, that the hardware has the registers
 * it reads and that the widths of the operands of each operation agree. This
 * runs the program on the widths of the values rather than on the values,
 * mirroring how radv_pc_get_result() lays them out.
 */
static bool
radv_pc_program_is_valid(const struct radv_physical_device *pdev, const struct radv_pc_insn *insns, unsigned num_insns)
{
   unsigned widths[RADV_PC_MAX_STACK];
   unsigned depth = 0, num_elems = 0;

   for (unsigned i = 0; i < num_insns; ++i) {
      const struct radv_pc_insn *insn = &insns[i];
      const unsigned num_operands = radv_pc_op_num_operands(insn->op);
      unsigned width = 1, operand_elems = 0;

      if (depth < num_operands)
         return false;

      if (radv_pc_op_reads_reg(insn->op)) {
         struct ac_pc_block *ac_block = ac_pc_get_block(&pdev->ac_perfcounters, G_REG_BLOCK(insn->arg));

         if (!ac_block || S_REG_SEL(insn->arg) >= ac_block->b->selectors)
            return false;

         /* Blocks without select registers only have fake counters. */
         if (!ac_block->b->b->select0 && !ac_block->b->b->num_cfg_counters)
            return false;

         if (insn->op == RADV_PC_OP_INST)
            width = radv_pc_get_num_scoped_instances(pdev, ac_block);
      } else if (insn->op == RADV_PC_OP_TIMESTAMP && insn->arg >= RADV_PC_TIMESTAMP_COUNT) {
         return false;
      }

      for (unsigned j = depth - num_operands; j < depth; ++j) {
         operand_elems += widths[j];

         if (num_operands > 1 && widths[j] != 1) {
            if (width != 1 && width != widths[j])
               return false;
            width = widths[j];
         }
      }

      /* The result is computed above the operands before it replaces them. */
      if (num_elems + width > RADV_PC_MAX_ELEMS)
         return false;

      depth -= num_operands;
      num_elems -= operand_elems;

      if (depth == RADV_PC_MAX_STACK)
         return false;

      widths[depth++] = width;
      num_elems += width;
   }

   return depth == 1 && widths[0] == 1;
}

static void
radv_add_pc(struct radv_pc_desc_builder *b, VkPerformanceCounterUnitKHR unit, const char *name, const char *category,
            const char *description, const uint8_t uuid[VK_UUID_SIZE], const struct radv_pc_insn *insns,
            unsigned num_insns)
{
   assert(radv_pc_program_is_valid(b->pdev, insns, num_insns));

   if (b->descs) {
      struct radv_perfcounter_desc *desc = &b->descs[b->num_descs];

      memcpy(&b->insns[b->num_insns], insns, num_insns * sizeof(*insns));
      desc->insns = &b->insns[b->num_insns];
      desc->num_insns = num_insns;
      desc->unit = unit;
      snprintf(desc->name, sizeof(desc->name), "%s", name);
      snprintf(desc->category, sizeof(desc->category), "%s", category);
      snprintf(desc->description, sizeof(desc->description), "%s", description);
      memcpy(desc->uuid, uuid, VK_UUID_SIZE);
   }

   ++b->num_descs;
   b->num_insns += num_insns;
}

/* The UUID of a counter defined by RADV is "RADV", followed by zeros and its
 * radv_perfcounter_uuid in the last four bytes.
 */
static void
radv_pc_get_uuid(enum radv_perfcounter_uuid id, uint8_t uuid[VK_UUID_SIZE])
{
   const uint32_t id32 = id;

   memset(uuid, 0, VK_UUID_SIZE);
   memcpy(uuid, "RADV", 4);
   memcpy(&uuid[12], &id32, sizeof(id32));
}

#define ADD_PC(unit, name, category, description, uuid, ...)                                                           \
   do {                                                                                                                \
      const struct radv_pc_insn insns_[] = {__VA_ARGS__};                                                              \
      uint8_t uuid_[VK_UUID_SIZE];                                                                                     \
      radv_pc_get_uuid(RADV_PC_UUID_##uuid, uuid_);                                                                    \
      radv_add_pc(b, VK_PERFORMANCE_COUNTER_UNIT_##unit##_KHR, name, category, description, uuid_, insns_,             \
                  ARRAY_SIZE(insns_));                                                                                 \
   } while (0)

#define PC_SUM(reg)     {RADV_PC_OP_SUM, (reg)}
#define PC_MAX_END(reg) {RADV_PC_OP_MAX_END, (reg)}
#define PC_INST(reg)    {RADV_PC_OP_INST, (reg)}
#define PC_CONST(v)     {RADV_PC_OP_CONST, (v)}
#define PC_TIMESTAMP(t) {RADV_PC_OP_TIMESTAMP, RADV_PC_TIMESTAMP_##t}
#define PC_REDUCE_SUM   {RADV_PC_OP_REDUCE_SUM, 0}
#define PC_REDUCE_MAX   {RADV_PC_OP_REDUCE_MAX, 0}
#define PC_ADD          {RADV_PC_OP_ADD, 0}
#define PC_SUB          {RADV_PC_OP_SUB, 0}
#define PC_MUL          {RADV_PC_OP_MUL, 0}
#define PC_DIV          {RADV_PC_OP_DIV, 0}
#define PC_MIN          {RADV_PC_OP_MIN, 0}
#define PC_MAX          {RADV_PC_OP_MAX, 0}
#define PC_IFNZ         {RADV_PC_OP_IFNZ, 0}

/* 100 * a / b / c */
#define PC_PERCENT_DIVSCALE(a, b, c) PC_SUM(a), PC_SUM(b), PC_DIV, PC_CONST(c), PC_DIV, PC_CONST(100), PC_MUL
/* 100 * (req - miss) / req */
#define PC_HIT_PERCENT(miss, req) PC_SUM(req), PC_SUM(miss), PC_SUB, PC_SUM(req), PC_DIV, PC_CONST(100), PC_MUL
/* reg * bytes */
#define PC_BYTES(reg, bytes) PC_SUM(reg), PC_CONST(bytes), PC_MUL

#define CTR(block, ctr) (S_REG_BLOCK(block) | S_REG_SEL(ctr))

enum { GRBM_PERF_SEL_GUI_ACTIVE = CTR(GRBM, 2) };

enum { CPF_PERF_SEL_CPF_STAT_BUSY_GFX10 = CTR(CPF, 0x18) };

enum {
   GL1C_PERF_SEL_REQ = CTR(GL1C, 0xe),
   GL1C_PERF_SEL_REQ_MISS = CTR(GL1C, 0x12),
};

enum {
   GL2C_PERF_SEL_REQ = CTR(GL2C, 0x3),

   GL2C_PERF_SEL_MISS_GFX101 = CTR(GL2C, 0x23),
   GL2C_PERF_SEL_MC_WRREQ_GFX101 = CTR(GL2C, 0x4b),
   GL2C_PERF_SEL_EA_WRREQ_64B_GFX101 = CTR(GL2C, 0x4c),
   GL2C_PERF_SEL_EA_RDREQ_32B_GFX101 = CTR(GL2C, 0x59),
   GL2C_PERF_SEL_EA_RDREQ_64B_GFX101 = CTR(GL2C, 0x5a),
   GL2C_PERF_SEL_EA_RDREQ_96B_GFX101 = CTR(GL2C, 0x5b),
   GL2C_PERF_SEL_EA_RDREQ_128B_GFX101 = CTR(GL2C, 0x5c),

   GL2C_PERF_SEL_MISS_GFX103 = CTR(GL2C, 0x2b),
   GL2C_PERF_SEL_MC_WRREQ_GFX103 = CTR(GL2C, 0x53),
   GL2C_PERF_SEL_EA_WRREQ_64B_GFX103 = CTR(GL2C, 0x55),
   GL2C_PERF_SEL_EA_RDREQ_32B_GFX103 = CTR(GL2C, 0x63),
   GL2C_PERF_SEL_EA_RDREQ_64B_GFX103 = CTR(GL2C, 0x64),
   GL2C_PERF_SEL_EA_RDREQ_96B_GFX103 = CTR(GL2C, 0x65),
   GL2C_PERF_SEL_EA_RDREQ_128B_GFX103 = CTR(GL2C, 0x66),

   GL2C_PERF_SEL_MISS_GFX12 = CTR(GL2C, 0x2a),
   GL2C_PERF_SEL_EA_WRREQ_32B_GFX12 = CTR(GL2C, 0x71),
   GL2C_PERF_SEL_EA_WRREQ_64B_GFX12 = CTR(GL2C, 0x72),
   GL2C_PERF_SEL_EA_WRREQ_128B_GFX12 = CTR(GL2C, 0x73),
   GL2C_PERF_SEL_EA_WRREQ_256B_GFX12 = CTR(GL2C, 0x74),
   GL2C_PERF_SEL_EA_RDREQ_32B_GFX12 = CTR(GL2C, 0x92),
   GL2C_PERF_SEL_EA_RDREQ_64B_GFX12 = CTR(GL2C, 0x93),
   GL2C_PERF_SEL_EA_RDREQ_128B_GFX12 = CTR(GL2C, 0x94),
   GL2C_PERF_SEL_EA_RDREQ_256B_GFX12 = CTR(GL2C, 0x95),
};

enum {
   SQ_PERF_SEL_WAVES = CTR(SQ, 0x4),
   SQ_PERF_SEL_INSTS_ALL_GFX10 = CTR(SQ, 0x31),
   SQ_PERF_SEL_INSTS_GDS_GFX10 = CTR(SQ, 0x37),
   SQ_PERF_SEL_INSTS_LDS_GFX10 = CTR(SQ, 0x3b),
   SQ_PERF_SEL_INSTS_SALU_GFX10 = CTR(SQ, 0x3c),
   SQ_PERF_SEL_INSTS_SMEM_GFX10 = CTR(SQ, 0x3d),
   SQ_PERF_SEL_INSTS_VALU_GFX10 = CTR(SQ, 0x40),
   SQ_PERF_SEL_INSTS_TEX_LOAD_GFX10 = CTR(SQ, 0x45),
   SQ_PERF_SEL_INSTS_TEX_STORE_GFX10 = CTR(SQ, 0x46),
   SQ_PERF_SEL_INST_CYCLES_VALU_GFX10 = CTR(SQ, 0x75),
};

enum {
   SQ_PERF_SEL_WAVES_GFX11 = CTR(SQ, 0x14),
   SQ_PERF_SEL_INSTS_GDS_GFX11 = CTR(SQ_WGP, 0x36),
   SQ_PERF_SEL_INSTS_LDS_GFX11 = CTR(SQ_WGP, 0x39),
   SQ_PERF_SEL_INSTS_SALU_GFX11 = CTR(SQ_WGP, 0x3a),
   SQ_PERF_SEL_INSTS_SMEM_GFX11 = CTR(SQ_WGP, 0x3b),
   SQ_PERF_SEL_INSTS_VALU_GFX11 = CTR(SQ_WGP, 0x3e),
   SQ_PERF_SEL_INSTS_TEX_LOAD_GFX11 = CTR(SQ_WGP, 0x42),
   SQ_PERF_SEL_INSTS_TEX_STORE_GFX11 = CTR(SQ_WGP, 0x43),
   SQ_PERF_SEL_INST_CYCLES_VALU_GFX11 = CTR(SQ_WGP, 0x67),
};

enum {
   SQ_PERF_SEL_WAVES_GFX12 = CTR(SQ, 0x13),
   SQ_PERF_SEL_INSTS_LDS_GFX12 = CTR(SQ_WGP, 0x2d),
   SQ_PERF_SEL_INSTS_SALU_GFX12 = CTR(SQ_WGP, 0x2e),
   SQ_PERF_SEL_INSTS_SMEM_GFX12 = CTR(SQ_WGP, 0x2f),
   SQ_PERF_SEL_INSTS_VALU_GFX12 = CTR(SQ_WGP, 0x32),
   SQ_PERF_SEL_INSTS_TEX_LOAD_GFX12 = CTR(SQ_WGP, 0x36),
   SQ_PERF_SEL_INSTS_TEX_STORE_GFX12 = CTR(SQ_WGP, 0x37),
   SQ_PERF_SEL_INST_CYCLES_VALU_GFX12 = CTR(SQ_WGP, 0x63),
};

enum {
   TCP_PERF_SEL_REQ_GFX10 = CTR(TCP, 0x9),
   TCP_PERF_SEL_REQ_MISS_GFX10 = CTR(TCP, 0x12),
   TCP_PERF_SEL_REQ_MISS_GFX11 = CTR(TCP, 0x11),
};

#define NUM_SIMDS (pdev->info.compiler_info.num_simd_per_compute_unit * pdev->info.num_cu)
#define NUM_CUS   (pdev->info.num_cu)
/* The frequency of the GPU timestamps in Hz. */
#define TS_FREQ (pdev->info.clock_crystal_freq * 1000)

/* Adds a counter of AMD's GPU Performance API. Its definitions are written
 * for one chip of each generation, so skip the counters that read registers
 * other chips don't have or whose vector operands have different widths.
 */
#define ADD_GPA_PC(unit, name, category, description, uuid, ...)                                                       \
   do {                                                                                                                \
      const struct radv_pc_insn insns_[] = {__VA_ARGS__};                                                              \
      if (radv_pc_program_is_valid(b->pdev, insns_, ARRAY_SIZE(insns_)))                                               \
         radv_add_pc(b, VK_PERFORMANCE_COUNTER_UNIT_##unit##_KHR, name, category, description,                         \
                     (const uint8_t *)(uuid), insns_, ARRAY_SIZE(insns_));                                             \
   } while (0)

#include "radv_perfcounter_gpa.h"

static void
radv_query_perfcounter_descs(const struct radv_physical_device *pdev, struct radv_pc_desc_builder *b)
{
   ADD_PC(CYCLES, "GPU active cycles", "GRBM", "cycles the GPU is active processing a command buffer.", GPU_CYCLES,
          PC_MAX_END(GRBM_PERF_SEL_GUI_ACTIVE));

   if (pdev->info.gfx_level >= GFX12) {
      ADD_PC(GENERIC, "Waves", "Shaders", "Number of waves executed", SHADER_WAVES, PC_SUM(SQ_PERF_SEL_WAVES_GFX12));
      ADD_PC(GENERIC, "VALU Instructions", "Shaders", "Number of VALU Instructions executed", SHADER_INSTRUCTIONS_VALU,
             PC_SUM(SQ_PERF_SEL_INSTS_VALU_GFX12));
      ADD_PC(GENERIC, "SALU Instructions", "Shaders", "Number of SALU Instructions executed", SHADER_INSTRUCTIONS_SALU,
             PC_SUM(SQ_PERF_SEL_INSTS_SALU_GFX12));
      ADD_PC(GENERIC, "VMEM Load Instructions", "Shaders", "Number of VMEM load instructions executed",
             SHADER_INSTRUCTIONS_VMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_TEX_LOAD_GFX12));
      ADD_PC(GENERIC, "SMEM Load Instructions", "Shaders", "Number of SMEM load instructions executed",
             SHADER_INSTRUCTIONS_SMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_SMEM_GFX12));
      ADD_PC(GENERIC, "VMEM Store Instructions", "Shaders", "Number of VMEM store instructions executed",
             SHADER_INSTRUCTIONS_VMEM_STORE, PC_SUM(SQ_PERF_SEL_INSTS_TEX_STORE_GFX12));
      ADD_PC(GENERIC, "LDS Instructions", "Shaders", "Number of LDS Instructions executed", SHADER_INSTRUCTIONS_LDS,
             PC_SUM(SQ_PERF_SEL_INSTS_LDS_GFX12));

      ADD_PC(PERCENTAGE, "VALU Busy", "Shader Utilization", "Percentage of time the VALU units are busy",
             SHADER_VALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INST_CYCLES_VALU_GFX12, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
      ADD_PC(PERCENTAGE, "SALU Busy", "Shader Utilization", "Percentage of time the SALU units are busy",
             SHADER_SALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INSTS_SALU_GFX12, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
   } else if (pdev->info.gfx_level >= GFX11) {
      ADD_PC(GENERIC, "Waves", "Shaders", "Number of waves executed", SHADER_WAVES, PC_SUM(SQ_PERF_SEL_WAVES_GFX11));
      ADD_PC(GENERIC, "VALU Instructions", "Shaders", "Number of VALU Instructions executed", SHADER_INSTRUCTIONS_VALU,
             PC_SUM(SQ_PERF_SEL_INSTS_VALU_GFX11));
      ADD_PC(GENERIC, "SALU Instructions", "Shaders", "Number of SALU Instructions executed", SHADER_INSTRUCTIONS_SALU,
             PC_SUM(SQ_PERF_SEL_INSTS_SALU_GFX11));
      ADD_PC(GENERIC, "VMEM Load Instructions", "Shaders", "Number of VMEM load instructions executed",
             SHADER_INSTRUCTIONS_VMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_TEX_LOAD_GFX11));
      ADD_PC(GENERIC, "SMEM Load Instructions", "Shaders", "Number of SMEM load instructions executed",
             SHADER_INSTRUCTIONS_SMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_SMEM_GFX11));
      ADD_PC(GENERIC, "VMEM Store Instructions", "Shaders", "Number of VMEM store instructions executed",
             SHADER_INSTRUCTIONS_VMEM_STORE, PC_SUM(SQ_PERF_SEL_INSTS_TEX_STORE_GFX11));
      ADD_PC(GENERIC, "LDS Instructions", "Shaders", "Number of LDS Instructions executed", SHADER_INSTRUCTIONS_LDS,
             PC_SUM(SQ_PERF_SEL_INSTS_LDS_GFX11));
      ADD_PC(GENERIC, "GDS Instructions", "Shaders", "Number of GDS Instructions executed", SHADER_INSTRUCTIONS_GDS,
             PC_SUM(SQ_PERF_SEL_INSTS_GDS_GFX11));

      ADD_PC(PERCENTAGE, "VALU Busy", "Shader Utilization", "Percentage of time the VALU units are busy",
             SHADER_VALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INST_CYCLES_VALU_GFX11, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
      ADD_PC(PERCENTAGE, "SALU Busy", "Shader Utilization", "Percentage of time the SALU units are busy",
             SHADER_SALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INSTS_SALU_GFX11, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
   } else {
      ADD_PC(GENERIC, "Waves", "Shaders", "Number of waves executed", SHADER_WAVES, PC_SUM(SQ_PERF_SEL_WAVES));
      ADD_PC(GENERIC, "Instructions", "Shaders", "Number of Instructions executed", SHADER_INSTRUCTIONS,
             PC_SUM(SQ_PERF_SEL_INSTS_ALL_GFX10));
      ADD_PC(GENERIC, "VALU Instructions", "Shaders", "Number of VALU Instructions executed", SHADER_INSTRUCTIONS_VALU,
             PC_SUM(SQ_PERF_SEL_INSTS_VALU_GFX10));
      ADD_PC(GENERIC, "SALU Instructions", "Shaders", "Number of SALU Instructions executed", SHADER_INSTRUCTIONS_SALU,
             PC_SUM(SQ_PERF_SEL_INSTS_SALU_GFX10));
      ADD_PC(GENERIC, "VMEM Load Instructions", "Shaders", "Number of VMEM load instructions executed",
             SHADER_INSTRUCTIONS_VMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_TEX_LOAD_GFX10));
      ADD_PC(GENERIC, "SMEM Load Instructions", "Shaders", "Number of SMEM load instructions executed",
             SHADER_INSTRUCTIONS_SMEM_LOAD, PC_SUM(SQ_PERF_SEL_INSTS_SMEM_GFX10));
      ADD_PC(GENERIC, "VMEM Store Instructions", "Shaders", "Number of VMEM store instructions executed",
             SHADER_INSTRUCTIONS_VMEM_STORE, PC_SUM(SQ_PERF_SEL_INSTS_TEX_STORE_GFX10));
      ADD_PC(GENERIC, "LDS Instructions", "Shaders", "Number of LDS Instructions executed", SHADER_INSTRUCTIONS_LDS,
             PC_SUM(SQ_PERF_SEL_INSTS_LDS_GFX10));
      ADD_PC(GENERIC, "GDS Instructions", "Shaders", "Number of GDS Instructions executed", SHADER_INSTRUCTIONS_GDS,
             PC_SUM(SQ_PERF_SEL_INSTS_GDS_GFX10));

      ADD_PC(PERCENTAGE, "VALU Busy", "Shader Utilization", "Percentage of time the VALU units are busy",
             SHADER_VALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INST_CYCLES_VALU_GFX10, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
      ADD_PC(PERCENTAGE, "SALU Busy", "Shader Utilization", "Percentage of time the SALU units are busy",
             SHADER_SALU_BUSY,
             PC_PERCENT_DIVSCALE(SQ_PERF_SEL_INSTS_SALU_GFX10, CPF_PERF_SEL_CPF_STAT_BUSY_GFX10, NUM_SIMDS));
   }

   if (pdev->info.gfx_level >= GFX12) {
      ADD_PC(BYTES, "VRAM read size", "Memory", "Number of bytes read from VRAM", VRAM_READ_SIZE,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_32B_GFX12, 32), PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_64B_GFX12, 64), PC_ADD,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_128B_GFX12, 128), PC_ADD, PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_256B_GFX12, 256),
             PC_ADD);
      ADD_PC(BYTES, "VRAM write size", "Memory", "Number of bytes written to VRAM", VRAM_WRITE_SIZE,
             PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_32B_GFX12, 32), PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_64B_GFX12, 64), PC_ADD,
             PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_128B_GFX12, 128), PC_ADD, PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_256B_GFX12, 256),
             PC_ADD);
   } else if (pdev->info.gfx_level >= GFX10_3) {
      ADD_PC(BYTES, "VRAM read size", "Memory", "Number of bytes read from VRAM", VRAM_READ_SIZE,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_32B_GFX103, 32), PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_64B_GFX103, 64), PC_ADD,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_96B_GFX103, 96), PC_ADD, PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_128B_GFX103, 128),
             PC_ADD);
      /* MC_WRREQ counts every write request, including the 64-byte ones that
       * EA_WRREQ_64B also counts, so a 64-byte write only adds 32 bytes on top
       * of MC_WRREQ * 32.
       */
      ADD_PC(BYTES, "VRAM write size", "Memory", "Number of bytes written to VRAM", VRAM_WRITE_SIZE,
             PC_BYTES(GL2C_PERF_SEL_MC_WRREQ_GFX103, 32), PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_64B_GFX103, 32), PC_ADD);
   } else {
      ADD_PC(BYTES, "VRAM read size", "Memory", "Number of bytes read from VRAM", VRAM_READ_SIZE,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_32B_GFX101, 32), PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_64B_GFX101, 64), PC_ADD,
             PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_96B_GFX101, 96), PC_ADD, PC_BYTES(GL2C_PERF_SEL_EA_RDREQ_128B_GFX101, 128),
             PC_ADD);
      /* See the GFX10.3 case for why EA_WRREQ_64B is weighted by 32. */
      ADD_PC(BYTES, "VRAM write size", "Memory", "Number of bytes written to VRAM", VRAM_WRITE_SIZE,
             PC_BYTES(GL2C_PERF_SEL_MC_WRREQ_GFX101, 32), PC_BYTES(GL2C_PERF_SEL_EA_WRREQ_64B_GFX101, 32), PC_ADD);
   }

   if (pdev->info.gfx_level >= GFX11) {
      ADD_PC(PERCENTAGE, "L0 cache hit ratio", "Memory", "Hit ratio of L0 cache", L0_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(TCP_PERF_SEL_REQ_MISS_GFX11, TCP_PERF_SEL_REQ_GFX10));
   } else {
      ADD_PC(PERCENTAGE, "L0 cache hit ratio", "Memory", "Hit ratio of L0 cache", L0_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(TCP_PERF_SEL_REQ_MISS_GFX10, TCP_PERF_SEL_REQ_GFX10));
   }

   if (pdev->info.gfx_level < GFX12)
      ADD_PC(PERCENTAGE, "L1 cache hit ratio", "Memory", "Hit ratio of L1 cache", L1_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(GL1C_PERF_SEL_REQ_MISS, GL1C_PERF_SEL_REQ));

   if (pdev->info.gfx_level >= GFX12) {
      ADD_PC(PERCENTAGE, "L2 cache hit ratio", "Memory", "Hit ratio of L2 cache", L2_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(GL2C_PERF_SEL_MISS_GFX12, GL2C_PERF_SEL_REQ));
   } else if (pdev->info.gfx_level >= GFX10_3) {
      ADD_PC(PERCENTAGE, "L2 cache hit ratio", "Memory", "Hit ratio of L2 cache", L2_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(GL2C_PERF_SEL_MISS_GFX103, GL2C_PERF_SEL_REQ));
   } else {
      ADD_PC(PERCENTAGE, "L2 cache hit ratio", "Memory", "Hit ratio of L2 cache", L2_CACHE_HIT_RATIO,
             PC_HIT_PERCENT(GL2C_PERF_SEL_MISS_GFX101, GL2C_PERF_SEL_REQ));
   }

   radv_query_gpa_perfcounter_descs(pdev, b);
}

static bool
radv_init_perfcounter_descs(struct radv_physical_device *pdev)
{
   if (pdev->perfcounters)
      return true;

   struct radv_pc_desc_builder b = {.pdev = pdev};
   radv_query_perfcounter_descs(pdev, &b);

   /* The instructions are stored after the descriptions, in the same allocation. */
   struct radv_perfcounter_desc *descs = malloc(sizeof(*descs) * b.num_descs + sizeof(*b.insns) * b.num_insns);
   if (!descs)
      return false;

   b = (struct radv_pc_desc_builder){
      .pdev = pdev,
      .descs = descs,
      .insns = (struct radv_pc_insn *)(descs + b.num_descs),
   };
   radv_query_perfcounter_descs(pdev, &b);
   pdev->num_perfcounters = b.num_descs;
   pdev->perfcounters = descs;

   return true;
}

static int
cmp_uint32_t(const void *a, const void *b)
{
   uint32_t l = *(const uint32_t *)a;
   uint32_t r = *(const uint32_t *)b;

   return (l < r) ? -1 : (l > r) ? 1 : 0;
}

static VkResult
radv_get_counter_registers(const struct radv_physical_device *pdev, uint32_t num_indices, const uint32_t *indices,
                           unsigned *out_num_regs, uint32_t **out_regs)
{
   ASSERTED uint32_t num_counters = pdev->num_perfcounters;
   const struct radv_perfcounter_desc *descs = pdev->perfcounters;

   unsigned full_reg_cnt = 0;
   for (unsigned i = 0; i < num_indices; ++i) {
      assert(indices[i] < num_counters);
      full_reg_cnt += descs[indices[i]].num_insns;
   }

   uint32_t *regs = malloc(MAX2(full_reg_cnt, 1) * sizeof(uint32_t));
   if (!regs)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   unsigned reg_cnt = 0;
   for (unsigned i = 0; i < num_indices; ++i) {
      const struct radv_perfcounter_desc *desc = &descs[indices[i]];
      for (unsigned j = 0; j < desc->num_insns; ++j) {
         if (radv_pc_op_reads_reg(desc->insns[j].op))
            regs[reg_cnt++] = desc->insns[j].arg;
      }
   }

   qsort(regs, reg_cnt, sizeof(uint32_t), cmp_uint32_t);

   unsigned deduped_reg_cnt = 0;
   for (unsigned i = 0; i < reg_cnt; ++i) {
      if (i == 0 || regs[i] != regs[deduped_reg_cnt - 1])
         regs[deduped_reg_cnt++] = regs[i];
   }

   *out_num_regs = deduped_reg_cnt;
   *out_regs = regs;
   return VK_SUCCESS;
}

/* The number of counters of a block that can be sampled at the same time. */
static unsigned
radv_pc_block_num_counters(const struct ac_pc_block *block)
{
   return block->b->b->num_counters + block->b->b->num_cfg_counters;
}

static unsigned
radv_get_num_counter_passes(const struct radv_physical_device *pdev, unsigned num_regs, const uint32_t *regs)
{
   enum ac_pc_gpu_block prev_block = NUM_GPU_BLOCK;
   unsigned block_reg_count = 0;
   struct ac_pc_block *ac_block = NULL;
   unsigned passes_needed = 1;

   for (unsigned i = 0; i < num_regs; ++i) {
      enum ac_pc_gpu_block block = G_REG_BLOCK(regs[i]);

      if (block != prev_block) {
         block_reg_count = 0;
         prev_block = block;
         ac_block = ac_pc_get_block(&pdev->ac_perfcounters, block);
      }

      ++block_reg_count;

      passes_needed = MAX2(passes_needed, DIV_ROUND_UP(block_reg_count, radv_pc_block_num_counters(ac_block)));
   }

   return passes_needed;
}

void
radv_pc_deinit_query_pool(struct radv_pc_query_pool *pool)
{
   free(pool->counters);
   free(pool->insns);
   free(pool->reg_layouts);
   free(pool->pc_regs);
}

VkResult
radv_pc_init_query_pool(struct radv_physical_device *pdev, const VkQueryPoolCreateInfo *pCreateInfo,
                        struct radv_pc_query_pool *pool)
{
   const VkQueryPoolPerformanceCreateInfoKHR *perf_info =
      vk_find_struct_const(pCreateInfo->pNext, QUERY_POOL_PERFORMANCE_CREATE_INFO_KHR);
   VkResult result;

   if (!radv_init_perfcounter_descs(pdev))
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   result = radv_get_counter_registers(pdev, perf_info->counterIndexCount, perf_info->pCounterIndices,
                                       &pool->num_pc_regs, &pool->pc_regs);
   if (result != VK_SUCCESS)
      return result;

   pool->num_passes = radv_get_num_counter_passes(pdev, pool->num_pc_regs, pool->pc_regs);

   pool->reg_layouts = malloc(MAX2(pool->num_pc_regs, 1) * sizeof(*pool->reg_layouts));
   if (!pool->reg_layouts)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   unsigned offset = 0;
   for (unsigned i = 0; i < pool->num_pc_regs; ++i) {
      enum ac_pc_gpu_block block = G_REG_BLOCK(pool->pc_regs[i]);
      struct ac_pc_block *ac_block = ac_pc_get_block(&pdev->ac_perfcounters, block);
      unsigned num_scoped_instances = radv_pc_get_num_scoped_instances(pdev, ac_block);

      pool->reg_layouts[i] = (struct radv_pc_reg_layout){
         .offset = offset / sizeof(uint64_t),
         .num_instances = num_scoped_instances,
      };
      offset += sizeof(uint64_t) * 2 * num_scoped_instances;
   }

   pool->uses_timestamps = false;
   for (unsigned i = 0; i < perf_info->counterIndexCount; ++i) {
      const struct radv_perfcounter_desc *desc = &pdev->perfcounters[perf_info->pCounterIndices[i]];

      for (unsigned j = 0; j < desc->num_insns; ++j) {
         if (desc->insns[j].op == RADV_PC_OP_TIMESTAMP)
            pool->uses_timestamps = true;
      }
   }

   pool->timestamp_offset = offset / sizeof(uint64_t);
   if (pool->uses_timestamps)
      offset += sizeof(uint64_t) * RADV_PC_TIMESTAMP_COUNT;

   /* allow an uint32_t per pass to signal completion. */
   pool->b.stride = offset + 8 * pool->num_passes;

   pool->num_counters = perf_info->counterIndexCount;
   pool->counters = malloc(pool->num_counters * sizeof(*pool->counters));
   if (!pool->counters)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   unsigned num_insns = 0;
   for (unsigned i = 0; i < pool->num_counters; ++i)
      num_insns += pdev->perfcounters[perf_info->pCounterIndices[i]].num_insns;

   pool->insns = malloc(MAX2(num_insns, 1) * sizeof(*pool->insns));
   if (!pool->insns)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   /* Copy the programs of the counters, with registers replaced by their index in pc_regs. */
   num_insns = 0;
   for (unsigned i = 0; i < pool->num_counters; ++i) {
      const struct radv_perfcounter_desc *desc = &pdev->perfcounters[perf_info->pCounterIndices[i]];

      pool->counters[i] = (struct radv_pc_counter){
         .first_insn = num_insns,
         .num_insns = desc->num_insns,
      };

      for (unsigned j = 0; j < desc->num_insns; ++j) {
         struct radv_pc_insn insn = desc->insns[j];

         if (radv_pc_op_reads_reg(insn.op)) {
            const uint32_t *reg = bsearch(&insn.arg, pool->pc_regs, pool->num_pc_regs, sizeof(uint32_t), cmp_uint32_t);
            assert(reg);
            insn.arg = reg - pool->pc_regs;
         }

         pool->insns[num_insns++] = insn;
      }
   }

   return VK_SUCCESS;
}

static void
radv_pc_emit_block_instance_read(struct radv_cmd_buffer *cmd_buffer, struct ac_pc_block *block, unsigned count,
                                 uint64_t va)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct ac_pc_block_base *regs = block->b->b;
   struct radv_cmd_stream *cs = cmd_buffer->cs;

   assert(regs->select0 || regs->num_cfg_counters);
   for (unsigned idx = 0; idx < count; ++idx) {
      unsigned lo, hi = 0;

      if (idx < regs->num_counters) {
         lo = regs->counters ? regs->counters[idx] : regs->counter0_lo + idx * 8;
         if (regs->counters_hi)
            hi = regs->counters_hi[idx];
      } else {
         /* The config style counters share a single pair of result registers. */
         radeon_begin(cs);
         radeon_set_uconfig_perfctr_reg(pdev->info.gfx_level, cs->hw_ip, regs->cfg_cntl,
                                        S_036814_PERF_COUNTER_SELECT(idx - regs->num_counters));
         radeon_end();
         lo = regs->cfg_counter_lo;
      }

      if (hi) {
         ac_emit_cp_copy_data(cs->b, COPY_DATA_PERF, COPY_DATA_TC_L2, lo >> 2, va, AC_CP_COPY_DATA_WR_CONFIRM, false);
         ac_emit_cp_copy_data(cs->b, COPY_DATA_PERF, COPY_DATA_TC_L2, hi >> 2, va + 4, AC_CP_COPY_DATA_WR_CONFIRM,
                              false);
      } else {
         ac_emit_cp_copy_data(cs->b, COPY_DATA_PERF, COPY_DATA_TC_L2, lo >> 2, va,
                              AC_CP_COPY_DATA_WR_CONFIRM | AC_CP_COPY_DATA_COUNT_SEL, false);
      }

      va += sizeof(uint64_t) * 2 * radv_pc_get_num_scoped_instances(pdev, block);
   }
}

/* Start, or stop and optionally clear, the config style counters of the blocks that use them. */
static void
radv_pc_emit_cfg_counters(struct radv_cmd_buffer *cmd_buffer, struct radv_pc_query_pool *pool, bool enable, bool clear)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_cmd_stream *cs = cmd_buffer->cs;

   for (unsigned i = 0; i < pool->num_pc_regs;) {
      enum ac_pc_gpu_block block = G_REG_BLOCK(pool->pc_regs[i]);
      struct ac_pc_block *ac_block = ac_pc_get_block(&pdev->ac_perfcounters, block);
      struct ac_pc_block_base *regs = ac_block->b->b;

      unsigned cnt = 1;
      while (cnt < pool->num_pc_regs - i && block == G_REG_BLOCK(pool->pc_regs[i + cnt]))
         ++cnt;

      /* Only blocks with more registers than select style counters use their config style counters. */
      if (regs->num_cfg_counters && cnt > regs->num_counters) {
         radeon_begin(cs);
         radeon_set_uconfig_perfctr_reg(pdev->info.gfx_level, cs->hw_ip, regs->cfg_cntl,
                                        S_036814_ENABLE_ANY(enable) | S_036814_CLEAR_ALL(clear));
         radeon_end();
      }

      i += cnt;
   }
}

static void
radv_pc_sample_block(struct radv_cmd_buffer *cmd_buffer, struct ac_pc_block *block, unsigned count, uint64_t va)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   const bool per_sa = block->b->b->distribution == AC_PC_PER_SHADER_ARRAY;
   unsigned se_end = 1, sa_end = 1;
   if (block->b->b->flags & AC_PC_BLOCK_SE)
      se_end = pdev->info.max_se;
   if (per_sa)
      sa_end = pdev->info.max_sa_per_se;

   for (unsigned se = 0; se < se_end; ++se) {
      for (unsigned sa = 0; sa < sa_end; ++sa) {
         for (unsigned instance = 0; instance < block->num_scoped_instances; ++instance) {
            ac_pc_emit_instance(cmd_buffer->cs->b, se, per_sa ? (int)sa : -1,
                                ac_pc_get_instance_index(&pdev->info, block, instance));
            radv_pc_emit_block_instance_read(cmd_buffer, block, count, va);
            va += sizeof(uint64_t) * 2;
         }
      }
   }
}

static void
radv_pc_wait_idle(struct radv_cmd_buffer *cmd_buffer)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_cmd_stream *cs = cmd_buffer->cs;

   enum ac_barrier_flags flush_bits = AC_BARRIER_SYNC_CS | AC_BARRIER_SYNC_VS | AC_BARRIER_SYNC_PS |
                                      AC_BARRIER_SYNC_AND_INV_CB | AC_BARRIER_SYNC_AND_INV_DB | AC_BARRIER_PFP_SYNC_ME;
   enum ac_rgp_flush_bits sqtt_flush_bits = 0;

   radv_cs_emit_cache_flush(device->ws, cs, pdev->info.gfx_level, &cmd_buffer->eop_fence_idx, cmd_buffer->eop_fence_va,
                            flush_bits, &sqtt_flush_bits, AC_PWS_ACQUIRE_POINT_PFP, 0);
}

/**
 * On GFX12, the GRBM module in SQG is re-designed and the order of CP write/read transactions
 * cannot be guaranteed. That can potentially break the usage of the perf counter in legacy mode.
 * Since the read can be ahead of the write, wrong perf counters results may be reported. The
 * workaround is to wait for DISABLE_ME1PIPE3_PERF to bet set after sampling.
 */
static void
radv_gfx12_emit_sq_sync_wa(struct radv_cmd_buffer *cmd_buffer, bool disable)
{
   const struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_cmd_stream *cs = cmd_buffer->cs;
   const uint32_t value = 0x7f /* all shaders */ | S_036760_DISABLE_ME1PIPE3_PERF(disable);

   if (pdev->info.gfx_level != GFX12)
      return;

   for (unsigned se = 0; se < pdev->info.max_se; se++) {
      ac_pc_emit_instance(cs->b, se, -1, -1);

      radeon_begin(cs);
      radeon_set_uconfig_reg(R_036760_SQG_PERFCOUNTER_CTRL, value);

      /* Wait for DISABLE_ME1PIPE3_PERF to be set. */
      radeon_emit(PKT3(PKT3_WAIT_REG_MEM, 5, 0));
      radeon_emit(WAIT_REG_MEM_EQUAL); /* register space */
      radeon_emit(R_036760_SQG_PERFCOUNTER_CTRL >> 2);
      radeon_emit(0);
      radeon_emit(value);      /* reference value */
      radeon_emit(0xffffffff); /* mask */
      radeon_emit(4);          /* poll interval */
      radeon_end();
   }

   ac_pc_emit_instance(cs->b, -1, -1, -1);
}

static void
radv_pc_stop_and_sample(struct radv_cmd_buffer *cmd_buffer, struct radv_pc_query_pool *pool, uint64_t va, bool end)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_cmd_stream *cs = cmd_buffer->cs;

   ac_pc_emit_sample(cs->b);
   radv_pc_wait_idle(cmd_buffer);
   ac_pc_emit_instance(cs->b, -1, -1, -1);
   radv_emit_windowed_counters(device, cs, false);
   radv_perfcounter_emit_stop(cs);
   radv_pc_emit_cfg_counters(cmd_buffer, pool, false, !end);

   radv_gfx12_emit_sq_sync_wa(cmd_buffer, !end);

   for (unsigned pass = 0; pass < pool->num_passes; ++pass) {
      uint64_t pred_va = radv_buffer_get_va(device->perf_counter_bo) + PERF_CTR_BO_PASS_OFFSET + 8 * pass;
      uint64_t reg_va = va + (end ? 8 : 0);

      ac_emit_cp_cond_exec(cs->b, pdev->info.gfx_level, pred_va, 0, false);

      uint32_t *skip_dwords = cs->b->buf + (cs->b->cdw - 1);

      for (unsigned i = 0; i < pool->num_pc_regs;) {
         enum ac_pc_gpu_block block = G_REG_BLOCK(pool->pc_regs[i]);
         struct ac_pc_block *ac_block = ac_pc_get_block(&pdev->ac_perfcounters, block);
         unsigned offset = radv_pc_block_num_counters(ac_block) * pass;
         unsigned num_scoped_instances = radv_pc_get_num_scoped_instances(pdev, ac_block);

         unsigned cnt = 1;
         while (cnt < pool->num_pc_regs - i && block == G_REG_BLOCK(pool->pc_regs[i + cnt]))
            ++cnt;

         if (offset < cnt) {
            unsigned pass_reg_cnt = MIN2(cnt - offset, radv_pc_block_num_counters(ac_block));
            radv_pc_sample_block(cmd_buffer, ac_block, pass_reg_cnt,
                                 reg_va + offset * num_scoped_instances * sizeof(uint64_t) * 2);
         }

         i += cnt;
         reg_va += num_scoped_instances * sizeof(uint64_t) * 2 * cnt;
      }

      if (end) {
         uint64_t signal_va = va + pool->b.stride - 8 - 8 * pass;

         ac_emit_cp_write_data_imm(cs->b, V_371_MICRO_ENGINE, signal_va, 1);
      }

      *skip_dwords = cs->b->buf + cs->b->cdw - skip_dwords - 1;
   }

   ac_pc_emit_instance(cs->b, -1, -1, -1);
}

static void
radv_pc_write_timestamp(struct radv_cmd_buffer *cmd_buffer, struct radv_pc_query_pool *pool, uint64_t va,
                        enum radv_pc_timestamp timestamp)
{
   if (!pool->uses_timestamps)
      return;

   radv_write_timestamp(cmd_buffer, va + (pool->timestamp_offset + timestamp) * sizeof(uint64_t),
                        timestamp == RADV_PC_TIMESTAMP_TOP_START ? VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT
                                                                 : VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT);
}

void
radv_pc_begin_query(struct radv_cmd_buffer *cmd_buffer, struct radv_pc_query_pool *pool, uint64_t va)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   struct radv_cmd_stream *cs = cmd_buffer->cs;
   const struct radv_physical_device *pdev = radv_device_physical(device);
   ASSERTED unsigned cdw_max;

   cmd_buffer->queue_state.uses_perf_counters = true;

   /* Per sampled register instance, counted twice in the stride: GRBM_GFX_INDEX, RSLT_CNTL, and two COPY_DATA. */
   cdw_max = radeon_check_space(device->ws, cs->b,
                                256 +                       /* Random one time stuff */
                                   16 * pdev->info.max_se + /* GFX12 SQG timing-race WA */
                                   2 * 28 +                 /* Timestamps */
                                   10 * pool->num_passes +  /* COND_EXECs */
                                   pool->b.stride / 8 * (5 + 14));

   radv_cs_add_buffer(device->ws, cs->b, pool->b.bo);
   radv_cs_add_buffer(device->ws, cs->b, device->perf_counter_bo);

   radv_pc_write_timestamp(cmd_buffer, pool, va, RADV_PC_TIMESTAMP_TOP_START);

   uint64_t perf_ctr_va = radv_buffer_get_va(device->perf_counter_bo) + PERF_CTR_BO_FENCE_OFFSET;
   ac_emit_cp_write_data_imm(cs->b, V_371_MICRO_ENGINE, perf_ctr_va, 0);

   radv_pc_wait_idle(cmd_buffer);
   radv_perfcounter_emit_reset(cs);
   ac_emit_cp_inhibit_clockgating(cs->b, pdev->info.gfx_level, true);
   ac_emit_cp_spi_config_cntl(cs->b, pdev->info.gfx_level, true);
   ac_pc_emit_shaders(pdev->info.gfx_level, cs->b, 0x7f);

   for (unsigned pass = 0; pass < pool->num_passes; ++pass) {
      uint64_t pred_va = radv_buffer_get_va(device->perf_counter_bo) + PERF_CTR_BO_PASS_OFFSET + 8 * pass;

      ac_emit_cp_cond_exec(cs->b, pdev->info.gfx_level, pred_va, 0, false);

      uint32_t *skip_dwords = cs->b->buf + (cs->b->cdw - 1);

      for (unsigned i = 0; i < pool->num_pc_regs;) {
         enum ac_pc_gpu_block block = G_REG_BLOCK(pool->pc_regs[i]);
         struct ac_pc_block *ac_block = ac_pc_get_block(&pdev->ac_perfcounters, block);
         unsigned offset = radv_pc_block_num_counters(ac_block) * pass;

         unsigned cnt = 1;
         while (cnt < pool->num_pc_regs - i && block == G_REG_BLOCK(pool->pc_regs[i + cnt]))
            ++cnt;

         if (offset < cnt) {
            unsigned pass_reg_cnt = MIN2(cnt - offset, radv_pc_block_num_counters(ac_block));
            ac_pc_emit_select(pdev->info.gfx_level, cs->hw_ip, cs->b, ac_block,
                              pass_reg_cnt, pool->pc_regs + i + offset);
         }

         i += cnt;
      }

      *skip_dwords = cs->b->buf + cs->b->cdw - skip_dwords - 1;
   }

   ac_pc_emit_instance(cs->b, -1, -1, -1);

   /* The following sequence actually starts the perfcounters. */

   radv_pc_stop_and_sample(cmd_buffer, pool, va, false);
   radv_perfcounter_emit_start(cs);
   radv_emit_windowed_counters(device, cs, true);
   radv_pc_emit_cfg_counters(cmd_buffer, pool, true, false);

   radv_pc_write_timestamp(cmd_buffer, pool, va, RADV_PC_TIMESTAMP_BOTTOM_START);

   assert(cs->b->cdw <= cdw_max);
}

void
radv_pc_end_query(struct radv_cmd_buffer *cmd_buffer, struct radv_pc_query_pool *pool, uint64_t va)
{
   struct radv_device *device = radv_cmd_buffer_device(cmd_buffer);
   const struct radv_physical_device *pdev = radv_device_physical(device);
   struct radv_cmd_stream *cs = cmd_buffer->cs;
   ASSERTED unsigned cdw_max;

   /* Per sampled register instance, counted twice in the stride: GRBM_GFX_INDEX, RSLT_CNTL, and two COPY_DATA. */
   cdw_max = radeon_check_space(device->ws, cs->b,
                                256 + /* Reserved for things that don't scale with passes/counters */
                                   16 * pdev->info.max_se + /* GFX12 SQG timing-race WA */
                                   28 +                     /* Timestamp */
                                   5 * pool->num_passes +   /* COND_EXECs */
                                   pool->b.stride / 8 * 14);

   radv_cs_add_buffer(device->ws, cs->b, pool->b.bo);
   radv_cs_add_buffer(device->ws, cs->b, device->perf_counter_bo);

   radv_pc_write_timestamp(cmd_buffer, pool, va, RADV_PC_TIMESTAMP_END);

   uint64_t perf_ctr_va = radv_buffer_get_va(device->perf_counter_bo) + PERF_CTR_BO_FENCE_OFFSET;
   radv_cs_emit_write_event_eop(cs, pdev->info.gfx_level, V_028A90_BOTTOM_OF_PIPE_TS, 0, EOP_DST_SEL_MEM,
                                EOP_INT_SEL_SEND_DATA_AFTER_WR_CONFIRM, EOP_DATA_SEL_VALUE_32BIT, perf_ctr_va, 1,
                                cmd_buffer->eop_fence_va);
   ac_emit_cp_wait_mem(cs->b, perf_ctr_va, 1, 0xffffffff, WAIT_REG_MEM_EQUAL);

   radv_pc_wait_idle(cmd_buffer);
   radv_pc_stop_and_sample(cmd_buffer, pool, va, true);
   radv_perfcounter_emit_reset(cs);
   ac_emit_cp_spi_config_cntl(cs->b, pdev->info.gfx_level, false);
   ac_emit_cp_inhibit_clockgating(cs->b, pdev->info.gfx_level, false);

   assert(cs->b->cdw <= cdw_max);
}

static uint64_t
radv_pc_sum_reg(const struct radv_pc_reg_layout *layout, const uint64_t *data)
{
   uint64_t result = 0;

   for (unsigned i = 0; i < layout->num_instances; ++i)
      result += data[layout->offset + 2 * i + 1] - data[layout->offset + 2 * i];

   return result;
}

static uint64_t
radv_pc_max_reg(const struct radv_pc_reg_layout *layout, const uint64_t *data)
{
   uint64_t result = 0;

   for (unsigned i = 0; i < layout->num_instances; ++i)
      result = MAX2(result, data[layout->offset + 2 * i + 1]);

   return result;
}

static double
radv_pc_apply(enum radv_pc_op op, double a, double b, double c)
{
   switch (op) {
   case RADV_PC_OP_ADD:
      return a + b;
   case RADV_PC_OP_SUB:
      return a - b;
   case RADV_PC_OP_MUL:
      return a * b;
   case RADV_PC_OP_DIV:
      return b != 0.0 ? a / b : 0.0;
   case RADV_PC_OP_MIN:
      return MIN2(a, b);
   case RADV_PC_OP_MAX:
      return MAX2(a, b);
   case RADV_PC_OP_IFNZ:
      return c != 0.0 ? b : a;
   default:
      UNREACHABLE("unhandled performance counter operation");
   }
}

static double
radv_pc_get_result(const struct radv_pc_query_pool *pool, const struct radv_pc_counter *counter, const uint64_t *data)
{
   /* Value i of the stack is elems[start[i]] to elems[start[i + 1] - 1]. */
   double elems[RADV_PC_MAX_ELEMS];
   unsigned start[RADV_PC_MAX_STACK + 1] = {0};
   unsigned depth = 0;

   for (unsigned i = 0; i < counter->num_insns; ++i) {
      const struct radv_pc_insn *insn = &pool->insns[counter->first_insn + i];
      const unsigned num_operands = radv_pc_op_num_operands(insn->op);
      const unsigned first = depth - num_operands;
      double *result = &elems[start[depth]];
      unsigned width = 1;

      switch (insn->op) {
      case RADV_PC_OP_SUM:
         result[0] = radv_pc_sum_reg(&pool->reg_layouts[insn->arg], data);
         break;
      case RADV_PC_OP_MAX_END:
         result[0] = radv_pc_max_reg(&pool->reg_layouts[insn->arg], data);
         break;
      case RADV_PC_OP_INST: {
         const struct radv_pc_reg_layout *layout = &pool->reg_layouts[insn->arg];

         width = layout->num_instances;
         for (unsigned j = 0; j < width; ++j)
            result[j] = data[layout->offset + 2 * j + 1] - data[layout->offset + 2 * j];
         break;
      }
      case RADV_PC_OP_CONST:
         result[0] = insn->arg;
         break;
      case RADV_PC_OP_TIMESTAMP:
         result[0] = data[pool->timestamp_offset + insn->arg];
         break;
      case RADV_PC_OP_REDUCE_SUM:
         result[0] = 0.0;
         for (unsigned j = start[first]; j < start[depth]; ++j)
            result[0] += elems[j];
         break;
      case RADV_PC_OP_REDUCE_MAX:
         result[0] = elems[start[first]];
         for (unsigned j = start[first] + 1; j < start[depth]; ++j)
            result[0] = MAX2(result[0], elems[j]);
         break;
      default: {
         double operands[3] = {0};

         for (unsigned j = first; j < depth; ++j)
            width = MAX2(width, start[j + 1] - start[j]);

         for (unsigned e = 0; e < width; ++e) {
            for (unsigned j = first; j < depth; ++j) {
               /* A scalar operand applies to every element. */
               unsigned index = start[j + 1] - start[j] == 1 ? 0 : e;
               operands[j - first] = elems[start[j] + index];
            }
            result[e] = radv_pc_apply(insn->op, operands[0], operands[1], operands[2]);
         }
         break;
      }
      }

      /* Replace the operands with the result. */
      memmove(&elems[start[first]], result, width * sizeof(*result));
      depth = first + 1;
      start[depth] = start[first] + width;
   }

   assert(depth == 1 && start[1] == 1);
   return elems[0];
}

void
radv_pc_get_results(const struct radv_pc_query_pool *pc_pool, const uint64_t *data, void *out)
{
   union VkPerformanceCounterResultKHR *pc_result = out;

   for (unsigned i = 0; i < pc_pool->num_counters; ++i)
      pc_result[i].float64 = radv_pc_get_result(pc_pool, &pc_pool->counters[i], data);
}

VKAPI_ATTR VkResult VKAPI_CALL
radv_EnumeratePhysicalDeviceQueueFamilyPerformanceQueryCountersKHR(
   VkPhysicalDevice physicalDevice, uint32_t queueFamilyIndex, uint32_t *pCounterCount,
   VkPerformanceCounterKHR *pCounters, VkPerformanceCounterDescriptionKHR *pCounterDescriptions)
{
   VK_FROM_HANDLE(radv_physical_device, pdev, physicalDevice);

   if (vk_queue_to_radv(pdev, queueFamilyIndex) != RADV_QUEUE_GENERAL) {
      *pCounterCount = 0;
      return VK_SUCCESS;
   }

   if (!radv_init_perfcounter_descs(pdev))
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   uint32_t counter_cnt = pdev->num_perfcounters;
   const struct radv_perfcounter_desc *descs = pdev->perfcounters;

   if (!pCounters && !pCounterDescriptions) {
      *pCounterCount = counter_cnt;
      return VK_SUCCESS;
   }

   VkResult result = counter_cnt > *pCounterCount ? VK_INCOMPLETE : VK_SUCCESS;
   counter_cnt = MIN2(counter_cnt, *pCounterCount);
   *pCounterCount = counter_cnt;

   for (uint32_t i = 0; i < counter_cnt; ++i) {
      if (pCounters) {
         pCounters[i].sType = VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_KHR;
         pCounters[i].unit = descs[i].unit;
         pCounters[i].scope = VK_PERFORMANCE_COUNTER_SCOPE_COMMAND_KHR;
         pCounters[i].storage = VK_PERFORMANCE_COUNTER_STORAGE_FLOAT64_KHR;

         memcpy(pCounters[i].uuid, descs[i].uuid, sizeof(pCounters[i].uuid));
      }

      if (pCounterDescriptions) {
         pCounterDescriptions[i].sType = VK_STRUCTURE_TYPE_PERFORMANCE_COUNTER_DESCRIPTION_KHR;
         pCounterDescriptions[i].flags = VK_PERFORMANCE_COUNTER_DESCRIPTION_CONCURRENTLY_IMPACTED_BIT_KHR;
         strcpy(pCounterDescriptions[i].name, descs[i].name);
         strcpy(pCounterDescriptions[i].category, descs[i].category);
         strcpy(pCounterDescriptions[i].description, descs[i].description);
      }
   }
   return result;
}

VKAPI_ATTR void VKAPI_CALL
radv_GetPhysicalDeviceQueueFamilyPerformanceQueryPassesKHR(
   VkPhysicalDevice physicalDevice, const VkQueryPoolPerformanceCreateInfoKHR *pPerformanceQueryCreateInfo,
   uint32_t *pNumPasses)
{
   VK_FROM_HANDLE(radv_physical_device, pdev, physicalDevice);

   if (pPerformanceQueryCreateInfo->counterIndexCount == 0) {
      *pNumPasses = 0;
      return;
   }

   if (!radv_init_perfcounter_descs(pdev)) {
      /* Can't return an error, so log */
      fprintf(stderr, "radv: Failed to init perf counters\n");
      *pNumPasses = 1;
      return;
   }

   assert(vk_queue_to_radv(pdev, pPerformanceQueryCreateInfo->queueFamilyIndex) == RADV_QUEUE_GENERAL);

   unsigned num_regs = 0;
   uint32_t *regs = NULL;
   VkResult result = radv_get_counter_registers(pdev, pPerformanceQueryCreateInfo->counterIndexCount,
                                                pPerformanceQueryCreateInfo->pCounterIndices, &num_regs, &regs);
   if (result != VK_SUCCESS) {
      /* Can't return an error, so log */
      fprintf(stderr, "radv: Failed to allocate memory for perf counters\n");
   }

   *pNumPasses = radv_get_num_counter_passes(pdev, num_regs, regs);
   free(regs);
}
