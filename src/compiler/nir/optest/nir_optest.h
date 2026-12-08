/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

/**
 * Hardware conformance testing of NIR ALU opcodes.
 *
 * For each test case (an opcode at an unsized bit size), the runner generates
 * a set of input vectors, a compute shader that loads one vector per
 * invocation from an SSBO, applies the opcode, and stores the result to
 * another SSBO.  A backend compiles and executes that shader on the hardware,
 * and the results are compared against NIR constant expression evaluation.
 * Result components that constant evaluation flags as poison are not checked.
 *
 * Each shader applies the opcode several times to the same loaded sources:
 * once as is, and once for each source modifier (ineg, iabs, ineg(iabs()),
 * inot) on each source that isn't constant, since backends often fold those
 * into the instruction.  See nir_optest_test::variants.
 *
 * Buffer layout: every source and destination component occupies a 64-bit
 * little-endian slot regardless of its bit size, so vector i's inputs start
 * at i * test->in_stride bytes in SSBO 0 and its outputs at
 * i * test->out_stride bytes in SSBO 1, variant by variant.  Booleans are
 * stored as 0/1 for 1-bit values and 0/~0 for sized boolean types.  Output
 * slots for destinations narrower than 64 bits only have their low bit_size
 * bits checked.
 *
 * The dispatch is test->num_workgroups workgroups of test->local_size x 1 x 1
 * invocations, and invocation i handles vector
 * workgroup_id.x * local_size + local_invocation_id.x.  Tests are also run in
 * a uniform mode, where the local size is 1 so that all values are
 * non-divergent, to cover backends' scalar ALUs.
 */

#ifndef NIR_OPTEST_H
#define NIR_OPTEST_H

#include "util/u_dynarray.h"
#include "nir.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NIR_OPTEST_LOCAL_SIZE 64
#define NIR_OPTEST_MAX_SLOTS  32

struct nir_optest_value_set {
   uint32_t count;
   const uint64_t *values;
};

/* One generated test case: an opcode at one unsized bit size, with the
 * candidate values for each source component.
 */
struct nir_optest_case {
   const char *name;
   nir_op op;
   /* Bit size for the opcode's unsized sources/destination, or 0 if it has
    * none.
    */
   uint8_t bit_size;
   /* For backend-specific opcodes, the vendors (as in
    * nir_optest_backend::vendors) whose backends run the case,
    * NULL-terminated.  NULL for opcodes all backends should support.
    */
   const char *const *vendors;
   /* Size of the booleans the opcode consumes or produces (1 or 32), or 0
    * if none.
    */
   uint8_t bool_size;
   /* Source components, in source order. */
   uint8_t num_slots;
   /* Slots that are constant in the shader.  Every vector of a
    * nir_optest_test has the same values in these slots, and the shader
    * uses immediates for them.
    */
   uint32_t const_slots;
   struct nir_optest_value_set slots[NIR_OPTEST_MAX_SLOTS];
};

extern const struct nir_optest_case nir_optest_cases[];
extern const unsigned nir_optest_num_cases;

/* A modifier applied to one source of the opcode. */
enum nir_optest_src_mod {
   NIR_OPTEST_MOD_NONE,
   NIR_OPTEST_MOD_INEG,
   NIR_OPTEST_MOD_IABS,
   NIR_OPTEST_MOD_INEG_IABS,
   NIR_OPTEST_MOD_INOT,
};

/* Fills in the opcodes that apply the modifier, innermost first.  Returns
 * how many there are.
 */
unsigned nir_optest_mod_ops(enum nir_optest_src_mod mod, nir_op ops[2]);

/* One application of the opcode in the test shader. */
struct nir_optest_variant {
   enum nir_optest_src_mod mod;
   /* The modified source, if mod isn't NIR_OPTEST_MOD_NONE. */
   unsigned src;
};

#define NIR_OPTEST_MAX_VARIANTS (1 + 4 * NIR_MAX_VEC_COMPONENTS)

/* A case expanded into buffers, as handed to the backend. */
struct nir_optest_test {
   const struct nir_optest_case *c;

   unsigned src_bit_size[NIR_MAX_VEC_COMPONENTS];
   unsigned src_components[NIR_MAX_VEC_COMPONENTS];
   unsigned dest_bit_size;
   unsigned dest_components;

   /* The opcode applications, the first of which is unmodified.  Vector
    * v's results for variant k are in output slots
    * (v * num_variants + k) * dest_components + j.
    */
   unsigned num_variants;
   struct nir_optest_variant variants[NIR_OPTEST_MAX_VARIANTS];

   /* Whether the shader takes its vector index from the workgroup ID alone,
    * so that everything is non-divergent.
    */
   bool uniform;
   unsigned local_size;
   unsigned num_workgroups;

   /* Number of vectors, a multiple of local_size. */
   unsigned num_vectors;
   unsigned in_stride, out_stride;

   /* Input buffer: num_vectors * in_stride bytes. */
   uint64_t *in;
   /* Expected output, laid out like the output buffer, and the poisoned
    * components of each vector's variants (index v * num_variants + k).
    */
   uint64_t *expected;
   nir_component_mask_t *poison;
};

/* Builds the test shader for a backend that consumes NIR. */
nir_shader *nir_optest_build_shader(const struct nir_optest_test *test,
                                    const nir_shader_compiler_options *options);

