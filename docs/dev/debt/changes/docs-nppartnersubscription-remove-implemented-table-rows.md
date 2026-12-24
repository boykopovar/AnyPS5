# libSceNpPartnerSubscription

## remove | `sceNpPartnerSubscriptionInitialize` | `gLYGYNEMo3o` |

## remove | `sceNpPartnerSubscriptionTerminate` | `Xd00XKD1NSM` |

## add Functional

- [sceNpPartnerSubscriptionInitialize and sceNpPartnerSubscriptionTerminate](../../../core/libs/prx/libSceNpPartnerSubscription/Export.cpp) (libSceNpPartnerSubscription) - follow firmware 13.42 disassembly, not measured on a console: both are clients of the SceNpPartnerSubs service over IPMI and keep no state beyond an initialized flag. The host has no service, so Initialize records the flag and returns 0; Terminate returns 0x819D2001 until Initialize has run, then returns 0 without clearing the flag, as the firmware leaves it.
