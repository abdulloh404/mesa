/*
 * Copyright 2024 Valve Corporation
 * Copyright 2023 Alyssa Rosenzweig
 * SPDX-License-Identifier: MIT
 */

#include <getopt.h>

#include "compiler/spirv/nir_spirv.h"
#include "util/u_printf.h"
#include "glsl_types.h"
#include "nir.h"
#include "nir_builder.h"
#include "nir_builder_opcodes.h"
#include "nir_precompiled.h"
#include "nir_serialize.h"

static int skip_io_lowering;
static int emit_type_constructors;
static struct hash_table *func_prototypes;
static struct hash_table *struct_types;

struct func_param_info {
   bool is_pointer;
   const glsl_type *type;
   nir_variable_mode modes;
   unsigned num_comps;
   unsigned bit_size;
};

static struct func_param_info *
get_func_param_info(nir_function *func, unsigned param_idx)
{
   struct hash_entry *he = _mesa_hash_table_search(func_prototypes, func);
   struct func_param_info *params = he ? he->data : NULL;
   bool returns = func->pass_flags;

   if (!params)
      return NULL;

   assert(param_idx < func->num_params);

   /* Adjust the index if lower_bindgen_return() was run. */
   if (returns)
      ++param_idx;

   return &params[param_idx];
}

static const char *
get_type_name(const glsl_type *type)
{
   const char *name = glsl_get_type_name(type);

   if (glsl_type_is_struct(type)) {
      assert(strlen(name) >= strlen("struct.") &&
             !strncmp(name, "struct.", strlen("struct.")));
      name += strlen("struct.");
   }

   return name;
}

static const struct spirv_to_nir_options spirv_options = {
   .environment = NIR_SPIRV_OPENCL,
   .shared_addr_format = nir_address_format_62bit_generic,
   .global_addr_format = nir_address_format_62bit_generic,
   .temp_addr_format = nir_address_format_62bit_generic,
   .constant_addr_format = nir_address_format_64bit_global,
   .create_library = true,
   .printf = true,
};

struct nir_shader_compiler_options generic_opts = {
   .float_mul_add16 = nir_float_muladd_support_keep_weak_ffma,
   .float_mul_add32 = nir_float_muladd_support_keep_weak_ffma,
   .float_mul_add64 = nir_float_muladd_support_keep_weak_ffma,

   .max_unroll_iterations = 32,
   .max_unroll_iterations_fp64 = 32,
};

static nir_function *
get_func_for_cur_impl(nir_builder *b)
{
   nir_foreach_function(f, b->shader) {
      if (f->impl == b->impl)
         return f;
   }
   return NULL;
}

static bool
collect_pointer_param_info(nir_builder *b, nir_deref_instr *deref, void *)
{
   if (deref->deref_type != nir_deref_type_cast)
      return false;

   nir_intrinsic_instr *intr = nir_src_as_intrinsic(deref->parent);

   if (!intr || intr->intrinsic != nir_intrinsic_load_param)
      return false;

   nir_function *func = get_func_for_cur_impl(b);
   assert(func);

   unsigned param_idx = nir_intrinsic_param_idx(intr);
   struct func_param_info *param_info =
      get_func_param_info(func, param_idx);

   assert(param_info);

   if (!param_info->type) {
      param_info->is_pointer = true;
      param_info->type = deref->type;
      param_info->modes = deref->modes;

      if (glsl_type_is_struct(param_info->type)) {
         _mesa_hash_table_insert(struct_types, deref->type,
                                 (void *)deref->type);
      }
   } else {
      assert(param_info->is_pointer);
      assert(param_info->modes == deref->modes);
      assert(param_info->type == deref->type);
   }

   return true;
}

static void
init_func_prototypes(nir_shader *nir)
{
   nir_foreach_function(func, nir) {
      struct func_param_info *params =
         rzalloc_array(func_prototypes, struct func_param_info,
                       func->num_params);

      _mesa_hash_table_insert(func_prototypes, func, params);
   }
}
static bool
rewrite_return(nir_builder *b, nir_intrinsic_instr *intr, void *return_deref)
{
   if (intr->intrinsic != nir_intrinsic_load_param)
      return false;

   unsigned idx = nir_intrinsic_param_idx(intr);
   if (idx == 0)
      nir_def_replace(&intr->def, return_deref);
   else
      nir_intrinsic_set_param_idx(intr, idx - 1);

   return true;
}

