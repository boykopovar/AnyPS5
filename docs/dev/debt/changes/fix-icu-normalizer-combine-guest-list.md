# libSceIcu

## add Functional

- [Normalizer2Impl::combine list access](../../../core/libs/prx/libSceIcu/NormalizerCombine.cpp) (libSceIcu) - the list units are read through `GuestCopyIn_nid_no_patch`; an unreadable list now throws `std::invalid_argument` instead of faulting the host, and a readable list returns the same value as before.
