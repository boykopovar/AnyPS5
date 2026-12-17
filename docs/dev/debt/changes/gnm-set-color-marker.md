# libSceGnmDriver

## add Unknown function info

- [sceGnmInsertPushColorMarker, sceGnmInsertSetColorMarker](../../../core/libs/prx/libSceGnmDriver/Export.cpp) (libSceGnmDriver, PS4) - the packets are not measured on a console. The set id `0x6875000f` and the color right after the text follow [fpPS4](https://github.com/red-prig/fpPS4/blob/04cefd43e6fddd1ab033e7980cd356d14c964905/src/ps4_libscegnmdriver.pas#L887-L933); [SwARc](https://github.com/JTM-rootstorm/SwARc/blob/9170ecc1ebea55ef48a0a7b9c10882711dd3c213/platforms/orbis/src/orbis/hle/gnm_driver.cpp#L504-L530) and [sotc-mac](https://github.com/braito4/sotc-mac/blob/f590c6050d7aa48105c1b4c4ced1f28b2e3e850a/runtime/src/bootstrap_graphics_routes.c#L159-L176) agree. [shadPS4](https://github.com/shadps4-emu/shadPS4/blob/798e787baa7b2887d57aa2061306613051e67929/src/core/libraries/gnmdriver/gnmdriver.cpp#L1122-L1143) puts the pushed color eight bytes further. Nothing here reads the color. Closes when: compared with a PS4
