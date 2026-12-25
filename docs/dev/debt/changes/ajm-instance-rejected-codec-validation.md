# libSceAjm.native

## add Unknown function info

- [sceAjmInstanceCreate rejected codecs](../../../core/libs/prx/libSceAjm.native/src/Ajm.cpp) (libSceAjm.native) - firmware 13.42 and 9.20 [library disassembly](https://github.com/boykopovar/AnyPS5/issues/21856#issuecomment-6939955028) places output-pointer and flag validation before the device request, regardless of the codec. The invalid-context result also precedes unsupported codec handling for descriptors that were never opened. The runtime keeps the 13.42 flag mask; the driver result for a refused codec on a valid context and the exact device lifecycle remain unmeasured. PPSA38500 imports this export ([audit](https://github.com/boykopovar/AnyPS5/discussions/27523)).
