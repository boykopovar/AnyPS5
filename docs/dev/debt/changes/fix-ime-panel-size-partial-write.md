# libSceIme

## change [sceImeGetPanelSize, sceImeGetPanelPositionAndForm, sceImeKeyboardGetResourceId, sceImeParamInit]

- [sceImeGetPanelSize, sceImeGetPanelPositionAndForm, sceImeKeyboardGetResourceId, sceImeParamInit](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) - console fault behaviour on bad memory is unmeasured: an unmapped or unwritable guest pointer returns `0x80bc0031` (`ErrorInvalidAddress`), or returns without writing in `sceImeParamInit`, as a host-safety fallback, and a concurrent protection change between the writability check and copyout in `sceImeGetPanelSize` can still leave `width` written when `height` fails.