static void
lower_to_bindgen_return(nir_shader *nir)
{
   nir_foreach_function(libfunc, nir) {
      bool returns = libfunc->params[0].is_return;
      libfunc->pass_flags = returns;
      if (!returns)
         continue;

      nir_variable *ret = nir_local_variable_create(
         libfunc->impl, libfunc->params[0].type, "return");

      nir_builder b = nir_builder_at(nir_before_impl(libfunc->impl));
      nir_deref_instr *deref = nir_build_deref_var(&b, ret);

      nir_function_intrinsics_pass(libfunc->impl, rewrite_return,
                                   nir_metadata_control_flow, &deref->def);

      b.cursor = nir_after_impl(libfunc->impl);
      nir_bindgen_return(&b, nir_load_var(&b, ret));

      /* Remove the first parameter (the return deref), leaving only the true
       * parameters.
       */
      libfunc->num_params--;
      memmove(libfunc->params, libfunc->params + 1,
              sizeof(libfunc->params[0]) * libfunc->num_params);
   }
}

/* Standard optimization loop */
static void
optimize(nir_shader *nir)
{
   bool progress;
   do {
      progress = false;

      NIR_PASS(progress, nir, nir_lower_vars_to_ssa);

      NIR_PASS(progress, nir, nir_opt_copy_prop);
      NIR_PASS(progress, nir, nir_opt_remove_phis);
      NIR_PASS(progress, nir, nir_lower_all_phis_to_scalar);
      NIR_PASS(progress, nir, nir_opt_dce);
      NIR_PASS(progress, nir, nir_opt_dead_cf);
      NIR_PASS(progress, nir, nir_opt_cse);

      nir_opt_peephole_select_options peephole_select_options = {
         .limit = 0,
      };
      NIR_PASS(progress, nir, nir_opt_peephole_select, &peephole_select_options);
      NIR_PASS(progress, nir, nir_opt_phi_precision);
      NIR_PASS(progress, nir, nir_opt_algebraic);
      NIR_PASS(progress, nir, nir_opt_constant_folding);

      NIR_PASS(progress, nir, nir_opt_deref);
      NIR_PASS(progress, nir, nir_opt_copy_prop_vars);
      NIR_PASS(progress, nir, nir_opt_dead_write_vars);

      bool memcpy_progress = false;
      NIR_PASS(memcpy_progress, nir, nir_opt_memcpy);
      if (memcpy_progress) {
         NIR_PASS(_, nir, nir_split_var_copies);
         progress = true;
      }

      NIR_PASS(progress, nir, nir_opt_undef);

      NIR_PASS(progress, nir, nir_opt_loop_unroll);
      NIR_PASS(progress, nir, nir_opt_loop);
   } while (progress);

   NIR_PASS(progress, nir, nir_opt_shrink_vectors, true);
}

