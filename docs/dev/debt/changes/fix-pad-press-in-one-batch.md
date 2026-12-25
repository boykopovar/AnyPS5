# libSceVideoOut

## add Host input mapping gaps

- [Controller input inside one event poll](../../../core/libs/prx/libSceVideoOut/src/PadInput.cpp) (libSceVideoOut) - button and L2/R2 events are replayed in their order over the buttons and triggers as they were before the poll, so a press that starts and ends between two polls of the window loop reaches the title, without the state of later events mixed in. A stick moved out and back, or a finger put on the touchpad and lifted again, between two polls is still lost: both are read from SDL as they are at the poll. Reports that SDL reads in the controller update after the poll are replayed in the next poll, over the state that update already read.
