# libSceIcu

## add Functional

- [Normalizer2Impl boundaries and property starts](../../../core/libs/prx/libSceIcu/Normalizer2Accessors.cpp) are unverified on a console. `hasDecompBoundaryAfter`, `norm16HasDecompBoundaryAfter`, `addPropertyStarts` and `addCanonIterPropertyStarts` call ICU 78.1 with its Unicode 17 data (the console's ICU 68 has Unicode 13), so norm16 values and range starts follow 78.1's data; 78.1's `norm16HasDecompBoundaryAfter` adds a maybeNo case that [68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normalizer2impl.cpp) lacks. The starts reach the guest `USetAdder`'s `add` one at a time after ICU has collected them all, and the adder is read before each call; a null or unreadable adder or a null `add` faults. `addPropertyStarts` ignores the status, as in 68.2. A null `this` throws. Closes when: compared with the console.
