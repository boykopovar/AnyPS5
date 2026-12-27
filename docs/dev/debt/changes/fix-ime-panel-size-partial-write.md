# libSceIme

## change [sceImeGetPanelSize, sceImeGetPanelPositionAndForm, sceImeKeyboardGetResourceId, sceImeParamInit]

- [sceImeGetPanelSize, sceImeGetPanelPositionAndForm, sceImeKeyboardGetResourceId, sceImeParamInit](../../../core/libs/prx/libSceIme/Export.cpp) (libSceIme) validate guest pointers with `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` (and `GuestWritable_nid_no_patch` on both outputs in `sceImeGetPanelSize`, restoring a readable `width` if the `height` write still fails): an unmapped or unwritable destination pointer returns `0x80bc0031` (`ErrorInvalidAddress`), or safely returns in `sceImeParamInit`, as a host-safety fallback; a concurrent mapping change can still leave a partial write in `sceImeGetPanelSize` if `width` cannot be read back or restored. Console fault behaviour on bad memory is unmeasured.
