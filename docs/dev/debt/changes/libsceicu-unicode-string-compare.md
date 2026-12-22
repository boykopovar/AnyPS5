# libSceIcu

## add Functional

- [UnicodeString comparison](../../../core/libs/prx/libSceIcu/UnicodeStringCompare.cpp) - `operator!=`, `compare`, `endsWith`, `caseCompare` and `doCaseCompare` read the guest strings into host copies and compare them with the bundled ICU. Case folding therefore follows the Unicode version of the bundled ICU, not the Unicode 13 data of ICU 68.2. Unreadable guest memory throws, where ICU faults.
