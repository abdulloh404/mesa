#!/usr/bin/env python3
# Copyright 2025 Texas Instruments Incorporated
# SPDX-License-Identifier: MIT
"""Turn encodings.txt into the C program that checks it.

Each line becomes one call of the CASE macro: it assembles the packet the line
names with this driver's macros and compares the words against the ones TI's
tools encoded that same packet to.  A case named in xfails.txt is expected to
compare unequal, and fails the run if it does not.
"""
from __future__ import annotations

import sys
from pathlib import Path

PROLOGUE = """/* Generated from encodings.txt by encodings_to_c.py.  Do not edit. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "assembler.h"
#include "thames_kernel_buffer.h"

static unsigned failures;
static unsigned expected_failures;

static void
report(const char *name, const char *assembly, int expect_failure,
       const uint32_t *got, unsigned got_words,
       const uint32_t *expected, unsigned expected_words)
{
   int equal = got_words == expected_words &&
               memcmp(got, expected, expected_words * sizeof *got) == 0;
   unsigned i;

   if (equal && !expect_failure)
      return;

   if (equal) {
      failures++;
      printf("XPASS %s: %s\\n", name, assembly);
      printf("  encodes as TI's tools do now; drop it from xfails.txt\\n");
      return;
   }

   if (expect_failure)
      expected_failures++;
   else
      failures++;

   printf("%s %s: %s\\n", expect_failure ? "XFAIL" : "FAIL", name, assembly);
   printf("  expected:");
   for (i = 0; i < expected_words; i++)
      printf(" %08x", expected[i]);
   printf("\\n  got:     ");
   for (i = 0; i < got_words; i++)
      printf(" %08x", got[i]);
   printf("\\n");
}

/* The packet is assembled into a buffer of its own: an encoder that runs off
 * the end of the words it should have written is a failure to report, not a
 * corruption of the next case.
 */
#define CASE(name, assembly, expect_failure, packet, ...)                  \\
   do {                                                                    \\
      struct packet_state packet_state = {0};                              \\
      static const uint32_t expected[] = {__VA_ARGS__};                    \\
      struct thames_kernel_buffer *buf = thames_kernel_buffer_new();                                 \\
                                                                           \\
      (packet);                                                            \\
      packet_flush(&packet_state, buf);                                \\
      report(name, assembly, expect_failure, buf->data,                    \\
             (unsigned)(buf->cursor - buf->data), expected,                \\
             (unsigned)(sizeof expected / sizeof expected[0]));            \\
      thames_kernel_buffer_free(buf);                                      \\
   } while (0)

int
main(void)
{
"""

EPILOGUE = """
   printf("%u of %u cases failed, %u expected failures\\n",
          failures, num_cases, expected_failures);
   return failures != 0;
}
"""


def read_xfails(path: Path) -> set[str]:
    return {line.split("#")[0].strip()
            for line in path.read_text().splitlines()
            if line.split("#")[0].strip()}


REFUSALS_PROLOGUE = """/* Generated from refusals.txt by encodings_to_c.py.  Do not edit. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include "assembler.h"
#include "thames_kernel_buffer.h"

/* Each refused form is emitted in a forked child: the assembler aborts
 * rather than encode a word the hardware would misread, so the child
 * must die of SIGABRT.
 */
#define REFUSAL(name, expr)                                                \\
   static void refuse_##name(void)                                         \\
   {                                                                       \\
      struct packet_state packet_state = {0};                             \\
      struct thames_kernel_buffer *buf = thames_kernel_buffer_new();                                 \\
      (expr);                                                              \\
      packet_flush(&packet_state, buf);                               \\
   }
"""


def refusals_to_c(refusals_path: Path, output: Path) -> int:
    cases = []
    for raw in refusals_path.read_text().splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        name, expr, assembly = (f.strip() for f in raw.split("|", 2))
        cases.append((name, expr, assembly))

    with output.open("w") as f:
        f.write(REFUSALS_PROLOGUE)
        for name, expr, _ in cases:
            f.write("REFUSAL(%s, %s)\n" % (name, expr))
        f.write("\nstatic const struct {\n"
                "   const char *name;\n   const char *assembly;\n"
                "   void (*refuse)(void);\n} refusals[] = {\n")
        for name, _, assembly in cases:
            f.write('   { "%s", "%s", refuse_%s },\n'
                    % (name, assembly.replace('"', '\\"'), name))
        f.write("};\n\n")
        f.write("""int
main(void)
{
   for (unsigned i = 0; i < sizeof refusals / sizeof refusals[0]; i++) {
      pid_t pid = fork();
      if (pid == 0) {
         refusals[i].refuse();
         _exit(0); /* only reached if the assembler did not abort */
      }
      int status;
      waitpid(pid, &status, 0);
      if (!(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT)) {
         printf("FAIL %s: %s was not refused\\n",
                refusals[i].name, refusals[i].assembly);
         return 1;
      }
   }
   printf("%u refused forms abort as expected\\n",
          (unsigned)(sizeof refusals / sizeof refusals[0]));
   return 0;
}
""")
    return 0


def main(argv: list[str]) -> int:
    if len(argv) > 1 and argv[1] == "--refusals":
        return refusals_to_c(Path(argv[2]), Path(argv[3]))
    corpus, xfails_path, output = Path(argv[1]), Path(argv[2]), Path(argv[3])

    cases = []
    for raw in corpus.read_text().splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        name, words, expr, assembly = (f.strip() for f in raw.split("|", 3))
        cases.append((name, words.split(), expr, assembly))

    xfails = read_xfails(xfails_path)
    # A name no case answers to would sit here expecting a failure that can
    # never be reported, so it is one itself.
    stray = xfails - {name for name, _, _, _ in cases}
    if stray:
        print("%s names cases that are not in %s: %s"
              % (xfails_path.name, corpus.name, ", ".join(sorted(stray))),
              file=sys.stderr)
        return 1

    with output.open("w") as f:
        f.write(PROLOGUE)
        f.write("   static const unsigned num_cases = %u;\n\n" % len(cases))
        for name, words, expr, assembly in cases:
            expect = 1 if name in xfails else 0
            asm_c = assembly.replace('"', '\\"')
            f.write('   CASE("%s", "%s", %d, %s, %s);\n'
                    % (name, asm_c, expect, expr,
                       ", ".join("0x%su" % w for w in words)))
        f.write(EPILOGUE)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
