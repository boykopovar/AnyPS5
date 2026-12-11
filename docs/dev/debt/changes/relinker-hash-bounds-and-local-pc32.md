# relinker

## change [Windows executable exports]

- [Windows executable exports](../../../core/relinker/elfpatcher/src/windows/WindowsExportBuilder.cpp) omit absolute ELF symbols, as the guest-module writer does: a PE export RVA cannot represent an arbitrary absolute value, so dynamic lookup of those symbols remains unsupported. Symbol-table bounds are selected in [RelinkerPipeline](../../../core/relinker/relinker/src/pipeline/RelinkerPipeline.cpp): `DT_OS_SYMTABSZ` supplies the declared size, and the containing `PT_SCE_DYNLIBDATA` extent caps it when `DT_OS_SYMTAB` is present. Only when neither supplies a bound does the pipeline derive an exact count from a single validated `DT_HASH` or `DT_GNU_HASH` table. Windows exports are enumerated only when `DT_OS_SYMTABSZ` is present or a hash-derived count is exact; counts that are not whole numbers of symbol entries are rejected.

## change [SysV and GNU dynamic symbol hash table bounds]

- [SysV and GNU dynamic symbol hash table bounds](../../../core/relinker/relinker/src/pipeline/RelinkerPipeline.cpp) - whether retail console dynamic linkers tolerate malformed bucket counts, out-of-range chain indices, or unterminated GNU hash chains remains unmeasured against console loader diagnostics. The pipeline derives bounds from a hash only when neither `DT_OS_SYMTABSZ` nor a containing `PT_SCE_DYNLIBDATA` extent supplies one. In that path, it checks arithmetic overflow and bounds every read by the file-backed extent of the containing `PT_LOAD`. SysV bucket and chain indices must be below `nchain`; GNU requires non-zero bucket, symbol-offset and bloom counts, a power-of-two bloom filter, valid buckets, and a chain terminator within that extent. In the hash-derived path, the presence of both hash tags is an error.
