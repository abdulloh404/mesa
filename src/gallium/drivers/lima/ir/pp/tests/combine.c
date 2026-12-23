/* SPDX-License-Identifier: MIT */

#include <stdio.h>
#include <string.h>

#include "../ppir.h"
#include "../codegen.h"
#include "lima_context.h"

uint32_t lima_debug;

static bool
check_encoding(ppir_instr *instr, const char *expected)
{
   ppir_compiler comp = {0};
   ppir_block block = {0};
   comp.prog = rzalloc(NULL, struct lima_fs_compiled_shader);
   if (!comp.prog)
      return false;
   list_inithead(&comp.block_list);
   list_addtail(&block.list, &comp.block_list);
   list_inithead(&block.instr_list);
   list_addtail(&instr->list, &block.instr_list);
   block.stop = true;
   bool pass = false;
   if (ppir_codegen_prog(&comp)) {
      FILE *fp = tmpfile();
      if (fp) {
         ppir_disassemble_instr(comp.prog->shader, 0, fp);
         rewind(fp);
         char output[256] = {0};
         if (fgets(output, sizeof(output), fp))
            pass = !strcmp(output, expected) && fgetc(fp) == EOF && !ferror(fp);
         if (!pass)
            fprintf(stderr, "expected: %sactual: %s", expected, output);
         fclose(fp);
      }
   }
   ralloc_free(comp.prog);
   return pass;
}

enum test_case {
   scalar_first,
   scalar_second,
   scalar_modifiers,
   vector_swizzle_and_mask,
   vector_absolute,
   vector_negate,
   no_scalar_operand,
   shifted_multiply,
   saturating_destination,
   pipeline_destination,
   branch_occupies_combiner,
   scalar_multiply_still_supported,
};

static bool
run_case(enum test_case test)
{
   ppir_alu_node mul = {0};
   ppir_instr instr = {0};
   ppir_reg vector = {.index = 4, .num_components = 4};
   ppir_node occupied = {0};
   mul.node.type = ppir_node_type_alu;
   mul.node.op = ppir_op_mul;
   mul.num_src = 2;
   mul.dest.type = ppir_target_ssa;
   mul.dest.ssa.num_components = 4;
   mul.dest.ssa.index = 8;
   mul.dest.write_mask = 0xf;
   mul.src[0].type = ppir_target_pipeline;
   mul.src[0].pipeline = ppir_pipeline_reg_uniform;
   mul.src[1].type = ppir_target_register;
   mul.src[1].reg = &vector;
   for (unsigned i = 0; i < 4; i++) {
      mul.src[0].swizzle[i] = 1;
      mul.src[1].swizzle[i] = i;
   }

   const char *expected = "mul.s2 $2 ^uniform.y $1, stop\n";
   switch (test) {
   case scalar_first:
      break;
   case scalar_modifiers:
      mul.src[0].absolute = true;
      mul.src[0].negate = true;
      expected = "mul.s2 $2 -abs(^uniform.y) $1, stop\n";
      FALLTHROUGH;
   case scalar_second: {
      ppir_src tmp = mul.src[0];
      mul.src[0] = mul.src[1];
      mul.src[1] = tmp;
      break;
   }
   case vector_swizzle_and_mask:
      mul.src[1].swizzle[0] = 2;
      mul.src[1].swizzle[2] = 0;
      mul.dest.write_mask = 7;
      expected = "mul.s2 $2.xyz ^uniform.y $1.zyxw, stop\n";
      break;
   case vector_absolute:
      mul.src[1].absolute = true;
      expected = NULL;
      break;
   case vector_negate:
      mul.src[1].negate = true;
      expected = NULL;
      break;
   case no_scalar_operand:
      mul.src[0].swizzle[1] = 2;
      expected = NULL;
      break;
   case shifted_multiply:
      mul.shift = 1;
      expected = NULL;
      break;
   case saturating_destination:
      mul.dest.modifier = ppir_outmod_clamp_fraction;
      expected = NULL;
      break;
   case pipeline_destination:
      mul.dest.type = ppir_target_pipeline;
      mul.dest.pipeline = ppir_pipeline_reg_vmul;
      instr.slots[PPIR_INSTR_SLOT_ALU_VEC_MUL] = &occupied;
      instr.slots[PPIR_INSTR_SLOT_ALU_SCL_MUL] = &occupied;
      expected = NULL;
      break;
   case branch_occupies_combiner:
      instr.slots[PPIR_INSTR_SLOT_BRANCH] = &occupied;
      expected = NULL;
      break;
   case scalar_multiply_still_supported:
      mul.dest.ssa.num_components = 1;
      mul.dest.write_mask = 1;
      expected = "mul.s2 $2.x ^uniform.y $1, stop\n";
      break;
   }

   bool inserted = ppir_instr_insert_node(&instr, &mul.node);
   bool combined = inserted && instr.slots[PPIR_INSTR_SLOT_ALU_COMBINE] == &mul.node;
   return expected ? combined && check_encoding(&instr, expected) : !combined;
}

int main(void)
{
   static const char *names[] = {
      "scalar first", "scalar second", "scalar modifiers", "swizzle and mask",
      "vector absolute", "vector negate", "no scalar", "shift", "saturate",
      "pipeline destination", "branch conflict", "scalar multiply",
   };
   unsigned failures = 0;
   for (unsigned i = 0; i < ARRAY_SIZE(names); i++) {
      bool pass = run_case(i);
      printf("%s: %s\n", pass ? "PASS" : "FAIL", names[i]);
      failures += !pass;
   }
   return failures ? 1 : 0;
}
