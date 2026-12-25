# libSceIcu

## add Functional

- [Filtered break iterator builders](../../../core/libs/prx/libSceIcu/FilteredBreakIteratorBuilderObject.cpp) give `FilteredBreakIteratorBuilder` and `SimpleFilteredBreakIteratorBuilder` the ICU 68.2 sizes (8 and 48 bytes); guest memory holds only the vtable pointer, and the exception strings live on the host. The `UStringSet` fields after the vtable pointer stay zero, and its element array and string copies are not allocated through `uprv_malloc`, so they never report `U_MEMORY_ALLOCATION_ERROR`. `suppressBreakAfter` and `unsuppressBreakAfter` fault on a destroyed builder; 68.2 runs them on its emptied vector, where `unsuppressBreakAfter` returns false. `build`, `createInstance(const Locale&, UErrorCode&)` and the locale constructor are still stubs; the last two need the console's break data. Unverified on a console. Closes when: compared with the console.
