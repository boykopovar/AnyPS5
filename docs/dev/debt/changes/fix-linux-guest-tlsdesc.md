# relinker

## add Functional

- [Guest TLS descriptors](../../../core/relinker/relinker/src/guest/GuestImageReader.cpp) preserve `R_X86_64_TLSDESC` for standard Linux x86-64 ELF modules. A null symbol index selects an offset inside the module's own TLS block. A named descriptor takes a defined, unversioned TLS symbol with a zero addend. Both require a writable, aligned 16-byte destination. Descriptor relocations from `DT_JMPREL` go in `DT_RELA`, which the existing eager Linux module loader applies without the original lazy resolver tags. TLS descriptor imports, versioned references, main executables, tagged SCE modules, Windows and macOS remain unsupported.
