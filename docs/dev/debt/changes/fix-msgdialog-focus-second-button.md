# libSceMsgDialog

## change - only a user message dialog with button type

- [libSceMsgDialog](../../../core/libs/prx/libSceMsgDialog/Export.cpp) - only a user message dialog with button type 0, 1, 3, 7, 8 or 9 (with both custom labels) shows UI, and only while the video output has a window to draw it. A progress bar, a system message, a user message of any other button type, a dialog opened with no window, one opened while another dialog is shown and one that no flip drew within three seconds show none: `sceMsgDialogOpen` opens them without `sceMsgDialogInitialize` as well, and returns busy only while a message dialog is already running; a progress bar finishes after 30 seconds or on `sceMsgDialogClose`, a system message, another button type or a dialog with no window finishes on the second `sceMsgDialogGetStatus` or `sceMsgDialogUpdateStatus` call, and a shown one that no flip drew finishes at the first status call after three seconds; the first 160 characters of a user message are only logged.

## change [sceMsgDialogGetResult]

- [sceMsgDialogGetResult](../../../core/libs/prx/libSceMsgDialog/Export.cpp) (libSceMsgDialog) - PS4 titles import it from this module, where shadPS4 registers it, so libSceMsgDialog exports libSceMsgDialog.native's function over its own dialog: the button a player picks, or that a dialog without UI picks (2 for the types that focus the second button, 7 and 8, otherwise 1; 8 follows 7 without a source), with result 0 and mode 0, as libSceMsgDialog.native and shadPS4 return. It reads the status without polling the dialog. Not measured on a console: the result and button of a dialog the title closed, and the order of its errors (not initialized, null pointer, not finished). An unwritable non-null pointer calls `GuestFault_nid_no_patch`, since a console faults there.

## change - the button a player picks, or that a dialog without UI picks

- [libSceMsgDialog](../../../core/libs/prx/libSceMsgDialog/Export.cpp) - the button a player picks, or that a dialog without UI picks (2 for button types 7 and 8, otherwise 1), is kept but not returned, as `sceMsgDialogGetResult` is exported by libSceMsgDialog.native.

## change Button types from 5 on are not shown

- [sceMsgDialogOpen](../../../core/libs/prx/libSceMsgDialog/include/MsgDialogRequest.hpp) (libSceMsgDialog) - the button ids of an answer are the button's position plus one (OK 1; YES 1 and NO 2; OK 1 and CANCEL 2) and a cancel input picks the last button; neither is measured on a PS5, nor is the id after the title closes the dialog (libSceMsgDialog.native keeps 1). The button type numbers are those of the PS4 SDK as [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/06fcf7fd108fa080035cdd3259ed22eb07e0508c/include/orbis/_types/msg_dialog.h) lists them, not measured on a PS5; 5 and 6 (wait) are not shown. Type 9 uses the same focus and cancel choices as Yes and No. Closes when: measured on a PS5
