# libc

## add Functional

- [ios_base::failure constructors](../../../core/libs/prx/libc/src/exception/StandardExceptions.cpp) (libc, NIDs `2PxU-rB3ixI`, `xFkYamgQChU`, `igWZiDXnBC0`) - unverified against the console module, whose bodies and exporting module were not checked. `failure(const char*, const error_code&)` (C1, C2) builds the object through `system_error(error_code, const char*)` as [Microsoft STL `xiosbase`](https://github.com/microsoft/STL/blob/e1ed302683e5e822f663fbb0f44cee7e9ddc6af0/stl/inc/xiosbase#L107-L108) does, then takes the `ios_base::failure` vtable; the copy constructor shares the refcounted message and copies the 16-byte code. A null `error_code` reference calls `GuestFault_nid_no_patch` (the console dereferences it); a null category throws `std::invalid_argument` from the shared `system_error` constructor. Closes when: compared with the console libc or libSceLibcInternal module.
