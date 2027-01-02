# libSceIcu

## add Additional callable exports

- [Converter catalog](../../../core/libs/prx/libSceIcu/ConverterAliases.cpp) uses the [ICU alias table](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucnv_io.cpp) for `ucnv_io_countKnownConverters` and `ucnv_io_getConverterName`. Names, option flags and ambiguity depend on the pinned data, which may differ on the console. An inaccessible status, unreadable alias or unwritable required status or option output faults. Null status follows the existing alias APIs and throws an argument error. Pointer behavior has not been measured on the console.