static nir_shader *
compile(void *memctx, const uint32_t *spirv, size_t spirv_size)
{
   const nir_shader_compiler_options *nir_options = &generic_opts;

   assert(spirv_size % 4 == 0);
   nir_shader *nir =
      spirv_to_nir(spirv, spirv_size / 4, NULL, MESA_SHADER_KERNEL,
                   "library", &spirv_options, nir_options);
   nir_validate_shader(nir, "after spirv_to_nir");
   ralloc_steal(memctx, nir);

   nir_fixup_is_exported(nir);

   /* At the moment, entrypoints will be compiled to binaries by a different
    * tool, remove them as we are only interested in library functions for
    * bindgen.
    *
    * A future version of vtn_bindgen will handle the entrypoints too.
    */
   nir_remove_entrypoints(nir);

   init_func_prototypes(nir);
   NIR_PASS(_, nir, nir_shader_deref_pass, collect_pointer_param_info,
            nir_metadata_all, NULL);

   NIR_PASS(_, nir, nir_lower_system_values);
   NIR_PASS(_, nir, nir_lower_calls_to_builtins);

   nir_lower_compute_system_values_options cs = {.global_id_is_32bit = true};
   NIR_PASS(_, nir, nir_lower_compute_system_values, &cs);

   NIR_PASS(_, nir, nir_lower_printf,
            &(const struct nir_lower_printf_options){
               .hash_format_strings = true,
            });

   /* We have to lower away local constant initializers right before we
    * inline functions.  That way they get properly initialized at the top
    * of the function and not at the top of its caller.
    */
   NIR_PASS(_, nir, nir_lower_variable_initializers, nir_var_function_temp);
   NIR_PASS(_, nir, nir_lower_returns);
   NIR_PASS(_, nir, nir_inline_functions);
   nir_remove_non_exported(nir);
   NIR_PASS(_, nir, nir_opt_copy_prop);
   NIR_PASS(_, nir, nir_opt_deref);

   /* We can't deal with constant data, get rid of it */
   nir_lower_constant_to_temp(nir);

   /* We can go ahead and lower the rest of the constant initializers.  We do
    * this here so that nir_remove_dead_variables and split_per_member_structs
    * below see the corresponding stores.
    */
   NIR_PASS(_, nir, nir_lower_variable_initializers, ~0);

   /* LLVM loves take advantage of the fact that vec3s in OpenCL are 16B
    * aligned and so it can just read/write them as vec4s.  This results in a
    * LOT of vec4->vec3 casts on loads and stores.  One solution to this
    * problem is to get rid of all vec3 variables.
    */
   NIR_PASS(_, nir, nir_lower_vec3_to_vec4,
            nir_var_shader_temp | nir_var_function_temp | nir_var_mem_shared |
               nir_var_mem_global | nir_var_mem_constant);

   /* Bit more lowering... this doesn't seem to be load-bearing though.. */
   NIR_PASS(_, nir, nir_split_var_copies);
   NIR_PASS(_, nir, nir_split_struct_vars, nir_var_function_temp);

   if (!skip_io_lowering) {
      /* We assign explicit types early so that the optimizer can take advantage
       * of that information and hopefully get rid of some of our memcpys.
       */
      NIR_PASS(_, nir, nir_lower_vars_to_explicit_types,
               nir_var_shader_temp | nir_var_function_temp |
                  nir_var_mem_shared | nir_var_mem_global,
               glsl_get_cl_type_size_align);

      NIR_PASS(_, nir, nir_remove_dead_variables, nir_var_all, NULL);

      /* Lower again, this time after dead-variables to get more compact variable
       * layouts.
       */
      NIR_PASS(_, nir, nir_lower_vars_to_explicit_types,
               nir_var_shader_temp | nir_var_function_temp | nir_var_mem_shared |
                  nir_var_mem_global | nir_var_mem_constant,
               glsl_get_cl_type_size_align);
      assert(nir->constant_data_size == 0);
   }

   lower_to_bindgen_return(nir);

   NIR_PASS(_, nir, nir_opt_deref);
   NIR_PASS(_, nir, nir_lower_convert_alu_types, NULL);
   NIR_PASS(_, nir, nir_opt_if, 0);

   optimize(nir);

   /* Now lower returns so we can get rid of derefs */
   NIR_PASS(_, nir, nir_lower_vars_to_ssa);

   /* Remove dead variables so we don't generate unnecessary scratch */
   NIR_PASS(_, nir, nir_remove_dead_derefs);
   NIR_PASS(_, nir, nir_remove_dead_variables,
            nir_var_function_temp | nir_var_shader_temp, NULL);

   if (!skip_io_lowering) {
      /* Reset scratch and shared memory before we call
       * nir_lower_vars_to_explicit_types().  The previous values were set by our
       * first call to nir_lower_vars_to_explicit_types() but we're about to
       * re-assign locations so those no longer matter.  If we don't reset them
       * first, nir_lower_vars_to_explicit_types() will simply append them on the
       * end, resulting in using way more scratch and shared memory than needed.
       */
      nir->scratch_size = 0;
      nir->info.shared_size = 0;

      NIR_PASS(_, nir, nir_lower_vars_to_explicit_types,
               nir_var_shader_temp | nir_var_function_temp | nir_var_mem_shared |
                  nir_var_mem_global | nir_var_mem_constant,
               glsl_get_cl_type_size_align);
   }

   NIR_PASS(_, nir, nir_lower_memcpy);
   NIR_PASS(_, nir, nir_lower_var_copies);

   if (!skip_io_lowering) {
      NIR_PASS(_, nir, nir_lower_explicit_io, nir_var_mem_constant,
               nir_address_format_64bit_global);

      NIR_PASS(_, nir, nir_lower_explicit_io,
               nir_var_shader_temp | nir_var_function_temp | nir_var_mem_shared |
                  nir_var_mem_global,
               nir_address_format_62bit_generic);

      NIR_PASS(_, nir, nir_lower_explicit_io,
               nir_var_shader_temp | nir_var_function_temp | nir_var_mem_shared |
                  nir_var_mem_global,
               nir_address_format_62bit_generic);

      /* Try to optimize scratch access, since LLVM loooves its scratch. If this
       * makes progress, we need to lower the results.
       */
      bool scratch_lowered = false;
      NIR_PASS(scratch_lowered, nir, nir_lower_scratch_to_var);
      if (scratch_lowered) {
         NIR_PASS(_, nir, nir_lower_indirect_derefs_to_if_else_trees,
                  nir_var_function_temp, ~0);
      }
   }

   /* Prune derefs/variables late, since scratch lowering leaves dead
    * derefs/variables and there's no point rerunning these passes.
    */
   NIR_PASS(_, nir, nir_remove_dead_derefs);
   NIR_PASS(_, nir, nir_remove_dead_variables,
            nir_var_function_temp | nir_var_shader_temp, NULL);

   /* Do a last round of clean up after the extra lowering */
   NIR_PASS(_, nir, nir_opt_copy_prop);
   NIR_PASS(_, nir, nir_opt_constant_folding);
   NIR_PASS(_, nir, nir_opt_algebraic);
   NIR_PASS(_, nir, nir_opt_cse);
   NIR_PASS(_, nir, nir_opt_dce);

   /* Re-index SSA defs at the very end to make the NIR more legible. This
    * doesn't matter for correctness, but it's polite.
    */
   nir_foreach_function_impl(it, nir) {
      nir_index_ssa_defs(it);
   }

   return nir;
}

