# libSceRudp

## change [sceRudpTerminate]

- [sceRudpTerminate](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) - per the same [run](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6543610064), a bound context that isn't listening frees its vport, and its socket's record if it was the last context, before returning; a listening one is unknown at once but holds both until the next `sceRudpProcessEvents`. Not modelled: the internal IO thread's steps when a socket's first context binds and when its record goes, and the release deferred for connected contexts, which can't occur here.

## change [sceRudpSetEventHandler]

- [sceRudpSetEventHandler](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) - returns `0x80770001` before initialization and `0x80770022` for a null handler, and `sceRudpEnd` clears the handler, as the [13.42 run](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6537745577) under an emulator with imports stubbed shows; not measured on a console. After a socket's record goes, the next `sceRudpProcessEvents` calls it once with `(2, socketId, 0, 0, 0, 0, arg)` if the socket still has no record ([bound, listening](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6543610064), [activated](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6911969111)). Not run, so assumed: a failed bind that drops the record it made is not reported, several sockets go in release order until a callback calls `sceRudpEnd` or this export, which stops the rest, and `sceRudpEnd` or the internal IO thread report nothing.
