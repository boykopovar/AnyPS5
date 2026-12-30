# libSceLibcInternal

## remove | `_ZNSt6locale5emptyEv` | `K-5mtupQZ4g` |

## remove [_ZNSt6locale7_LocimpC1Eb]

## remove [_ZNSt6locale7_LocimpD0Ev]

## remove | `_ZNSt6locale7_LocimpD1Ev` | `aD-iqbVlHmQ` |

## remove | `_ZNSt6locale7_LocimpD2Ev` | `So6gSmJMYDs` |

## remove | `_ZNSt6localeD1Ev` | `pMWnITHysPc` |

## add Functional

- [locale::empty, locale D1 and _Locimp C1, D0, D1, D2](../../../core/libs/prx/libSceLibcInternal/LocaleObjects.cpp) (libSceLibcInternal) follow the lifecycle identified in a [retail libc.prx review](https://github.com/boykopovar/AnyPS5/pull/25573#pullrequestreview-6013252316) at 0x88200, 0x84790, 0x8a160 and 0x8a1a0. The unversioned C2 layout, name `"*"`, lock behavior, destructor aliases and invalid inputs lack direct console measurements here. Unlike retail, [libc](../../../core/libs/prx/libc/src/LocaleSupport.cpp) borrows entries in `_Addfac`, so `_Locimp` frees only the current owned vector. Its entries remain caller-owned. The classic and copied locale vtables keep their existing lifetime policies. Unreadable or unwritable required storage and invalid locale callbacks throw `std::invalid_argument`. Deletion requires a live guest allocation and a valid vector.
