# libSceIcu

## add Functional

- [udtitvfmt_formatCalendarToResult, udtitvfmt_formatToResult, udtitvfmt_open, udtitvfmt_openResult, and udtitvfmt_resultAsValue](../../../core/libs/prx/libSceIcu/DateIntervalFormat.cpp) read and write guest `UErrorCode* status` values via `GuestCopyIn_nid_no_patch` and `GuestCopyOut_nid_no_patch` while preserving `errno`, rejecting unreadable or unwritable status pointers via `NotImplemented_nid_no_patch(__func__)`.
