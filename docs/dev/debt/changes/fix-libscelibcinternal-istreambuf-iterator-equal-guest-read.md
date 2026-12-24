# libSceLibcInternal

## add Functional

- [`istreambuf_iterator<char/wchar_t>::equal` guest iterators](../../../core/libs/prx/libSceLibcInternal/TimeGetFields.cpp) (libSceLibcInternal) - the console's behaviour for a null, unreadable or unwritable iterator is unmeasured; both `equal` exports load each iterator with `GuestCopyIn` through the file's `Load` helper, compare through the existing `Equal` (which peeks and may update the cached state), write both iterators back through `Store`, and throw `std::invalid_argument` for a null, unreadable or unwritable iterator, preserving `errno`.
