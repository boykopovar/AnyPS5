# libScePad

## add Unknown function info

- [scePadVrControllerSetTriggerEffect](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - console behavior is not measured. A null effect and a record rejected by the same mode and parameter ranges as `scePadSetTriggerEffect` return `INVALID_ARG` before the initialization and handle checks, as the sibling `scePadVrControllerSetTriggerEffects` checks its mask. Before `scePadInit` a valid record returns NOT_INITIALIZED; after it an open VR handle returns 0 and discards the effect because no VR controller is modelled, while other handles return `INVALID_HANDLE`. The 56-byte record is validated as a trigger command by its size and the dual call's records at offsets 8 and 64. Closes when: measured on a PS5.

## add Functional

- [scePadVrControllerSetTriggerEffect](../../../core/libs/prx/libScePad/Export.cpp) (libScePad) - copies the 56-byte effect record with GuestCopyIn_nid_no_patch and caller errno preserved; returning PAD_ERROR_INVALID_ARG for an unmapped or unreadable pointer is a host-safety fallback with console behavior unmeasured.
