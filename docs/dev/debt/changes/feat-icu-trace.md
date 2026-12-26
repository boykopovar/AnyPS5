# libSceIcu

## add Additional callable exports

- [Trace](../../../core/libs/prx/libSceIcu/Trace.cpp) implements the ten direct `utrace_*` calls using [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/utrace.cpp) and pinned ICU 78.1 function names. Trace state is guest-only. The build does not generate automatic events for uninstrumented calls. Unreadable arguments, formats or vector and string data and unwritable active outputs or argument cursors fault. Unsupported exit or vector types and unrepresentable result lengths throw. Console instrumentation settings, pointer faults and invalid format handling remain unmeasured.
