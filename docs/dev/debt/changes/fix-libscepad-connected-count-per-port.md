# libScePad

## add Unknown function info

- [scePadReadState and scePadRead connected_count](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - `connected_count` is 1 while the handle's own port is connected and 0 otherwise, the same value `scePadGetControllerInformation` reports for that handle; whether the console instead counts reconnections of that controller is not measured
