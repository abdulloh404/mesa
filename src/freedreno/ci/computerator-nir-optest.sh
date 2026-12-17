#!/bin/sh
# deqp-runner's [[gtest]] can't pass arguments to the test binary, so wrap
# computerator to run its NIR ALU opcode tests.
exec "$(dirname "$0")/bin/computerator" --nir-optest "$@"
