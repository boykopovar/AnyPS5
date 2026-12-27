# libSceIme

## add Functional

- [sceImeOpen nested filter commits](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - unmeasured on a PS5: when a nested `sceImeUpdate` commits a filtered edit while an outer text filter runs, the outer edit is dropped once its filter returns, preserving the nested text, caret and event and reconciling any pending one-shot shift by whether the committed text differs from the text before the outer edit (whether a nested filter stripped only the shifted character while committing another edit is not tracked separately). Whether the console allows reentrant `sceImeUpdate` calls inside a text filter is unverified.
