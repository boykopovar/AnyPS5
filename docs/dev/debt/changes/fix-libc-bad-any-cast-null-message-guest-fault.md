# libc

## change [std::_Throw_bad_any_cast and std::_Throw_bad_node_access]

- [std::_Throw_bad_any_cast and std::_Throw_bad_node_access](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc, NIDs `ZEVt6wNNgBk`, `4MFvBhXqkmE`) follow the `libc.prx` bundled with PPSA03671 v01.001.005 (J03848509) for the thrown types (`St12bad_any_cast` derived from `St8bad_cast`, `St16_Bad_node_access` derived from `St11logic_error`) and for `what()`, which returns a copy of the message. The object is this libc's 16-byte message exception, as for `_Xlength_error`; the module throws a 0x30-byte object holding a `std::string`, so guest code that reads the members instead of calling `what()` sees another layout. A null message calls `GuestFault_nid_no_patch`, since the module dereferences it. Console execution and other firmware or SDK versions are unverified.
