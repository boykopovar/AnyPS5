# libSceMsgDialog.native

## change [sceMsgDialogGetResult]

- [sceMsgDialogGetResult](../../../core/libs/prx/libSceMsgDialog.native/Result.cpp) (libSceMsgDialog.native) returns the button id the player picked in a shown dialog, and 1 for every other dialog and for one the title closed; the result code is always 0. Which button ids and result codes a PS5 reports after a close or a cancel is not measured. `sceMsgDialogOpen` closes a dialog that is still waiting and shows the new one, instead of failing as libSceMsgDialog does with busy. A non-null unwritable result pointer calls `GuestFault_nid_no_patch`, since on a console an unmapped pointer faults. Closes when: measured on a PS5
