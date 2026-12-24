# libSceVideoOut

## add Host input mapping gaps

- [Controller input inside one event poll](../../../core/libs/prx/libSceVideoOut/src/PadInput.cpp) (libSceVideoOut) - button and L2/R2 events publish the state they report, so a press that starts and ends between two polls of the window loop reaches the title. A stick moved out and back, or a finger put on the touchpad and lifted again, between two polls is still lost: both are read from SDL as they are at the poll.
