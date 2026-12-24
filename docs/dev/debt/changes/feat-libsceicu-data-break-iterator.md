# libSceIcu

## remove -Hc6XkAq-eU

## remove bZT8JIrrg3I

## remove fsgqunLD2b8

## remove cL3dlqTcRqk

## remove dC+0Pz5afr0

## remove +Nd4bYkEgRc

## remove av8J5NBkbRE

## remove ypOz3lP3VhE

## remove n6SEUE4Txvg

## remove 4Uj1DZGlHTw

## remove NfGO57hqUEw

## remove 9hkT1aMC0Rs

## remove tGeOQLpMGgA

## remove NtjY-lZG4ss

## add Data and C break iteration

- [Source-built data](../../../cmake/IcuData.cmake) for [libSceIcu](../../../core/libs/prx/libSceIcu/Availability.cpp) is not compared with console data. Tools from ICU 78.1's pinned submodule run its `BUILDRULES.py` through `icutools.databuilder`, then `icupkg` and `genccode` link a common package through ICU's standard `icudt78_dat` entry point. The [additive filter](../../../cmake/IcuDataFilter.json) retains all break rules, dictionaries, break locales, locale availability and parent/alias resources, converter aliases, normalization, layout, emoji and miscellaneous dependencies. Optional LSTM and AdaBoost models are excluded: ICU falls back to dictionary segmentation; console model selection is unverified. Other locale resources and API families are excluded; widen the filter for follow-ups. Guest file I/O remains disabled as in #13578; `udata_setFileAccess` stores the policy without validating it or consulting status, as ICU's setter does. Closes when: compared with console data.

- [Native host tools](../../../cmake/icu-host/CMakeLists.txt) for [libSceIcu](../../../core/libs/prx/libSceIcu/CMakeLists.txt) use a separate CMake build even for cross builds. They run on Linux (GCC 15) and Windows (MinGW GCC 15.2, Python 3.12); macOS execution remains unverified. Closes when: tested on macOS.

- [C break iterators](../../../core/libs/prx/libSceIcu/BreakIterator.cpp) have unverified console ABI and behavior. The 14 `ubrk_*` inventory exports other than `ubrk_setUText` forward to pinned ICU 78.1 [ubrk.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ubrk.cpp); guest `UChar` is 16-bit, `UBool` 8-bit and status 32-bit. ICU retains the caller's UTF-16 buffer uncopied; it must stay valid and unchanged until replacement or close. Their handles never mix with ICU 68 objects. `GuestFault_nid_no_patch` is called for null handles or status pointers, which ICU dereferences, and for negative locale indices or one equal to the count, where `locavailable.cpp` reads outside its array; a null `ubrk_open` locale means the module default, not the host's; other arguments and statuses pass through ICU. UText callbacks, rule construction, cloning and locale-query exports remain unavailable. Closes when: compared with the console.
