# libSceIcu

## add Additional callable exports

- [Configuration](../../../core/libs/prx/libSceIcu/Configuration.cpp) tracks the eight guest cleanup slots in [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ucln.h). Registering an out-of-range slot has no effect as in the release build. Individual cleanup outside this range throws because that input is unchecked in ICU. The console handling of invalid indices, concurrent re-registration and recursive cleanup is unmeasured. These registrations do not affect the host library or install process exit handlers.
