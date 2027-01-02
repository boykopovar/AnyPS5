# libSceJsc

## add Functional

- [Deprecated::ScriptCallArgumentHandler guest `self`](../../../core/libs/prx/libSceJsc/src/ScriptCallArgumentHandler.cpp) (libSceJsc) - constructors, destructors and the seven implemented `appendArgument` overloads copy the 104-byte object through `GuestCopyIn_nid_no_patch` / `GuestCopyOut_nid_no_patch`; an unreadable or unwritable non-null `self` calls `GuestFault_nid_no_patch`. A null `self` still throws `std::invalid_argument`. An inline buffer whose `size` is at least 8 after the existing full-buffer check throws `std::invalid_argument`. Console behaviour on those pointers is unmeasured.
