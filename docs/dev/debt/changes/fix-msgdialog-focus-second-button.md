# libSceMsgDialog

## change - only a user message dialog with button type

- [libSceMsgDialog](../../../core/libs/prx/libSceMsgDialog/Export.cpp) - the overlay shows user messages with button types 0, 1, 3, 7, 8 and 9 (with both labels). Both libraries read at most 1024 bytes of message text, stopping before a UTF-8 character that would cross that limit. The PS5 text limit is unmeasured. This module logs up to 160 bytes. It accepts Open before Initialize and rejects a second Open while running. Progress bars finish on Close or after 30 seconds without UI. System messages, unsupported buttons and prompts with no available window or a busy overlay finish on the second status poll. A prompt that no frame draws finishes when next checked after three seconds.

## change [sceMsgDialogGetResult]

- [sceMsgDialogGetResult](../../../core/libs/prx/libSceMsgDialog/Export.cpp) (libSceMsgDialog) - automatic answers use the focused button, the second for types 7 and 8 and the first otherwise. Reading a result checks the overlay without advancing the two polls for an automatic answer. A successful `sceMsgDialogClose` returns no selection (button id 0) in the result, following [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/4788f0b108a6faaae5105f8ac88ef8e1935e2b22/src/core/libraries/system/msgdialog.cpp#L25-L31). The fallback, close result and error order have no console measurement. An unwritable non-null pointer calls `GuestFault_nid_no_patch`, since a console faults there.

## remove - the button a player picks, or that a dialog without UI picks

## change Button types from 5 on are not shown

- [sceMsgDialogOpen](../../../core/libs/prx/libSceMsgDialog/include/MsgDialogRequest.hpp) (libSceMsgDialog) - Cancel in an OK/Cancel prompt returns result 1 and button id 0, following [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/4788f0b108a6faaae5105f8ac88ef8e1935e2b22/src/core/libraries/system/msgdialog_ui.cpp#L115-L125). No and the second custom choice return result 0 and button id 2. The button types follow [OpenOrbis](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/06fcf7fd108fa080035cdd3259ed22eb07e0508c/include/orbis/_types/msg_dialog.h). Types 5 and 6 (wait) are not shown. Type 9 uses the same focus and cancel choices as Yes and No. The PS5 button types, result codes and mapping of the cancel input to the last button are unmeasured.
