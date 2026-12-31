# libScePad

## add Unknown function info

- [scePadReadState and scePadRead connected_count](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - `connected_count` counts the connections of the handle's own port that a read or `scePadGetControllerInformation` has seen since `scePadOpen`, and both report the same value: 1 after the first, one more after each reconnection, kept while the controller is away and 0 again after `scePadClose`. This is read from the disassembly of the 13.60 module, which adds 1 when the driver reports a connected device with another ID than before. Not measured on a console; which reconnections give the device another ID is the driver's choice, so here each one counts
