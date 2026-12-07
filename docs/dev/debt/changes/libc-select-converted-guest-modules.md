# libc

## add Functional

- [Original and relinked modules](../../../core/libs/prx/libc/src/General.cpp) - module lookup uses the sibling ending in \`.guest.prx\` when an original SELF or SCE dynamic ELF also exists. It uses the existing name and case rules and leaves the original as the error candidate if no sibling is present. Plain ELF shared objects without the SCE type, including payload SDK modules, are not identified by this check. Silt's original and relinked module layout was reported in [#10843](https://github.com/boykopovar/AnyPS5/discussions/10843).
