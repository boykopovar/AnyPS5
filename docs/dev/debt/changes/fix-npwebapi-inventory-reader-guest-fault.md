# libSceNpWebApi

## change [Unknown NIDs `ojGP5vur+qM` and `zQE2rxZdLy8`]

- [Unknown NIDs `ojGP5vur+qM` and `zQE2rxZdLy8`](../../../core/libs/prx/libSceNpWebApi/InventoryExports.cpp) (libSceNpWebApi) - names are unknown; the pointer parameter and `bool` result come from the bodies, not a prototype, and nothing is claimed about the object beyond the field read. In firmware 13.42's `libSceNpWebApi.sprx` (SHA-256 `682be03706848ada18ac61ba04b39bc1fbee29e6f61ef189dd6371d21463de6b`), read from disassembly and not run on a console, `ojGP5vur+qM` (`0xea70`) answers whether the 64-bit value at `+0x20` of its argument differs from -1 and `zQE2rxZdLy8` (`0xe6d0`) whether the 32-bit value at `+0xc` does; each writes only `al` and checks no pointer, so an unreadable field calls `GuestFault_nid_no_patch`, since the console faults there.
