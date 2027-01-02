# libc

## add Functional

- [Versioned `std::__sce_v2::setw`](../../../core/libs/prx/libc/src/LocaleSupport.cpp) follows the title-bundled `libc.prx` reading in [#9526](https://github.com/boykopovar/AnyPS5/pull/9526) and FabioSantagostino's [startup export work](https://github.com/FabioSantagostino/AnyPS5/commit/3667c49b1f86ab70f54c6bca17a267d02543ad24). The callback calls `GuestFault_nid_no_patch` for a null stream or unwritable width storage, where the original direct store faults. Other SDK versions and retail execution are unverified.
