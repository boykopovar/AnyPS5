# libScePad

## change [scePadVrControllerRead]

- [scePadVrControllerRead](../../../core/libs/prx/libScePad/Export.cpp) - the handle, output pointer and count arguments and the 104-byte output layout are recovered. No VR port opens (see `scePadOpen`), so the call checks the pointer and the count (1 to 64) and then refuses the handle with `INVALID_HANDLE`, samples untouched, as firmware 13.40 does for a handle that is not a VR port ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452)). Touch-value semantics and kernel report production are not measured; they matter once a VR port opens.

## change [scePadVrControllerReadState]

- [scePadVrControllerReadState](../../../core/libs/prx/libScePad/Export.cpp) - the 104-byte output layout is recovered, including buttons, stick, triggers, touch fields, motion, connection state and timestamp. Without a VR port the call writes the rest record firmware 13.40 writes (zeros, both stick bytes 0x80, 1.0f at 0x18) and returns `INVALID_HANDLE` ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452)). Before `scePadInit` it writes the same record and returns `NOT_INITIALIZED`, in the order of `scePadReadState`; that order is not measured. Touch-value semantics and kernel report production remain incomplete.

## add Unknown function info

- [PS VR2 Sense controller calls without a VR port](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - `scePadVrControllerSetVibration`, `SetVibrationMode`, `GetTriggerEffectState`, `GetTriggerEffectStates` and `SetTriggerEffects` answer a handle that is not a VR port as firmware 13.40 does in PPSA01317 ([measured](https://github.com/boykopovar/AnyPS5/pull/5038#issuecomment-6408526452)): argument checks first (a null pointer, a mode outside 1 to 5, or 1 to 3 below SDK 8.0 as read from the module, a mask byte outside 1 to 3), then `INVALID_HANDLE` with outputs untouched. `scePadOpen` opens no VR port, so every handle they get is such a handle; an open VR port without a controller returns 0 on the console, which is not modelled. Before `scePadInit` they return `NOT_INITIALIZED`, following the initialisation check read in `ReadState`; not measured. Closes when: VR ports open.
