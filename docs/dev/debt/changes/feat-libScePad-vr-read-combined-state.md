# libScePad

## change [scePadVrControllerReadCombinedState]

- [scePadVrControllerReadCombinedState](../../../core/libs/prx/libScePad/Export.cpp) - the two handle arguments and 128-byte output are recovered. Console data from GT7 on firmware 13.40 ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452)): a null output returns `INVALID_ARG` (0x80920001); otherwise the call writes a 128-byte rest record before checking the handles, requires left on port type 3 and right on port type 4 (else `INVALID_HANDLE`, 0x80920003), and an open but disconnected pair returns 0 with the connected byte 0. The rest record's bytes and field layout are not recorded, so this implementation returns `INVALID_ARG` for a null output and throws for every other input, leaving the output untouched. The pre-init order and unwritable-output answer are not measured. Closes when: the rest record's bytes and field layout are measured.
