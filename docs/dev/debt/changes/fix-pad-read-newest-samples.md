# libScePad

## add Functional

- [scePadRead with fewer samples than are waiting](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - waiting samples that a newer one with the same buttons and touch contacts follows are not returned, oldest first, until the rest fits into the call; only their rotation still counts. A title that reads one sample a frame so gets the current sticks, triggers and motion, and every press and release still arrives. A stick moved out and back between two such reads is lost, as with `scePadReadState`, and a trigger arrives with the value it has then, not with its peak. The queue holds 64 samples, so a title that reads less often than they fill up still loses the oldest. What the console returns when more samples wait than the call asks for has not been measured.
