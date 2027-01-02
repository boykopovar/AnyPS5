# libSceAudioPropagation

## add Functional

- [System, portal and source attribute arrays](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - `sceAudioPropagationSystemSetAttributes`, `sceAudioPropagationPortalSetAttributes` and `sceAudioPropagationSourceSetAttributes` return `ErrorNullPointer` for a null array and `ErrorInvalidArgument` for a count of 0, as [#31020](https://github.com/boykopovar/AnyPS5/pull/31020) measured on firmware 13.40, and read the array through `GuestCopyIn_nid_no_patch` before checking it. An array that cannot be read throws `std::invalid_argument` as a host-safety fallback; whether the console faults or returns an error for an unmapped array is unmeasured.
