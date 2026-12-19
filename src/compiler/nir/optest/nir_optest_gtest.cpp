/*
 * Copyright © 2026 Igalia, S.L.
 * SPDX-License-Identifier: MIT
 */

#include <stdio.h>
#include <string>

#include <gtest/gtest.h>

#include "nir_optest.h"

namespace {

class nir_optest_gtest : public testing::Test {
 public:
   nir_optest_gtest(const struct nir_optest_backend *backend,
                    const struct nir_optest_options *options,
                    const struct nir_optest_case *c)
       : backend(backend), options(options), c(c)
   {
   }

   void TestBody() override
   {
      const char *skip = nir_optest_skip_reason(backend, c);
      if (skip)
         GTEST_SKIP() << skip;

      FILE *log = tmpfile();
      ASSERT_TRUE(log);
      bool pass = nir_optest_run_case(backend, options, c, log);

      std::string text;
      fflush(log);
      rewind(log);
      char buf[4096];
      size_t n;
      while ((n = fread(buf, 1, sizeof(buf), log)) > 0)
         text.append(buf, n);
      fclose(log);

      if (!pass)
         ADD_FAILURE() << text;
   }

 private:
   const struct nir_optest_backend *backend;
   const struct nir_optest_options *options;
   const struct nir_optest_case *c;
};

} /* namespace */

extern "C" void
nir_optest_gtest_init(int *argc, char **argv)
{
   testing::InitGoogleTest(argc, argv);
}

extern "C" int
nir_optest_gtest_run(const struct nir_optest_backend *backend,
                     const struct nir_optest_options *options)
{
   for (unsigned i = 0; i < nir_optest_num_cases; i++) {
      const struct nir_optest_case *c = &nir_optest_cases[i];
      if (!nir_optest_case_applies(backend, c))
         continue;

      std::string test = c->bit_size ? std::to_string(c->bit_size) + "bit"
                                     : std::string("fixed");
      testing::RegisterTest(
         nir_op_infos[c->op].name, test.c_str(), nullptr, nullptr, __FILE__,
         __LINE__, [=]() -> testing::Test * {
            return new nir_optest_gtest(backend, options, c);
         });
   }

   return RUN_ALL_TESTS();
}
