# relinker

## change [Packed relative relocations]

- [Packed relative relocations](../../../core/relinker/relinker/src/parsing/RelrRelocations.cpp) require the table to lie in file-backed `PT_LOAD` bytes; an 8-byte storage unit may span load segments, and a unit byte beyond its owning segment's `FileSize` reads as zero. A byte that two `PT_LOAD` memory ranges cover belongs to the one with the highest `MappedAddress`, as the loaders truncate the earlier segment. Overlapping RELR units and overlaps with RELA relocations are rejected; relocation composition is not implemented. No title with such a table is known.
