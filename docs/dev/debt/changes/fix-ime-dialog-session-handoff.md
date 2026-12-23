# libSceIme

## add Functional

- [sceImeOpen and sceImeDialogInit coexistence](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - while a running [IME dialog](../../../core/libs/prx/libSceImeDialog/Export.cpp) installs host text, preedit, pad and keyboard-view hooks, host typing, preedit, paste and controller input route to the dialog instead of an open `sceImeOpen` session (clearing any active preedit on the preempted session), and ending the dialog restores the session's controller keyboard when its controller input is enabled. Whether a PS5 allows `sceImeDialogInit` and `sceImeOpen` together or refuses one with `0x80bc0001` (`ErrorBusy`), and how panel focus hands back, is not measured on a console. Closes when: measured on a PS5
