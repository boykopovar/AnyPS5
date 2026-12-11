# relinker

## change [Windows executable exports]

- [Windows executable exports](../../../core/relinker/elfpatcher/src/windows/WindowsExportBuilder.cpp) omit absolute ELF symbols, as the guest-module writer does: a PE export RVA cannot represent an arbitrary absolute value. Dynamic lookup of those symbols remains unsupported. Executable export discovery takes the dynamic symbol count from `DT_OS_SYMTABSZ`, or from the `DT_HASH` chain count or the end of the `DT_GNU_HASH` chain when that tag is absent, and only from a bound it validated itself; a hash-derived bound that is not a whole number of symbol entries is rejected.

## change [SysV and GNU dynamic symbol hash table bounds]

- [SysV and GNU dynamic symbol hash table bounds](../../../core/relinker/relinker/src/analysis/CodeInstructionCollector.cpp) - whether retail console dynamic linkers tolerate malformed bucket counts, out-of-range chain indices, or unterminated GNU hash chains remains unmeasured against console loader diagnostics. Dynamic symbol count resolution validates SysV and GNU hash headers against arithmetic overflow and bounds each read by the file-backed extent of the containing `PT_LOAD`, throwing RelinkerException when bucket counts are zero, a bucket or chain index reaches the chain count, a GNU bloom filter is not a power of two, or chain traversal leaves that extent.
