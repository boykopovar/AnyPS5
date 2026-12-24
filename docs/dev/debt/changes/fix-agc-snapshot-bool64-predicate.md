# libSceAgcDriver

## add Functional

- [When SET_PREDICATION reads its value](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Packets/PacketExecution.cpp) (libSceAgcDriver) - not measured on a console. Operation 3 (64-bit boolean) reads the value once, when `SET_PREDICATION` executes: AMD's [PAL](https://github.com/GPUOpen-Drivers/pal/blob/c5e800072a32f68b6ccc4422936d96167c6e0728/src/core/hw/gfxip/gfx9/gfx9CmdUtil.cpp) uses it for Direct3D 12, whose [SetPredication](https://learn.microsoft.com/en-us/windows/win32/direct3d12/predication) ignores later changes of the buffer. Operation 4 (32-bit boolean) and Z-pass predication still read memory at every predicated packet
