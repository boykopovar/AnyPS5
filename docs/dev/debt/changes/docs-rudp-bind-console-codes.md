# libSceRudp

## change [sceRudpBind](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp)

- [sceRudpBind](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) - `(ctxId, socketId, vport, muxMode)` on a PS5 payload (firmware 11.60, two runs; a title process may differ; prototypes assumed): before `sceRudpInit` `0x80770001`; after it a negative id or socket (`0x80770004`), a mux mode not 1 or 2 (`0x80770006`) before an unknown id (`0x80770003`), and, as single cases, a second bind (`0x8077001D`), a mux mode other than its contexts' (`0x80770006`), mux mode 1 with vport 0 (`0x80770015`) and a mux mode 2 vport in use (`0x80770017`). A listening context (`0x80770011`) follows @BunnyFl's 13.42 [runs](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6537745577) ([records](https://github.com/boykopovar/AnyPS5/issues/13682#issuecomment-6543610064)) under an emulator with imports stubbed, not run on a console.

## add Unknown function info

- [sceRudpBind vport allocation](../../../core/libs/prx/libSceRudp/Export.cpp) (libSceRudp) - follows the same 13.42 runs, not a console (the automatic vport value was not read there): only mux mode 2 tracks vports. Vport 0 takes the next free one above the last handed out, from 0x2711; the record and counter go with the socket's last context. After 0xFFFF comes 0x2710; with 0x2710 to 0xFFFF all in use it returns `0x80770018` (disassembly only, not run).
