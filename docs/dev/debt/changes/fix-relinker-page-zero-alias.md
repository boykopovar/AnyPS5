# relinker

## add Functional

- [Page-zero alias at a fixed base](../../../core/relinker/elfpatcher/src/linux/LinuxElfPatcher.cpp) - the alias is a second private mapping of the same file bytes, so a write through one address does not appear at the other; whether the console enforces the segment's own flags on that page is unmeasured. `--linux-page-zero-alias` adds it when the executable's lowest `PT_LOAD` has `p_vaddr` 0 and the Linux output is rebased to a non-zero fixed base, matching the console, which maps page 0 from itself (`sceKernelMmap(0, ..., MAP_FIXED)` returns `EINVAL`) and PPSA38500 stores through address 0 without faulting. The alias stays opt-in because the kernel refuses a mapping at address 0 while `vm.mmap_min_addr` is non-zero, so it only starts when that is 0 (the `EINVAL` is the kernel's, not glibc's). Windows keeps faulting: a PE image cannot map below the allocation floor. A real load at zero sharing its offset with another load reads as the alias.
