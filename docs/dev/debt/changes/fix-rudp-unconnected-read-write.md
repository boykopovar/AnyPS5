# libSceRudp

## add Functional

- [sceRudpWrite and sceRudpRead](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) follow @BunnyFl's firmware 13.42 [run](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6932414678) under an emulator with imports stubbed, not console hardware. Before initialization both return `0x80770001`, as on a PS5 (firmware 11.60, payload process, one run). After it, `Write` rejects a negative id, null data or zero length; `Read` rejects a negative id, null data or `status[0]` above `0x0c`, while allowing zero length and null status. An unknown id gives `0x80770003`; every created, bound, listening or activated state reached gives `0x80770011`. `Read` still copies `status[0]` bytes back on that error; observed copied bytes kept the size byte and zeroed the rest. No run connected to a peer, so successful transfer stays unsupported. Inaccessible guest buffers use the invalid-argument host fallback, unmeasured on console hardware.

## add Silent stubs

- [sceRudpNetReceived](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) discards nonempty packets on a bound socket and returns 0 after the argument and socket checks. The [firmware 13.42 harness](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6932414678) returned `0x8077001b` for three malformed packets. General packet validation, delivery and the result for a well-formed packet remain unverified. An unreadable source address returns the host safety error `0x80770004`.
