# libSceSystemGesture

## change and `sceSystemGestureSetTouchAreaInformation` (libSceSystemGesture)

- [sceSystemGestureCreateTouchRecognizer](../../../core/libs/prx/libSceSystemGesture/Export.cpp) and `sceSystemGestureUpdatePrimitiveTouchRecognizer` (libSceSystemGesture) - reading the rectangle, or the pad data structure and report, through `GuestCopyIn` and answering `0x80890001` when the read fails is a host-safety fallback, not measured on a console. Guarded reads preserve host `errno`, and a failed read leaves the recognizer buffer and the tracked touches unchanged.

## add Functional

- [sceSystemGestureSetTouchAreaInformation](../../../core/libs/prx/libSceSystemGesture/Export.cpp) (libSceSystemGesture) - the firmware copies the 32-byte touch area without checking it first, so an unreadable non-null touch area calls `GuestFault_nid_no_patch` (with host `errno` preserved and the stored touch area unchanged) once the initialization, null and handle checks pass. Not measured on a console.
