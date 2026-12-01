# libSceIcu

## add Functional

- [`ucnv_cbFromUWriteBytes`](../../../core/libs/prx/libSceIcu/ConverterCallbacks.cpp) has no console ABI or behavior verification. The wrapper uses ICU 78.1's callback argument layout, and overflow buffering requires a host-owned converter; console converter layout compatibility is unverified. Null status or null arguments with a successful or warning status throw instead of reproducing ICU's invalid memory access. A failing status returns without reading the arguments. Closes when: compared with a console converter callback.
