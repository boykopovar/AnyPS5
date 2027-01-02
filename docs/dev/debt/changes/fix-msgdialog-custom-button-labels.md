# libSceMsgDialog

## change the dialog the overlay draws

- [sceMsgDialogOpen](../../../core/libs/prx/libSceMsgDialog/include/MsgDialogRequest.hpp) (libSceMsgDialog) - the overlay uses fixed English captions for standard buttons. It draws the message with the system keyboard's bitmap font, wraps at 36 columns and cuts to 8 lines with dots. It shortens button labels to 16 UTF-16 units and draws missing glyphs as boxes. Closes when measured on a PS5.

## add Unknown function info

- [sceMsgDialogOpen](../../../core/libs/prx/libSceMsgDialog/include/MsgDialogParam.hpp) (libSceMsgDialog) - for type 9, [PPSA21564 01.007.000 at 0x2B84F2](https://github.com/boykopovar/AnyPS5/pull/11511) supplies a pointer at offset 0x10 of the user message to a pair of string pointers. The order and button ids 1 and 2 follow the [OpenOrbis PS4 definitions](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/blob/06fcf7fd108fa080035cdd3259ed22eb07e0508c/include/orbis/_types/msg_dialog.h). Both dialog providers expect UTF-8 labels and keep the automatic answer if either is empty or cannot be read in full within 1024 bytes including its terminator. The encoding, limits, initial focus, cancel behavior and fallback have no PS5 measurement.
