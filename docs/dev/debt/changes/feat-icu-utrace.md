# libSceIcu

## change [Cleanup]

- [Cleanup](../../../core/libs/prx/libSceIcu/Configuration.cpp) is unverified on a console. `u_cleanup` follows ICU 78.1 [ucln_cmn.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucln_cmn.cpp) for the state this module keeps: it clears the functions stored by `u_setMemoryFunctions` and `utrace_setFunctions`, turns the trace level off and resets the data and time zone files directories. Pointers returned earlier by the directory getters are invalidated, as in ICU. ICU's per-library cleanup chains have no counterpart here. The NID comes from the 3.20 inventory and its presence on current firmware is unproven (see ICU export availability). Closes when: compared with the console.

## add Functional

- [Tracing](../../../core/libs/prx/libSceIcu/Trace.cpp) (libSceIcu) - the ten `utrace_*` exports are not compared with the console. They follow ICU 78.1 [utrace.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/utrace.cpp) and gave the results of ICU 68.2 and 74.2 on the same calls. No other export calls the functions set by `utrace_setFunctions`, as in an ICU built with `U_ENABLE_TRACING` 0; see [ResourceTracer](../../../core/libs/prx/libSceIcu/ResourceTracer.cpp) for why the console is taken to be one. A return type `utrace_exit` does not know, on which ICU aborts, and unreadable or unwritable memory call `GuestFault_nid_no_patch`. As in ICU, a `%v` vector of unknown type and length -1 never ends when the last `%l` or vector value before it was not 0.
