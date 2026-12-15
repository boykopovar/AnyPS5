# libSceIcu

## add Functional

- [`uprv_compareASCIIPropertyNames`](../../../core/libs/prx/libSceIcu/InvariantChars.cpp) (NID `WZ9vkyIyxLI`) is unverified on console. The signature follows [ICU 68.2 `propname.h`](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/propname.h) and comparison delegates to [bundled ICU 78.1 `propname.cpp`](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/propname.cpp). A null input throws `std::invalid_argument`, as for the guest EBCDIC comparator.
