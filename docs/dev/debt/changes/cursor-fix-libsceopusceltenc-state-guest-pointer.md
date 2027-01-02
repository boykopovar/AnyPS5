# libSceOpusCeltEnc

## change replacement rule is this implementation's choice

- [Create and CreateEx](../../../core/libs/prx/libSceOpusCeltEnc/Export.cpp) replacement rule is this implementation's choice: a create over a marked state prepares the new state first, then copies it out, then removes the old registry entry; an allocation or copy-out failure before the guest state changes leaves the live marker pointing at the still-registered encoder, while a make_shared, libopus creation or registry insert failure after the copy-out retires the replaced encoder and clears the state. The console behaviour for its own allocation failure after a create over a live state is unmeasured, and the tests cannot force our failure paths because the library is a shared module against libopus, which has no allocator hook, while a process-wide memory limit fails an unknown allocation first. Closes when: a deterministic allocation-failure injection or a console measurement of the failed replace exists

# libSceOpusSilkEnc

## change replacement rule is this implementation's choice

- [Create and CreateEx](../../../core/libs/prx/libSceOpusSilkEnc/Export.cpp) replacement rule is this implementation's choice: a create over a marked state prepares the new state first, then copies it out, then removes the old registry entry; an allocation or copy-out failure before the guest state changes leaves the live marker pointing at the still-registered encoder, while a make_shared, libopus creation or registry insert failure after the copy-out retires the replaced encoder and clears the state. The console behaviour for its own allocation failure after a create over a live state is unmeasured, and the tests cannot force our failure paths because the library is a shared module against libopus, which has no allocator hook, while a process-wide memory limit fails an unknown allocation first. Closes when: a deterministic allocation-failure injection or a console measurement of the failed replace exists
