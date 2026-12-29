# libSceIcu

## add Additional callable exports

- [Converter cloning](../../../core/libs/prx/libSceIcu/ConverterCallbacks.cpp) implements `ucnv_safeClone` for the native converter handles used by the existing guest APIs. It relies on the [pinned ICU converter layout](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucnv_bld.h) for alignment and callback dispatch. Required sizes follow the host implementation. The [ICU 68.2 behavior](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucnv.cpp) for the allocation warning with no size pointer is retained. The wrapper faults on inaccessible controls or unwritable required outputs and uses the existing process-lifetime callback registry. Console size, error and allocation behavior remain unmeasured.
