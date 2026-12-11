# libSceIcu

## add Functional

- [`ucnv_cbFromUWriteBytes`](../../../core/libs/prx/libSceIcu/ConverterCallbacks.cpp) has no console ABI or behavior verification. The wrapper uses ICU 78.1's callback argument layout, and overflow buffering requires a host-owned converter. It checks the accessed memory, brackets native output with `HostWrite`, and rejects a remainder larger than the converter buffer before mutating callback state. The caller must keep callback arguments, mappings, and the live converter stable throughout the call; writable memory does not establish converter ownership. Invalid status or arguments throw, and a failing status returns without reading the arguments. Closes when: compared with a console converter callback.
