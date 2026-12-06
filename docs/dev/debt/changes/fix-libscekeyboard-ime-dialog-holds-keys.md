# libSceVideoOut

## add Unknown function info

- [Keyboard capture](../../../core/libs/prx/libSceVideoOut/src/KeyboardInput.cpp) (libSceVideoOut) - while the [IME dialog](../../../core/libs/prx/libSceImeDialog/Export.cpp) holds the host keyboard (from `sceImeDialogInit` until the dialog ends), host key events do not reach [libSceKeyboard](../../../core/libs/prx/libSceKeyboard/Export.cpp): the first one releases the keys the title saw held, and later presses and releases are dropped, as for a message dialog; mouse motion, wheel and buttons do not reach [libSceMouse](../../../core/libs/prx/libSceMouse/Export.cpp) either, and the first button event releases the held buttons. An in-game `sceImeOpen` session takes neither device from the title. Neither is measured on a PS5: it follows the IME dialog's pad capture, which hides the controller from the title while the dialog runs. Closes when: measured on a PS5
