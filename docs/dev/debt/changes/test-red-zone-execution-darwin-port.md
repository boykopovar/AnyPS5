# relinker

## add Functional

- [Red-zone framer execution harness](../../../core/relinker/codegen/tests/RedZoneFramerExecutionTests.cpp) (relinker) - it single-steps through the Linux `REG_RIP`/`REG_EFL` context and Windows VEH and has no Darwin port. Stepping itself works on macOS: an x86-64 build under Rosetta executes the guest bytes and traps once per translated instruction, and clearing TF through ucontext `__ss.__rflags` stops it, so only the handler port is missing. An arm64 build cannot execute x86-64 code in-process. The test is registered everywhere and exits 77 on macOS, so `ctest` shows it as skipped; `tools/check_skips.py` does not run there. Closes when: a Darwin port runs the same checks, which the default x86-64 macOS build can validate under Rosetta, or the harness becomes platform-neutral.
