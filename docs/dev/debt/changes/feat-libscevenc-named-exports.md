# libSceVenc

## change [Encoder engine]

- [Encoder engine](../../../core/libs/prx/libSceVenc/Export.cpp): every export except `sceVencHasCapability` throws through `NotImplemented_nid_no_patch` once its argument checks pass. The 13.42 module (`libSceVenc.sprx`, sha256 3730676e600d79b5a96891e58f60ab7842e21bbf6bb11d552cda42119b78bfb4) passes the checked arguments to its own encoder engine: parameter and preset conversion, memory sizing, header generation and the encoder object behind the handle. None of it is modelled, so no encoder can be created, and every call on a non-null handle throws after its checks. The checks and their `0x80C700xx` codes were read from disassembly up to the first engine call, not measured on a console.

## change [Structure layouts]

- [Structure layouts](../../../core/libs/prx/libSceVenc/Export.cpp): argument counts come from the registers each 13.42 export reads. Only the fields the checks read are known: pointers at +8, +0x10, +0x18 and +0x28 of the parameters, pointers at +8, +0x10 and +0x18 of the memory description, a 64-bit size at +0 of presets (0x30 to 0x38) and mapped regions (0x20), a pointer at +8 of a decoded frame, and a 32-bit value at +0x20 of the structure at parameters +8 (2 makes +0x28 required). The rest of each layout, and what the `sceVencHasCapability` types 100 and 200 and its main SoC id threshold 0x840F80 stand for, are unknown.

## change | `Unknown` | `6nGfjRPqCUM` |

| `sceVencSetSliceSizeControlConfig` | `6nGfjRPqCUM` |

## change | `Unknown` | `JoBLKJB-Nck` |

| `sceVencSetLongTermReferenceConfig` | `JoBLKJB-Nck` |

## change | `Unknown` | `766UkIIwtxU` |

| `sceVencSetTemporalSvcConfig` | `766UkIIwtxU` |

## change | `Unknown` | `2FTI1YJYNBw` |

| `sceVencGetCoded` | `2FTI1YJYNBw` |

## change | `Unknown` | `39+oWg0ZObY` |

| `sceVencHasCapability` | `39+oWg0ZObY` |
