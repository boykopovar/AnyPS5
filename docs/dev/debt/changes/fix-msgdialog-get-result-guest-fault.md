# libSceMsgDialog.native

## change [sceMsgDialogGetResult]

- [sceMsgDialogGetResult](../../../core/libs/prx/libSceMsgDialog.native/Result.cpp) (libSceMsgDialog.native) - the result and button id after a close or a cancellation are unmeasured on PS5. Cancel in an OK/Cancel prompt follows [libSceMsgDialog](libSceMsgDialog.md). A title that closes a running dialog gets button 1. `sceMsgDialogOpen` closes a dialog that is still waiting and shows the new one, instead of failing as libSceMsgDialog does with busy. A non-null unwritable result pointer calls `GuestFault_nid_no_patch`, since on a console an unmapped pointer faults. Closes when: measured on a PS5
