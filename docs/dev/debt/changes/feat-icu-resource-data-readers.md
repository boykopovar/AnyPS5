# libSceIcu

## add Functional

- [ResourceData readers](../../../core/libs/prx/libSceIcu/ResourceData.cpp) (libSceIcu) - not verified against a console. `res_read`, `res_countArrayItems`, `res_getArrayItem`, `res_getTableItemByIndex`, `res_getTableItemByKey`, `res_getResource`, `res_getStringNoTrace`, `res_getAlias`, `res_getBinaryNoTrace` and `res_getIntVectorNoTrace` forward to bundled ICU 78.1 (`3rdparty/icu/icu4c/source/common/uresdata.cpp`) with guest pointer checks: a null or unmapped `pResData`, `pInfo`, `errorCode` or `inBytes` (for acceptable info) calls `GuestFault_nid_no_patch`, as does an unwritable `pResData`, `errorCode`, `pLength`, `indexS` or `key` on a path that stores through it. Closes when: verified against a console.
