# libSceIcu

## change [Cleanup]

- [Cleanup](../../../core/libs/prx/libSceIcu/Configuration.cpp) is unverified on a console. `u_cleanup` follows ICU 78.1 [ucln_cmn.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucln_cmn.cpp) for the state this module keeps: it clears the functions stored by `u_setMemoryFunctions`, resets the data and time zone files directories, clears the functions stored by `utrace_setFunctions` and turns the trace level off. Pointers returned earlier by the directory getters are invalidated, as in ICU. ICU's per-library cleanup chains have no counterpart here beyond the slots guests register. The NID comes from the 3.20 inventory and its presence on current firmware is unproven (see ICU export availability). Closes when: compared with the console.

## add Functional

- [Tracing](../../../core/libs/prx/libSceIcu/Tracing.cpp) (libSceIcu) - the ten `utrace_*` exports have no console ABI or behavior verification. They follow ICU 68.2's [utrace.cpp](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utrace.cpp), and their NIDs match the ICU names. No other export here calls the installed functions, as when `U_ENABLE_TRACING` is 0; that the console was built so is inferred (see ResourceTracer). An exit type `utrace_exit` does not know, on which ICU aborts, a `%v` of unknown element type with length -1 on which ICU can loop forever, and memory that cannot be read or written throw. Closes when: compared with the console.
