# libSceRegMgr

## change [Registry store]

- [Registry store](../../../core/libs/prx/libSceRegMgr/Export.cpp) (libSceRegMgr) - getter prototypes derive from [regmgr.h](https://github.com/ps5-payload-dev/regdump/blob/883524cc48c8497267ba7fc94ff0ac58880c4227/regmgr.h#L3713-L3729); its error codes and the missing-key path taken for keys `0` and `-1` are unverified host assumptions. A zero-length buffer is short, so the getters answer `0x80820004`. The 11.00 wrappers forward the setters with operation codes 1, 3 and 5; the host stores with the key's existing type, answers `0x80820006` for another type and `0x80820001` for a null buffer, and creates the key on first write because the console schema is unavailable. A zero-length setter throws `std::runtime_error`. Present entries persist to `ANYPS5_REGMGR_STORE` or `anyps5-regmgr.store` beside the executable; a missing, truncated or corrupt file starts empty, change masks are not persisted, and the console registry format is unused.
