# libSceIcu

## add Functional

- [ReorderingBuffer, Normalizer2Impl and Normalizer](../../../core/libs/prx/libSceIcu/NormalizationObjects.cpp) - ICU 68 `ReorderingBuffer`, `Normalizer2Impl` normalization/reordering/`getCanonValue`, and `Normalizer` static exports wrap bundled ICU 78.1 via guest 64-byte `UnicodeString`/`ReorderingBuffer` layout bridges (`uint32_t` UTF-8 `StopAt` mapped from ICU 68 `UBool`).