/* Opcodes/bit sizes a backend's compiler is known to reject. */
struct nir_optest_unsupported {
   nir_op op;
   /* The case bit sizes that are unsupported, as an OR of NIR_OPTEST_BITS(),
    * or 0 for all of them.
    */
   uint32_t bit_sizes;
   const char *reason;
};

/* Mask bit for a case bit size (0 for cases without unsized types). */
#define NIR_OPTEST_BITS(b) ((b) ? (b) * 2u : 1u)

/* Appends an entry to a util_dynarray of struct nir_optest_unsupported. */
void nir_optest_add_unsupported(struct util_dynarray *unsupported, nir_op op,
                                uint32_t bit_sizes, const char *reason);

/* Appends the opcodes that NIR won't emit for a backend with these compiler
 * options (e.g. bfi without has_bfi) and has no lowering for, so the backend
 * needn't support them.
 */
void
nir_optest_options_unsupported(const nir_shader_compiler_options *options,
                               struct util_dynarray *unsupported);

/* Appends uadd_with_carry_out and usub_with_borrow_out at the bit sizes
 * that the backend's nir_opt_uadd_carry() call doesn't cover, since only that
 * pass creates them.  bit_sizes is the call's argument (like 32 | 64), or 0
 * if the backend doesn't call it.
 */
void nir_optest_uadd_carry_unsupported(unsigned bit_sizes,
                                       struct util_dynarray *unsupported);

struct nir_optest_backend {
   const char *name;

   /* Vendor opcode suffixes (e.g. "ir3") whose cases should also be run,
    * NULL-terminated.  May be NULL.
    */
   const char *const *vendors;

   /* Whether the backend consumes 32-bit boolean opcodes (ieq32, b32csel,
    * ...), as backends using nir_lower_bool_to_int32 do.  Cases using 32-bit
    * booleans are skipped otherwise.
    */
   bool bool32;

   /* Bit sizes the device can't do at all (an OR of NIR_OPTEST_BITS()).
    * Cases with sources or destinations of these sizes are skipped.
    */
   uint32_t unsupported_bit_sizes;

   /* Opcodes the backend can't be expected to compile, as a util_dynarray
    * of struct nir_optest_unsupported.
    */
   struct util_dynarray unsupported;

   /* Compiles the test.  May abort() on compiler failures if the runner
    * isn't told to fork for compiles.  Returns an opaque handle.
    */
   void *(*compile)(const struct nir_optest_backend *backend,
                    const struct nir_optest_test *test);

   /* Executes the compiled test, dispatching test->num_workgroups
    * workgroups of test->local_size x 1 x 1 invocations, with SSBO 0 initialized to
    * test->in (num_vectors * in_stride bytes) and SSBO 1 (num_vectors *
    * out_stride bytes) copied to out afterwards.  Returns false if
    * execution failed.
    */
   bool (*run)(const struct nir_optest_backend *backend, void *compiled,
               const struct nir_optest_test *test, uint64_t *out);

   void (*destroy)(const struct nir_optest_backend *backend, void *compiled);
};

struct nir_optest_options {
   /* Probe each compile in a forked child first, so that a compiler
    * abort() is reported as a failure of that case instead of ending the
    * run.  For backends that keep no state across fork() that the child's
    * compile would disturb.
    */
   bool fork_compile;
   /* Run each case entirely in a forked child, so that crashes anywhere are
    * reported as a failure of that case.  The backend must set itself up
    * from scratch in each child.
    */
   bool fork_cases;
   /* Also run each test in uniform mode (see nir_optest_test::uniform). */
   bool uniform;
   /* Upper bound on generated vectors per case. */
   unsigned max_vectors;
   /* The same, for the wide vector opcodes (vec5+, and ball/bany on vec5+
    * sources), whose components are independent.
    */
   unsigned max_wide_vectors;
   /* Number of mismatching vectors to print per failed case. */
   unsigned max_failures_printed;
};

/* Whether the case is meaningful for the backend at all: its vendor opcodes
 * are the backend's, and it uses the backend's boolean size.
 */
bool nir_optest_case_applies(const struct nir_optest_backend *backend,
                             const struct nir_optest_case *c);

/* Returns why the backend can't be expected to run the case, or NULL. */
const char *nir_optest_skip_reason(const struct nir_optest_backend *backend,
                                   const struct nir_optest_case *c);

/* Runs a case on the backend, writing the details of any failure to log.
 * Returns whether it passed.
 */
bool nir_optest_run_case(const struct nir_optest_backend *backend,
                         const struct nir_optest_options *options,
                         const struct nir_optest_case *c, FILE *log);

/* The gtest harness: each case that applies to the backend is a test named
 * <opcode>.<bit size>bit (or <opcode>.fixed for opcodes with no unsized
 * types), and cases the backend can't be expected to run are skipped with
 * the reason.
 *
 * Call nir_optest_gtest_init() before parsing the program's own arguments,
 * to remove the --gtest_* ones, then set up the backend and call
 * nir_optest_gtest_run(), which returns the exit status.
 */
void nir_optest_gtest_init(int *argc, char **argv);
int nir_optest_gtest_run(const struct nir_optest_backend *backend,
                         const struct nir_optest_options *options);

#ifdef __cplusplus
}
#endif

#endif /* NIR_OPTEST_H */
