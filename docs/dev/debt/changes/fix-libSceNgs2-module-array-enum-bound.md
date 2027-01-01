# libSceNgs2.native

## add Unknown function info

- [sceNgs2ModuleArrayEnumItems item span bound](../../../core/libs/prx/libSceNgs2.native/Export.cpp) (libSceNgs2.native) - an item span above `std::vector<uint8_t>().max_size()` returns the header count without copying, as `sceNgs2ModuleQueueEnumItems` does here, instead of throwing a host `std::length_error`. The bound is a host-safety fallback, not a console measurement; the console's behaviour for such a header is unmeasured.
