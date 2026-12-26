# libSceIcu

## add Additional callable exports

- [Converter](../../../core/libs/prx/libSceIcu/Converter.cpp) implements `ucnv_createConverter` with the 288-byte, eight-byte aligned ICU converter layout shared by [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucnv_bld.h) and pinned ICU 78.1 on x86-64. An unreadable active status or name, an unwritable changed status or a partly or wholly unwritable converter faults. A missing status or misaligned storage throws. Default names and converters requiring unavailable data throw as for `ucnv_open`. The console layout and bad-pointer behavior are unmeasured.
