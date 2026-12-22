# libSceFsInternalForVsh

## change [sceFsInitCreateWorkspaceOpt, sceFsInitDeleteWorkspaceOpt and sceFsInitUmountWorkspaceOpt]

- [sceFsInitCreateWorkspaceOpt, sceFsInitDeleteWorkspaceOpt and sceFsInitUmountWorkspaceOpt](../../../core/libs/prx/libSceFsInternalForVsh/Export.cpp) (libSceFsInternalForVsh) - the option structures' layouts and sizes are unknown. Each call writes a 32-bit 0 at offset 0 of `opt`, leaves the rest alone and returns 0, as its firmware 13.42 body (`0x1acb0`, `0x1b690` and `0x1b500`) does. That body does not check `opt`, so a null or unwritable pointer calls `GuestFault_nid_no_patch`. Read from disassembly, not measured on a console.

## change [19 option initializers]

- [19 option initializers](../../../core/libs/prx/libSceFsInternalForVsh/Export.cpp) (libSceFsInternalForVsh) - the option structures' layouts and sizes are unknown, and the firmware's `fprintf` of an error line for a null `opt` is not reproduced (it has no effect a title can observe beyond debug output). A null `opt` returns 0x80020016; otherwise each call writes the values in the table, in that order, and returns 0, as firmware 13.42's `libSceFsInternalForVsh.sprx` (read from disassembly and run under a CPU emulator on x86-64, not on a console) does. An unwritable non-null `opt` calls `GuestFault_nid_no_patch` for the nine table-writing initializers, possibly after earlier fields were written, as the console faults there. The ten empty-table initializers return 0 for any non-null `opt` and access no memory.