static void
print_signature(FILE *fp, nir_function *f)
{
   bool returns = f->pass_flags;
   fprintf(fp, "%s\n", returns ? "nir_def *" : "void");
   fprintf(fp, "%s(nir_builder *b", f->name);

   for (unsigned i = 0; i < f->num_params; ++i) {
      const struct func_param_info *func_param_info = get_func_param_info(f, i);

      assert(func_param_info);

      const char *type_str =
         func_param_info->is_pointer && skip_io_lowering ? "nir_deref_instr"
                                                         : "nir_def";

      fprintf(fp, ", %s *%s", type_str, f->params[i].name);
   }

   fprintf(fp, ")");
}

static void
print_type_constructor(FILE *fp, const glsl_type *type)
{
   /* All native types are already exposed by glsl_types.h, we only need to
    * generate helpers to emit struct types. */
   if (!glsl_type_is_struct(type))
      return;

   const char *name = get_type_name(type);
   struct blob blob;

   fprintf(fp, "static inline const glsl_type *glsl_struct_%s_type()\n", name);
   fprintf(fp, "{\n");
   blob_init(&blob);
   encode_type_to_blob(&blob, type);
   nir_precomp_print_blob(fp, "type", "serialized", 0,
                          (const uint32_t *)blob.data, blob.size, false);
   blob_finish(&blob);

   fprintf(fp, "   struct blob_reader blob;\n");
   fprintf(fp, "   blob_reader_init(&blob, type_0_serialized, sizeof(type_0_serialized));\n");
   fprintf(fp, "   return decode_type_from_blob(&blob);\n");
   fprintf(fp, "}\n\n");
}

static void
print_params_check(FILE *fp, nir_function *f)
{
   for (unsigned i = 0; i < f->num_params; ++i) {
      const struct func_param_info *func_param_info = get_func_param_info(f, i);
      const bool is_deref = skip_io_lowering && func_param_info->is_pointer;

      if (is_deref) {
         fprintf(fp, "   assert(%s->type == glsl_%s%s_type());\n",
                 f->params[i].name,
                 glsl_type_is_struct(func_param_info->type) ? "struct_" : "",
                 get_type_name(func_param_info->type));
         fprintf(fp, "   assert(!(%s->modes & ~(0x%x)));\n",
                 f->params[i].name, func_param_info->modes);
      }
   }
}

