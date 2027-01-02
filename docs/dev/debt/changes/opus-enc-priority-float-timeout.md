# libSceOpusCeltEnc

## add Functional

- [sceOpusCeltEncEncodeFloatWithPriority](../../../core/libs/prx/libSceOpusCeltEnc/Export.cpp) encodes synchronously through `libopus` (`EncodeFloat`), validating `data`, `maxDataBytes`, `priority` (20 to 100), and the frame size after the stack reservation check, and ignores `priority` for scheduling.

# libSceOpusSilkEnc

## add Functional

- [sceOpusSilkEncEncodeFloatWithPriority, sceOpusSilkEncEncodeWithPriorityAndTimeout and sceOpusSilkEncEncodeFloatWithPriorityAndTimeout](../../../core/libs/prx/libSceOpusSilkEnc/Export.cpp) encode synchronously through `libopus` whatever the timeout, so `batchId` is never written, and the validated priority (20 to 100) does not schedule anything. That the module passes the timeout to its AJM batch wait and stores the batch ID only when that wait does not finish is inferred from libSceOpusDec, whose two timeout functions end in the same arguments; neither use was read or measured in this module. Here the encode is over before a wait would start, and `sceAjmBatchWait` answers 0 for a finished batch with any timeout, so a title never sees a timeout error. Closes when: the timeout path of the module is read or a finite timeout is measured on a console
