# libSceVideoOut

## remove | `sceVideoOutGetOutputStatusEx` | `HqiYk8A4mZ0` |

## remove | `sceVideoOutGetFlipStatusNative` | `5vYEm0vWPxA` |

## add Unknown function info

- [sceVideoOutGetFlipStatusNative and sceVideoOutGetOutputStatusEx](../../../core/libs/prx/libSceVideoOut/InventoryExports.cpp) (libSceVideoOut) - take `(handle, status)` and check them as firmware 13.42's `libSceVideoOut.sprx` does ([disassembly](https://github.com/boykopovar/AnyPS5/issues/15134#issuecomment-6938697064), item 5, not run on a console): a null `status` gives 0x80290002, then a handle that is not open 0x8029000b. The module then refuses a port record whose `+0x10` is non-zero with 0x8029001b, a state not modelled here, as for the event pairs and `sceVideoOutConfigureOutputMode_`. Past the checks `GetFlipStatusNative` asks the driver through an `ioctl` and `GetOutputStatusEx` calls routines the reading does not follow, so a call on an open port throws.
