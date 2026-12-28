# libSceIcu

## add Functional

- [uprv_pathIsAbsolute](../../../core/libs/prx/libSceIcu/Path.cpp) has no console ABI or behavior verification. It follows ICU 68.2's [putil.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/putil.cpp), from which its signature is taken, built for a POSIX platform: `/` is the only separator and a drive letter is a relative path. That the console was built so is assumed, not measured. Its NID matches the ICU 68 name. A path that cannot be read throws. Closes when: compared with the console.
