# libSceLibcInternal

## add Functional

- [time_get<char> constructors](../../../core/libs/prx/libSceLibcInternal/TimeGetFields.cpp) (libSceLibcInternal) - an [independent review](https://github.com/boykopovar/AnyPS5/pull/25573#pullrequestreview-6013252316) compared the earlier size_t overload with retail libc.prx at 0x99600. No console run or separate check of the named and _Locinfo overloads is known. The 0x40-byte layout and pointers to the constructing thread’s _Getpmbstate at +0x30 and _Getpwcstate at +0x38 follow the [earlier proposal](https://github.com/boykopovar/AnyPS5/commit/3cf6c545de60f7482ef16653b82ad8f434001e8e) and remain inferred. Preserve the neighboring word and store only the low 32 bits of refs, matching that proposal.
- [time_get<char> locale and destination checks](../../../core/libs/prx/libSceLibcInternal/TimeGetFields.cpp) (libSceLibcInternal) - all six constructors use static C-locale names and month-day-year order. The _Locinfo forms accept the zero-filled C-locale record from the implemented constructor. Other layouts stop. Neither guest _Locinfo ABI nor non-C fields are modeled here. A null facet or null _Locinfo calls GuestFault_nid_no_patch. The named forms accept only "C". A null, unreadable or unsupported name and a non-null unwritable facet throw std::invalid_argument as host safeguards. The console’s error behavior is unverified.

## remove 9pPbNXw5N9E

## remove 13xzrgS8N4o

## remove iO5AOflrTaA

## remove M0n7l76UVyE

## remove l7OtvplI42U

## remove dU8Q2yzFNQg
