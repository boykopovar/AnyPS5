# libSceIcu

## add Functional

- [Case mapping status, locale and match lengths](../../../core/libs/prx/libSceIcu/CaseMapping.cpp) (libSceIcu) - the status, the language of the locale name and the two lengths of `u_caseInsensitivePrefixMatch` go through `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch`; an inaccessible one raises a guest fault, and an unchanged status is not written. The source and destination text is still passed to ICU directly, so an inaccessible text buffer crashes the process as it would on the console.
