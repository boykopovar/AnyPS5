# libSceIcu

## add Functional

- [ErrorCode accessors](../../../core/libs/prx/libSceIcu/ErrorName.cpp) follow [ICU 68.2](https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/errorcode.cpp) and assume a 32-bit status after the 8-byte virtual table pointer. Both methods fault on an unreadable status, and reset also faults on an unwritable status. Names use the existing guest `u_errorName` table. The object layout and names have not been verified on a console.
