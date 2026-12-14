# libSceIcu

## add Functional

- [CharString::cloneData and MaybeStackArray::orphanOrClone](../../../core/libs/prx/libSceIcu/CharStringClone.cpp) read the guest's `CharString` (64 bytes) and `MaybeStackArray<char, 40>` (56 bytes) in their ICU 68.2 layout and copy into blocks from `uprv_malloc` as 68.2 does. The other `CharString` and `MaybeStackArray` exports still throw. Unverified on a console. Closes when: compared with the console.
