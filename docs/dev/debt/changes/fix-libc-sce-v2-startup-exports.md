# libc

## add Functional

- [Versioned file opening](../../../core/libs/prx/libc/src/FileAndHeap.cpp), [entropy](../../../core/libs/prx/libc/src/RuntimeSupport.cpp) and [the stream offset sentinel](../../../core/libs/prx/libc/src/LocaleSupport.cpp) have not been compared across SDK versions. The `_Fiopen` mode bits and `_Random_device` forward follow AlxcBTW's title-shipped libc analysis in [#9526](https://github.com/boykopovar/AnyPS5/pull/9526). `_BADOFF` matches its unversioned counterpart and the [PPSA03671 import audit](https://github.com/boykopovar/AnyPS5/pull/9447#issuecomment-6739996079).
- [Versioned CPU count and compatibility clock](../../../core/libs/prx/libc/src/Time.cpp) follow the module-start affinity count and realtime microseconds reported by AlxcBTW in [#9447](https://github.com/boykopovar/AnyPS5/pull/9447). The CPU count uses AnyPS5's registered guest startup mask, so launch contexts with a different affinity than the modeled default are not represented. [#11164](https://github.com/boykopovar/AnyPS5/pull/11164) records the related unversioned console measurement.
