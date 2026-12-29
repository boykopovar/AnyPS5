# libSceVideoOut

## add Functional

- [DualSense mute button](../../../core/libs/prx/libSceVideoOut/src/PadInput.cpp) (libSceVideoOut) - a press sends the inverse of the mute bit that the controller reports, with the light, as Sony's Windows `libScePad.dll` 1.9 does (read from its code). In some states that library also mutes the haptics with the same byte; this does not, because the condition is not understood. On the console the system handles the button and `libScePad.sprx` 13.60 only forwards `scePadSetMuteLed` to the driver, so the console's behaviour and its speaker mute are unmeasured. Silencing the title's microphone input for player 1 is a host choice. When the status report cannot be opened, the last mute that was sent is used. Closes when: the button is measured on a console.

# libSceAudioIn

## add Functional

- [sceAudioInGetSilentState](../../../core/libs/prx/libSceAudioIn/Export.cpp) (libSceAudioIn) - adds 4 while the host mutes the microphone, with the DualSense mute button or on focus loss. `libSceAudioIn.sprx` 13.60 adds 4 for a field that the audio service writes (read from its code). That the console's mute button sets this field is assumed, not measured. Closes when: the value is read on a console with the controller muted.