static void
print_usage(char *exec_name, FILE *f)
{
   fprintf(
      f,
      "Usage: %s [options] [input spir-v] [output .c] [output .h]\n"
      "Options:\n"
      "  -h  --help                      Print this help.\n"
      "      --emit-type-constructors    Emit constructors for complex types\n"
      "      --skip-io-lowering          Skip the IO lowering step\n",
      exec_name);
}

int
main(int argc, char **argv)
{
   struct option long_options[] = {
      {"skip-io-lowering", no_argument, &skip_io_lowering, 1},
      {"emit-type-constructors", no_argument, &emit_type_constructors, 1},
      {"help", no_argument, 0, 'h'},
   };
   int ch;

   while ((ch = getopt_long(argc, argv, "h", long_options, NULL)) != -1) {
      switch (ch) {
      case 'h':
         print_usage(argv[0], stdout);
         return 0;
      default:
         if (ch == 0 && !optarg)
            break;

         fprintf(stderr, "Unrecognized option \"%s\".\n", optarg);
         print_usage(argv[0], stderr);
         return 1;
      }
   }

   if (argc - optind < 3) {
      print_usage(argv[0], stderr);
      return 1;
   }

   const char *infile = argv[optind];
   const char *outcfile = argv[optind + 1];
   const char *outhfile = argv[optind + 2];

   void *mem_ctx = ralloc_context(NULL);

   func_prototypes = _mesa_pointer_hash_table_create(mem_ctx);
   struct_types = _mesa_pointer_hash_table_create(mem_ctx);

   FILE *fin = fopen(infile, "rb");
   if (!fin) {
      fprintf(stderr, "Failed to open %s\n", infile);
      return 1;
   }

   fseek(fin, 0L, SEEK_END);
   size_t len = ftell(fin);
   rewind(fin);

   uint32_t *map = malloc(ALIGN_POT(len, 4));
   if (!map) {
      fprintf(stderr, "Failed to allocate");
      fclose(fin);
      return 1;
   }

   if (fread(map, 1, len, fin) != len) {
      fprintf(stderr, "Failed to read map buffer\n");
      free(map);
      fclose(fin);
      return 1;
   }
   fclose(fin);

   FILE *fp_c = fopen(outcfile, "w");
   if (!fp_c) {
      fprintf(stderr, "Failed to open %s\n", outcfile);
      free(map);
      return 1;
   }

   FILE *fp_h = fopen(outhfile, "w");
   if (!fp_h) {
      fprintf(stderr, "Failed to open %s\n", outhfile);
      free(map);
      fclose(fp_c);
      return 1;
   }

   glsl_type_singleton_init_or_ref();
   u_printf_singleton_init_or_ref();

   for (unsigned i = 0; i < 2; ++i) {
      FILE *fp = i ? fp_c : fp_h;

      fprintf(fp, "/*\n");
      fprintf(fp, " * Copyright Mesa3D Contributors\n");
      fprintf(fp, " * SPDX-License-Identifier: MIT\n");
      fprintf(fp, " *\n");
      fprintf(fp, " * Autogenerated file, do not edit\n");
      fprintf(fp, " */\n\n");

      if (fp == fp_h) {
         fprintf(fp, "#pragma once\n\n");
      }

      fprintf(fp, "#include \"compiler/nir/nir.h\"\n");
      fprintf(fp, "#include \"compiler/nir/nir_builder.h\"\n\n");
      fprintf(fp, "#include \"util/u_printf.h\"\n\n");

      fprintf(fp, "#ifdef __cplusplus\n");
      fprintf(fp, "extern \"C\" {\n");
      fprintf(fp, "#endif\n");
   }

   nir_shader *nir = compile(mem_ctx, map, len);

   hash_table_foreach(struct_types, he) {
      const glsl_type *type = he->data;

      if (emit_type_constructors)
         print_type_constructor(fp_h, type);

      if (skip_io_lowering)
         print_type_constructor(fp_c, type);
   }

   nir_foreach_function(libfunc, nir) {
      bool returns = libfunc->pass_flags;

      /* Declare the function in the generated header */
      print_signature(fp_h, libfunc);
      fprintf(fp_h, ";\n\n");

      /* We don't know where the header will end up on the file system, so we
       * manually declare the signatures.
       */
      print_signature(fp_c, libfunc);
      fprintf(fp_c, ";\n\n");

      print_signature(fp_c, libfunc);
      fprintf(fp_c, "\n{\n");

      struct blob blob;
      blob_init(&blob);
      nir_serialize_function(&blob, libfunc);
      fprintf(fp_c, "   /*\n");
      nir_print_function_body(libfunc->impl, fp_c);
      fprintf(fp_c, "   */\n");
      fprintf(fp_c, "   ");
      nir_precomp_print_blob(fp_c, "impl", "nir", 0,
                             (const uint32_t *)blob.data, blob.size, true);
      blob_finish(&blob);

      if (libfunc->num_params > 0) {
         fprintf(fp_c, "   nir_def *args[%u] = { ", libfunc->num_params);
         for (unsigned a = 0; a < libfunc->num_params; ++a) {
            const struct func_param_info *func_param_info =
               get_func_param_info(libfunc, a);
            bool is_deref = skip_io_lowering && func_param_info->is_pointer;

            fprintf(fp_c, "%s%s%s%s", a ? ", " : "",
                    is_deref ? "&" : "",
                    libfunc->params[a].name,
                    is_deref ? "->def" : "");
         }
         fprintf(fp_c, " };\n");
      }

      print_params_check(fp_c, libfunc);
      fprintf(fp_c, "   ");
      if (returns)
         fprintf(fp_c, "return ");

      fprintf(fp_c,
              "nir_call_serialized(b, impl_0_nir, sizeof(impl_0_nir), %s);",
              libfunc->num_params > 0 ? "args" : "NULL");

      fprintf(fp_c, "\n}\n\n");
   }

   for (unsigned i = 0; i < 2; ++i) {
      FILE *fp = i ? fp_c : fp_h;

      fprintf(fp, "#ifdef __cplusplus\n");
      fprintf(fp, "} /* extern C */\n");
      fprintf(fp, "#endif\n");
   }

   fprintf(fp_c, "namespace {\n");
   fprintf(fp_c, "   struct vtn_bindgen_dummy {\n");
   fprintf(fp_c, "      vtn_bindgen_dummy() {\n");
   fprintf(fp_c, "         /* Format strings:\n");
   fprintf(fp_c, "          *\n");
   for (unsigned i = 0; i < nir->printf_info_count; ++i) {
      u_printf_info *info = &nir->printf_info[i];
      const char *str = info->strings;
      fprintf(fp_c, "          * ");

      for (unsigned j = 0; j < strlen(str); ++j) {
         char c = str[j];
         if (c == '\n')
            fprintf(fp_c, "\\n");
         else if (c == '/' && j && str[j - 1] == '*')
            fprintf(fp_c, "\\/");
         else
            fprintf(fp_c, "%c", c);
      }

      fprintf(fp_c, "\n");
   }
   fprintf(fp_c, "          */\n");

   /* Stuff printf info into Mesa's singleton */
   struct blob blob;
   blob_init(&blob);
   u_printf_serialize_info(&blob, nir->printf_info, nir->printf_info_count);
   nir_precomp_print_blob(fp_c, "printf", "blob", 0,
                          (const uint32_t *)blob.data, blob.size, false);
   blob_finish(&blob);

   fprintf(fp_c, "         u_printf_singleton_init_or_ref();\n");
   fprintf(
      fp_c,
      "         u_printf_singleton_add_serialized((const void*)printf_0_blob, sizeof(printf_0_blob));\n");

   fprintf(fp_c, "      }\n");
   fprintf(fp_c, "\n");
   fprintf(fp_c, "      ~vtn_bindgen_dummy() {\n");
   fprintf(fp_c, "         u_printf_singleton_decref();\n");
   fprintf(fp_c, "      }\n");
   fprintf(fp_c, "   };\n");
   fprintf(fp_c, "\n");
   fprintf(fp_c, "   static vtn_bindgen_dummy vtn_bindgen_dummy_instance;\n");
   fprintf(fp_c, "}\n");

   u_printf_singleton_decref();
   glsl_type_singleton_decref();
   fclose(fp_c);
   fclose(fp_h);
   free(map);
   ralloc_free(mem_ctx);
   return 0;
}
