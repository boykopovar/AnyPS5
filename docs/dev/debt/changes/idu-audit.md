# libSceIdu

## add Silent stubs

- [Not-initialized early returns](../../../core/libs/prx/libSceIdu/Export.cpp) (`sceIduGetEnv`, `sceIduIsStaffMode`, `sceIduReboot`, `libSceIduUnknown_3XKI6v75VEo_nid_no_patch`, `libSceIduUnknown_J9y431a1uM0_nid_no_patch`, `libSceIduUnknown_tmeq5nZRqIs_nid_no_patch`): firmware-matched zero-argument / unconditional pre-initialization guards returning `SCE_IDU_ERROR_NOT_INITIALIZED` (`0xFFFFFF9A`) while `sceIduInit` stops before setting IDU state; documented rather than throwing because callers probe IDU mode and status before initialization succeeds. Closes when: `sceIduInit` initializes IDU state and runtime IDU backing is implemented.
