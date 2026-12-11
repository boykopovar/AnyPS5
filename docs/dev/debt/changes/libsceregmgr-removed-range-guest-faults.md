# libSceRegMgr

## change [Removed-range key exports]

- [Removed-range key exports](../../../core/libs/prx/libSceRegMgr/InventoryExports.cpp) (libSceRegMgr) - the NID-only `JfNNpUQdhQw`, `x9WN+tFTY34`, `YtmvqKL9PEo`, `x0YJQilTJDo`, `csy-cEETOKg`, `iHi1Omn25M4` and `wpJW0oIM6rg` follow firmware 13.42's `libSceRegMgr.sprx` in full (read from disassembly and run under a CPU emulator on x86-64, not measured on a console): keys outside 0x07800000 to 0x0783ffff give 0x800D0105, a null value 0x800D0202, a size outside 1 to 0x7ff 0x800D0208, and the writers zero the value (a 32-bit word, one byte, or `size` bytes). Their names are unknown. An unwritable value is a guest fault, as the console faults on it.
