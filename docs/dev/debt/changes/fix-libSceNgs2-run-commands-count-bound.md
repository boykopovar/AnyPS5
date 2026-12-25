# libSceNgs2.native

## add Unknown function info

- [sceNgs2SystemRunCommands, sceNgs2RackRunCommands and sceNgs2StreamRunCommands command count bound](../../../core/libs/prx/libSceNgs2.native/Export.cpp) (libSceNgs2.native) - a command count above `std::vector<Ngs2CommandRecord>().max_size()`, or a command span the guest cannot read, returns the export's own invalid-address status without allocating, as `sceNgs2VoiceRunCommands` does here, instead of throwing a host `std::length_error`/`std::bad_alloc`. The bound is a host-safety fallback, not a console measurement; the console's behaviour for such a count is unmeasured.
