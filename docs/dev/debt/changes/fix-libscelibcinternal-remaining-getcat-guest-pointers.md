# libSceLibcInternal

## add Functional

- [`time_get<wchar_t>` and `messages<char>/<wchar_t>` `_Getcat` guest pointers](../../../core/libs/prx/libSceLibcInternal/TimeGetFields.cpp) (libSceLibcInternal) - the console's behaviour for an unreadable facet slot, locale pointer or implementation, or an unwritable slot, is unmeasured; these `_Getcat` exports read the facet slot and the locale and its name through `GuestArenaPrepareHostRead`/`GuestReadable`/`GuestCopyIn` (or the file's `CopyIn`/`Load` helpers), require `GuestWritable` and write the facet and slot through `GuestArena::HostWrite`/`GuestCopyOut`, throwing `std::invalid_argument` on failure and preserving `errno`. Closes when: console behavior for these invalid pointers is measured.
