# relinker

## add Functional

- [Red-zone framer execution harness](../../../core/relinker/codegen/tests/RedZoneFramerExecutionTests.cpp) - an arm64 build cannot execute the x86-64 guest code the harness single-steps, so it exits 77 and no arm64 build runs these checks. The x86-64 build runs them on macOS under Rosetta, where TF set in the generated code survives sigreturn and one `SIGTRAP` per instruction is handled through `uc_mcontext->__ss`; a native Intel Mac should hold the same layout, unmeasured. A macOS host where the traps or the writable and executable arena stop working also exits 77, which ctest counts as a pass, so a leg that must prove the port has to fail on the skip. `tools/check_skips.py` does not run in the macOS relinker jobs. Closes when: the harness is replaced by a platform-neutral one, or an arm64 build can execute the x86-64 leaves.
