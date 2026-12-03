---
library: libSceFreeTypeOt
section: Unknown function info
action: add
---
- [ft_module_get_service](../../../core/libs/prx/libSceFreeTypeOt/src/ModuleService.cpp) (libSceFreeTypeOt) - console behavior for unreadable, misaligned, wraparound, or non-executable `get_interface` guest pointers is unverified; invalid pointers and non-executable callbacks throw via `NotImplemented_nid_no_patch` before reading or invoking guest code, and hosts without a checked executable-address probe throw `std::runtime_error`.
