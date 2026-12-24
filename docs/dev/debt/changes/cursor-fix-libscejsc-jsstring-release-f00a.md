# libSceJsc

## add Unknown function info

- [JSStringRelease](../../../core/libs/prx/libSceJsc/Export.cpp) (libSceJsc) - an unreadable or unwritable handle calls `GuestFault_nid_no_patch`; console behavior on such handles is unmeasured. A null handle still throws `std::invalid_argument`.
