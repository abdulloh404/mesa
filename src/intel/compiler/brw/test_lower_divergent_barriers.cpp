/* SPDX-License-Identifier: MIT */

#include "nir/tests/nir_test.h"

#include "brw_nir.h"
#include "dev/intel_device_info.h"

class divergent_barriers_test : public nir_test {
protected:
   divergent_barriers_test()
      : nir_test("divergent_barriers_test")
   {
      set_platform(0x56a1);

      b->shader->info.workgroup_size[0] = 64;
      b->shader->info.workgroup_size[1] = 1;
      b->shader->info.workgroup_size[2] = 1;
      b->shader->info.min_subgroup_size = 8;
      b->shader->info.max_subgroup_size = 32;
      b->shader->info.uses_control_barrier = true;

      out = nir_variable_create(b->shader, nir_var_mem_shared,
                                glsl_array_type(glsl_uint_type(), 8, 4),
                                "out");
      index = nir_load_local_invocation_index(b);
      uniform = nir_channel(b, nir_load_workgroup_id(b), 0);
      divergent_cond = nir_ult_imm(b, index, 10);
      uniform_cond = nir_ult_imm(b, uniform, 10);
   }

   void set_platform(int pci_id)
   {
      ASSERT_TRUE(intel_get_device_info_from_pci_id(pci_id, &devinfo));
   }

   void barrier()
   {
      nir_barrier(b,
                  .execution_scope = SCOPE_WORKGROUP,
                  .memory_scope = SCOPE_WORKGROUP,
                  .memory_semantics = NIR_MEMORY_ACQ_REL,
                  .memory_modes = nir_var_mem_shared);
   }

   void work(unsigned id, nir_def *value = NULL)
   {
      nir_store_array_var_imm(b, out, id, value ? value : index, 0x1);
   }

   bool lower()
   {
      nir_validate_shader(b->shader, "before");
      bool progress = brw_nir_lower_active_thread_barriers(b->shader, &devinfo);
      nir_validate_shader(b->shader, "after");
      nir_divergence_analysis_impl(b->impl, nir_divergence_across_subgroups);
      return progress;
   }

   static bool in_divergent_if(nir_instr *instr)
   {
      for (nir_cf_node *node = instr->block->cf_node.parent; node;
           node = node->parent) {
         if (node->type == nir_cf_node_if &&
             nir_src_is_divergent(&nir_cf_node_as_if(node)->condition))
            return true;
      }
      return false;
   }

   std::string layout()
   {
      std::string result;
      nir_foreach_block(block, b->impl) {
         nir_foreach_instr(instr, block) {
            if (instr->type != nir_instr_type_intrinsic)
               continue;

            nir_intrinsic_instr *intrin = nir_instr_as_intrinsic(instr);
            std::string name;
            if (intrin->intrinsic == nir_intrinsic_barrier) {
               name = "B";
            } else if (intrin->intrinsic == nir_intrinsic_store_deref &&
                       nir_intrinsic_get_var(intrin, 0) == out) {
               nir_deref_instr *deref = nir_src_as_deref(intrin->src[0]);
               name = std::to_string(nir_src_as_uint(deref->arr.index));
            } else {
               continue;
            }

            if (!result.empty())
               result += " ";
            result += in_divergent_if(instr) ? "(" + name + ")" : name;
         }
      }
      return result;
   }

   struct intel_device_info devinfo;
   nir_variable *out;
   nir_def *index;
   nir_def *uniform;
   nir_def *divergent_cond;
   nir_def *uniform_cond;
};

TEST_F(divergent_barriers_test, split_then)
{
   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   nir_pop_if(b, NULL);

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "(0) B (1)");
}

TEST_F(divergent_barriers_test, split_else)
{
   nir_push_if(b, divergent_cond);
   work(0);
   nir_push_else(b, NULL);
   work(1);
   barrier();
   work(2);
   nir_pop_if(b, NULL);

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "(0) (1) B (2)");
}

TEST_F(divergent_barriers_test, split_two_barriers)
{
   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   barrier();
   work(2);
   nir_pop_if(b, NULL);

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "(0) B (1) B (2)");
}

TEST_F(divergent_barriers_test, split_nested_ifs)
{
   nir_push_if(b, divergent_cond);
   work(0);
   nir_push_if(b, uniform_cond);
   work(1);
   barrier();
   work(2);
   nir_pop_if(b, NULL);
   work(3);
   nir_pop_if(b, NULL);

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "(0) (1) B (2) (3)");
}

TEST_F(divergent_barriers_test, split_in_uniform_loop)
{
   nir_variable *i = nir_local_variable_create(b->impl, glsl_uint_type(), "i");
   nir_store_var(b, i, nir_imm_int(b, 0), 0x1);
   nir_push_loop(b);
   nir_def *pass = nir_load_var(b, i);
   nir_break_if(b, nir_uge_imm(b, pass, 4));
   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   nir_pop_if(b, NULL);
   nir_store_var(b, i, nir_iadd_imm(b, pass, 1), 0x1);
   nir_pop_loop(b, NULL);
   nir_lower_vars_to_ssa(b->shader);

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "(0) B (1)");
}

TEST_F(divergent_barriers_test, split_keeps_values)
{
   nir_push_if(b, divergent_cond);
   nir_def *value = nir_imul_imm(b, index, 3);
   barrier();
   work(0, value);
   nir_def *then_value = nir_iadd_imm(b, value, 1);
   nir_push_else(b, NULL);
   nir_def *else_value = nir_imm_int(b, 7);
   nir_pop_if(b, NULL);
   work(1, nir_if_phi(b, then_value, else_value));

   EXPECT_TRUE(lower());
   EXPECT_EQ(layout(), "B (0) 1");
}

TEST_F(divergent_barriers_test, keep_uniform_if)
{
   nir_push_if(b, uniform_cond);
   work(0);
   barrier();
   work(1);
   nir_pop_if(b, NULL);

   EXPECT_FALSE(lower());
   EXPECT_EQ(layout(), "0 B 1");
}

TEST_F(divergent_barriers_test, keep_if_without_barrier)
{
   nir_push_if(b, divergent_cond);
   work(0);
   nir_pop_if(b, NULL);
   barrier();

   EXPECT_FALSE(lower());
   EXPECT_EQ(layout(), "(0) B");
}

TEST_F(divergent_barriers_test, keep_if_with_jump)
{
   nir_push_loop(b);
   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   nir_jump(b, nir_jump_break);
   nir_pop_if(b, NULL);
   nir_break_if(b, uniform_cond);
   nir_pop_loop(b, NULL);

   lower();
   EXPECT_EQ(layout().substr(0, 11), "(0) (B) (1)");
}

TEST_F(divergent_barriers_test, keep_single_subgroup)
{
   b->shader->info.workgroup_size[0] = 8;

   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   nir_pop_if(b, NULL);

   EXPECT_FALSE(lower());
   EXPECT_EQ(layout(), "(0) (B) (1)");
}

TEST_F(divergent_barriers_test, keep_on_xe2)
{
   set_platform(0x64a0);

   nir_push_if(b, divergent_cond);
   work(0);
   barrier();
   work(1);
   nir_pop_if(b, NULL);

   EXPECT_FALSE(lower());
   EXPECT_EQ(layout(), "(0) (B) (1)");
}
