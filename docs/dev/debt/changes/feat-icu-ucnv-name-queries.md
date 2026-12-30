# libSceIcu

## add Functional

- [ucnv_countAvailable, ucnv_getAvailableName, ucnv_countAliases, ucnv_getAlias, ucnv_countStandards and ucnv_getStandardName](../../../core/libs/prx/libSceIcu/ConverterAliases.cpp) have no console ABI or behavior verification. Their signatures, status behavior and borrowed string lifetime follow bundled ICU 78.1 [ucnv_io.cpp](https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ucnv_io.cpp). Status and names are read through checked guest access; invalid guest memory faults through `GuestFault_nid_no_patch`. Returned strings are ICU-owned host storage that is guest-visible in AnyPS5's native-process model. The bundled ICU data package contains `cnvalias.icu` but no `.cnv` tables, so these queries see ICU's 31 built-in converters and its 7 standards. Closes when: compared with the console.
