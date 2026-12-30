# libSceAgc

## add Unknown function info

- [Patches of a predicated packet](../../../core/libs/prx/libSceAgc/Command/src/Packet.cpp) (libSceAgc) - not measured on a console: what the patch functions do with a packet whose predicate bit `sceAgcSetPacketPredication` or `sceAgcSetRangePredication` set. Here they accept it and keep the bit

# libSceAgcDriver

## add Functional

- [Predicated NOPs](../../../core/libs/prx/libSceAgcDriver/Execution/src/Pm4.cpp) (libSceAgcDriver) - NOPs that carry the driver's own packets (flip, rendering wait, marker, context state) throw when they have the predicate bit. A plain NOP with the bit is skipped without evaluating the predicate, and `0xffff1001` is one dword, as `sceAgcGetPacketSize` returns
