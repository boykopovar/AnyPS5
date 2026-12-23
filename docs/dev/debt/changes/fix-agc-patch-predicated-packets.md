# libSceAgc

## add Unknown function info

- [Patches of a predicated packet](../../../core/libs/prx/libSceAgc/Command/src/Packet.cpp) (libSceAgc) - the patch functions accept a packet whose predicate bit `sceAgcSetPacketPredication` or `sceAgcSetRangePredication` set, and keep the bit. No console measurement of such a patch exists

# libSceAgcDriver

## add Functional

- [Predicated NOPs](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver) - a plain NOP with the predicate bit is skipped like one without it, and `0xffff1001` is one dword, as `sceAgcGetPacketSize` returns. NOPs that carry the driver's own packets (flip, rendering wait, marker, context state) throw with the bit
