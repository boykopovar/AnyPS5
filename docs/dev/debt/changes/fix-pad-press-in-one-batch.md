# libSceVideoOut

## add Host input mapping gaps

- [Controller input inside one event poll](../../../core/libs/prx/libSceVideoOut/src/PadInput.cpp) (libSceVideoOut) - button, trigger and stick events are replayed in their order over the state before the poll, so a press that starts and ends between two polls of the window loop reaches the title, without the state of later events mixed in. Two cases take SDL's state at the poll instead: a finger put on the touchpad and lifted again between two polls is lost, and so is a short press of a button or axis to which the SDL mapping binds several inputs, because SDL reports the release of one of them as a release of the output.
