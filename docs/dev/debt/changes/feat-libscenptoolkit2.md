# libSceNpToolkit2

## add Silent stubs

- [Core::Request parameter constructors and destructors](../../../core/libs/prx/libSceNpToolkit2/Export.cpp) (libSceNpToolkit2) - `InitParams`, `TermParams`, `AddCallback`, `RemoveCallback`, `TerminateService` constructors/destructors and `RequestBase` destructors accept their pointer without modifying guest memory because the console default field layouts and sizes are unmeasured; `Core::init` and `Core::term` validate readability and track library initialization state. Closes when: measured on a PS5. Labels: console, tested

## add Functional

- [Core::ResponseBase and Core::Response<Empty>](../../../core/libs/prx/libSceNpToolkit2/Export.cpp) (libSceNpToolkit2) - return code, lock flag and server-error pointer are tracked in a host side-table keyed by guest address rather than in-object fields because the console `ResponseBase` layout is unmeasured. Unreadable pointers return `0x80552e05` / default values with host and guest `errno` preserved as a host-safety fallback. Closes when: measured on a PS5. Labels: console, tested
- [Offline PSN request entry points](../../../core/libs/prx/libSceNpToolkit2/Export.cpp) (libSceNpToolkit2) - `Core::terminateService`, `NpUtils::*`, `UserProfile::*` and `Session::*` validate initialization (`0x80552e04`), readable request/response pointers (`0x80552e05`) and response lock state (`0x80552e02`), then return `SCE_NP_ERROR_SIGNED_OUT` (`0x80550006`) offline without contacting PSN. `Core::abortRequest` rejects uninitialized calls and returns `0x80552e05` because no async request is in flight. Closes when: measured on a PS5. Labels: console, tested

## add Unknown function info

- [Unverified Core and Trophy exports](../../../core/libs/prx/libSceNpToolkit2/Export.cpp) (libSceNpToolkit2) - mangled symbol names and NIDs are verified against PS4 `libSceNpToolkit2.prx` exports and `tools/nid_names.py`. `Core::addCallback`, `Core::removeCallback`, `Core::getMemoryPoolStats` and `Trophy::*` validate initialization and pointers, and `Core::get*AsString` validate the output pointer without requiring initialization, before throwing via `NotImplemented_nid_no_patch` because their request/output struct layouts and local trophy bindings are unverified on console. Closes when: measured on a PS5. Labels: console, tested
