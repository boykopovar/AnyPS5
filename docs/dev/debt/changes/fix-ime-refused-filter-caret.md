# libSceIme

## add Functional

- [sceImeOpen text filter refusals](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - not measured on a PS5: when the filter's output equals the text before the edit, the edit is dropped as a whole: no event is sent and the caret returns to where it was before the edit, as [KytyPS5](https://github.com/KytyPS5/KytyPS5/blob/1211958b4eb38256cc0c5c7ba92d668820c05389/src/libs/ime.cpp#L189-L192) discards the edited copy together with its cursor.
