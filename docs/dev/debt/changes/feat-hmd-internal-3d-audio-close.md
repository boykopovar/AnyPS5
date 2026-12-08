# libSceHmd

## add Functional

- [sceHmdInternal3dAudioClose](../../../core/libs/prx/libSceHmd/Export.cpp) - the close state machine is read from the 13.40 body (port 0 only, `0x81110009` otherwise, `0x81110102` when the module has no open 3D audio, then clears the flag and answers 0). Its opened path cannot be reached here: `sceHmdInternal3dAudioOpen` sends message `0x8008a03d` to the system service and remains a throwing stub, and no other export sets that flag.
