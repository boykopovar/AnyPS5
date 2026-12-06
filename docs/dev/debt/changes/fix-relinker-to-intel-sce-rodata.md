# relinker

## add Functional

- [Trailing data under Intel lowering](../../../core/relinker/relinker/src/analysis/SceCodeExtent.cpp) (relinker) - in executables and guest modules with a `PT_SCE_DYNLIBDATA` segment, `--to-intel` and `--to-rosetta` do not convert the bytes after the code end found past the PLT, because they hold `.rodata` (about 0x95000 bytes in MediEvil, CUSA12982, that do not decode as code). When the ELF entry point, an initializer or finalizer, an init, fini or preinit array entry or a function symbol lies there, or those roots cannot be read, the whole segment is converted as before. An AMD-only instruction after the code end reached any other way stays unconverted, and a branch from there into a converted instruction is not seen. A plain relink scans those bytes as before.
