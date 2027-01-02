# libSceIcu

## add Functional

- [Converter cleanup registration and cache flushing](../../../core/libs/prx/libSceIcu/ConverterHelpers.cpp) use the bundled ICU converter cache. Flushes share the guest default-converter mutex, and converters still checked out by the guest retain their references. The set of cacheable converters depends on the loaded ICU data. Console behavior has not been verified.
