# libSceNgs2.native

## add Functional

- [NGS2 custom mastering port and matrix limits](../../../core/libs/prx/libSceNgs2.native/src/Rack.cpp) - The result for a size query and the order of errors when both fields are invalid are unverified. For creation of rack `0x4003`, nonzero `max_ports` returns `0x804A830E` and nonzero `max_matrices` returns `0x804A830F` per [Dean's firmware 13.60 console run](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215). Both creation paths use the same checks, ports first. This does not cover the PS4 library.
