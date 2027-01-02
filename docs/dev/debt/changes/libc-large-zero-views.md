# libkernel

## change [AMM PRT ranges]

- [AMM PRT ranges](../../../core/libs/prx/libkernel/Apr/src/Apr.cpp) (libSceAmpr) - effects inferred from the names, not confirmed on a title; checks and their order from ampr_emu, where `MapAsPrt` is a map with the PRT flag and protection 0 and `AllocatePaForPrt` a type and protection change with mask 1019, both checking the buffer memory after its size. Unbacked pages read as zeros with GPU read access, so GPU writes fault. On Windows they are views of up to 2 MiB of one read-only zero section, so a `sceKernelMprotect` making them writable throws; a mapping that begins or ends inside a view splits it, and a read in that moment faults and is repeated: mapping 4 GiB takes 7 ms (0.64 s in views of one page). `AllocatePaForPrt` backs pages from the pool; `RemapIntoPrt` moves a mapped range in and ignores its opcode; `UnmapToPrt` returns pages to the pool. A plain map, unmap or remap ends a PRT range; PRT commands outside one throw
