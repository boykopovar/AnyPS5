# relinker

## add Functional

- [Red-zone framer execution harness](../../../core/relinker/codegen/tests/RedZoneFramerExecutionTests.cpp) - an arm64 build cannot execute the x86-64 guest code the harness single-steps, so it exits 77 and no arm64 build runs these checks. As a Mach-O x86-64 binary under Rosetta the harness runs them on macOS, where TF set in the generated code survives sigreturn and one `SIGTRAP` per instruction is handled through `uc_mcontext->__ss`; a native Intel Mac should hold the same layout, unmeasured. Where calibration reports too few traps or the arena cannot be mapped the build exits 77, which ctest leaves in the passed percentage and lists as not run, so a leg that must prove the port has to fail on the skip. `tools/check_skips.py` does not run in the macOS relinker jobs. Closes when: the harness is replaced by a platform-neutral one, or an arm64 build can execute the x86-64 leaves.
