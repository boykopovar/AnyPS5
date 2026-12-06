# libScePad

## change [scePadEnableExtensionPort]

- [scePadEnableExtensionPort](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - returns `PAD_OK` before and after `scePadInit` and keeps nothing. The `(bool enabled)` signature is recovered; the call switches the controller's extension connector for accessory units. The emulated DualSense reports no extension unit (`scePadGetExtensionUnitInfo` still throws), so there is nothing to switch and a caller sees what a console shows with nothing attached. What the console returns for a controller without that connector is not measured. Closes when: the pad layer reports an extension unit and `scePadGetExtensionUnitInfo` is implemented.

## remove [scePadSetProcessPrivilege]

## change [scePadSetVibrationTriggerEffectWeakWhileEmbeddedMicInUse]

- [scePadSetVibrationTriggerEffectWeakWhileEmbeddedMicInUse](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - returns `PAD_OK` and keeps its `enabled` flag nowhere. Per [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/main/src/SharpProspero/Interop/Pad/Pad.cs) the flag, one for every handle, weakens vibration and trigger effects while the controller's built-in microphone is in use, so the motors are not what the microphone picks up. No capture here comes from that microphone (`sceAudioInIsPadEmbeddedMic` answers 0, ports capture from the host's default input), so the condition never holds and there is nothing to weaken. Closes when: libSceAudioIn captures from the pad's embedded microphone.

## change [scePadIsDS4Connected, scePadIsBlasterConnected and scePadIsMoveConnected]

- [scePadIsDS4Connected, scePadIsBlasterConnected and scePadIsMoveConnected](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - the `bool (int handle)` signatures are recovered; the library reports one DualSense to every title (see Touchpad resolution below). `scePadIsDS4Connected` is true for a known handle whose controller type is `PAD_CONTROLLER_TYPE_DUAL_SHOCK_4` (1, the `s_SceControllerType` of [duaLib](https://github.com/WujekFoliarz/duaLib/blob/master/src/include/duaLib.h)), the type `scePadGetControllerType` reports, so it answers false for every handle; an unknown handle answers false. No controller type value or model exists for the Blaster or the Move: both answer false without reading the handle, because no such device can be behind one here. The console's answer for an invalid handle is not measured. Closes when: the pad layer can report a controller other than a DualSense.

## add Unknown function info

- [scePadSetProcessPrivilege](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - the `(int privilege)` signature is recovered; per [SharpProspero](https://github.com/SvenGDK/SharpProspero/blob/main/src/SharpProspero/Interop/Pad/Pad.cs) 1 grants and 0 revokes pad input privilege for the calling process, so a background process (a daemon) receives controller input without being the foreground application. The pad layer has no foreground arbitration for the privilege to change, and the Keyboard and Mouse libraries throw on their `SetProcessPrivilege` for the same reason. The export throws. Closes when: a title or measurement on a console shows a process that needs it, with the arbitration it changes.
