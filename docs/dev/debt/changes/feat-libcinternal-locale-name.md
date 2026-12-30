# libSceLibcInternal

## remove [_ZSt15_sceLibcLocinfoPKc]

## add Functional

- [std::_sceLibcLocinfo](../../../core/libs/prx/libSceLibcInternal/InventoryExports6.cpp) (libSceLibcInternal, NID `zugltxeIXM0`) follows the [PPSA21564 static analysis](https://github.com/boykopovar/AnyPS5/pull/25573) and [retail review at 0x87f20](https://github.com/boykopovar/AnyPS5/pull/25573#pullrequestreview-6013252316). It accepts `""` and `"C"` and raises the unversioned guest `runtime_error("bad locale name")` for null and other names. An unreadable first byte of a non-null name or an unreadable byte after an initial `C` calls `GuestFault_nid_no_patch`, following the [default codecvt lookup](../../../core/libs/prx/libSceLibcInternal/Filebuf.cpp). The firmware export and fault boundaries have no direct console test here. The separate legacy `_Locinfo` constructor still accepts only `"C"`.
