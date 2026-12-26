# relinker

## add Functional

- [Trailing data under Intel lowering](../../../core/relinker/relinker/src/analysis/SceCodeExtent.cpp) (relinker) - in images with a `PT_SCE_DYNLIBDATA` segment, `--to-intel` and `--to-rosetta` do not convert the bytes after the code end found past the PLT, because they hold `.rodata` (about 0x95000 bytes of undecoded data in MediEvil, CUSA12982). When the entry point, an initializer or finalizer, an init/fini/preinit array entry or a function symbol lies there, bytes up to the end of code reached from them by fall-through or direct branches stay converted, as does the `DT_FINI` routine after the last unwind function in CUSA12982's `libSceAudioLatencyEstimation.prx`; if those roots or code cannot be read, the whole segment is converted as before. AMD-only instructions after the code end reached any other way, such as through a pointer, stay unconverted, and branches from there into converted code are not seen. A plain relink leaves those bytes alone.
