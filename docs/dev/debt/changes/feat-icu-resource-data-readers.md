# libSceIcu

## add Functional

- [ResourceData readers](../../../core/libs/prx/libSceIcu/ResourceData.cpp) (libSceIcu) - `res_read`, `res_countArrayItems`, `res_getArrayItem`, `res_getTableItemByIndex`, `res_getTableItemByKey`, `res_getResource`, `res_getStringNoTrace`, `res_getAlias`, `res_getBinaryNoTrace` and `res_getIntVectorNoTrace` forward to bundled ICU 78.1 (`3rdparty/icu/icu4c/source/common/uresdata.cpp`) with guest pointer checks. Null or unmapped `pResData`, `pInfo`, `errorCode`, `inBytes` (for acceptable info), or unwritable output pointers (`pResData`, `errorCode`, `pLength`, `indexS`, `key`) call `GuestFault_nid_no_patch`. Unverified on a console. Closes when: verified against a console.
