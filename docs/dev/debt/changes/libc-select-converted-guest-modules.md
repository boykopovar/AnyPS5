# libc

## add Functional

- [Original and relinked modules](../../../core/libs/prx/libc/src/General.cpp) - explicit module-load lookup (`ResolvePreferredModulePath_nid_no_patch`, used by `DynamicLoader`) prefers the sibling ending in `.guest.prx` when an original SELF or SCE dynamic ELF also exists, while ordinary file opens and stats keep existing originals and only fall back to `.guest.prx` when the original is absent. Plain ELF shared objects without the SCE type, including payload SDK modules, are not identified by this check. Silt's original and relinked module layout was reported in [#10843](https://github.com/boykopovar/AnyPS5/discussions/10843).
