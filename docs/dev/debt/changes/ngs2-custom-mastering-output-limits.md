# libSceNgs2.native

## add Functional

- [NGS2 custom mastering port and matrix limits](../../../core/libs/prx/libSceNgs2.native/src/Rack.cpp) - The result for a size query and the order of errors when both fields are invalid are unverified. For creation of rack `0x4003`, nonzero `max_ports` returns `0x804A830E` and nonzero `max_matrices` returns `0x804A830F` per [Dean's firmware 13.60 console run](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215). Both creation paths use the same checks, ports first. This does not cover the PS4 library.

## change [NGS2 custom submixer creation checks]

- [NGS2 custom submixer creation checks](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) (libSceNgs2.native, rack 0x4002) - creation follows [the 13.590.001 measurement](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6792157201) (section C): `max_inputs` 0 returns `0x804A830D`, `num_buffers` below `max_inputs` `0x804A830B`, `max_ports` 0 `0x804A830E`, `max_matrices` 0 `0x804A830F`, rack `state_size` below 16 `0x804A8302`, in that order. That state minimum was measured with one matrix only, so a state below 16 with another matrix count throws. The measured QueryBufferSize sizes (32872 for one buffer and 49256 for two at 8 channels, 1 port, 1 matrix, state 16) are not modelled, `max_inputs` above 2 still throws, the position of these checks relative to the module and channel checks is unmeasured. Native custom mastering racks `0x4003` have separate `max_ports` and `max_matrices` creation checks. Their size-query behavior and `state_size` errors remain unverified.
