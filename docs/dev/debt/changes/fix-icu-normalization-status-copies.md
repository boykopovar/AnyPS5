# libSceIcu

## add Functional

- [Normalization status](../../../core/libs/prx/libSceIcu/Normalization.cpp) (libSceIcu) - the status of the `unorm2_*` functions, `unorm_compare` and `u_getFC_NFKC_Closure` goes through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`; an inaccessible one raises a guest fault, and an unchanged status is not written. The source and destination text is still passed to ICU directly, so an inaccessible text buffer crashes the process as it would on the console.
