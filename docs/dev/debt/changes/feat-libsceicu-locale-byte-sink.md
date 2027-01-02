# libSceIcu

## add Functional

- [Locale ID byte sinks](../../../core/libs/prx/libSceIcu/LocaleByteSink.cpp) process IDs with the bundled ICU and pass the resulting bytes to the guest `ByteSink::Append` virtual call using the [ICU 68.2 interface](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestream.h). The bytes are combined into one append after the native call returns. A null or unreadable error pointer, an unwritable error pointer when a status update is needed, or a missing or unreadable sink or append slot when output is produced faults. Locale aliases and combinations of default-locale modifiers have not been compared with the console.
