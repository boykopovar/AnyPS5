# libSceOpusCeltEnc

## change replacement rule is this implementation's choice

- [Create and CreateEx](../../../core/libs/prx/libSceOpusCeltEnc/Export.cpp) replacement rule is this implementation's choice: a create over a marked state prepares the new state first, then copies it out, then retires the encoder the old instance id names, so an allocation or copy-out failure before the guest state changes leaves the live marker pointing at the still-registered encoder; explicit libopus error branches zero the state from a stack buffer, while make_shared throwing after the copy-out or a later registry insert throw leaves the filled state without a live encoder. The console behaviour for its own allocation failure after a create over a live state is unmeasured, and the tests cannot force our failure paths because the library is a shared module against libopus, which has no allocator hook, while a process-wide memory limit fails an unknown allocation first. Closes when: a deterministic allocation-failure injection or a console measurement of the failed replace exists

# libSceOpusSilkEnc

## change replacement rule is this implementation's choice

- [Create and CreateEx](../../../core/libs/prx/libSceOpusSilkEnc/Export.cpp) replacement rule is this implementation's choice: a create over a marked state prepares the new state first, then copies it out, then retires the encoder the old instance id names, so an allocation or copy-out failure before the guest state changes leaves the live marker pointing at the still-registered encoder; explicit libopus error branches zero the state from a stack buffer, while make_shared throwing after the copy-out or a later registry insert throw leaves the filled state without a live encoder. The console behaviour for its own allocation failure after a create over a live state is unmeasured, and the tests cannot force our failure paths because the library is a shared module against libopus, which has no allocator hook, while a process-wide memory limit fails an unknown allocation first. Closes when: a deterministic allocation-failure injection or a console measurement of the failed replace exists
