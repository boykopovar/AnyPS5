# libSceVideoOut

## remove | `sceVideoOutGetBufferInformation` | `5V8YGx9g0UA` |

## remove | `sceVideoOutLockBuffer` | `7ifZFxWJ9Q4` |

## remove | `sceVideoOutRegisterBufferAttribute` | `EJQifjOp8s4` |

## remove | `sceVideoOutUnlockBuffer` | `amghnA-Ev5s` |

## remove | `sceVideoOutUnregisterBufferAttribute` | `SRQSpP4QK5U` |

## add Unknown function info

- [sceVideoOutGetBufferInformation, sceVideoOutLockBuffer, sceVideoOutUnlockBuffer, sceVideoOutRegisterBufferAttribute and sceVideoOutUnregisterBufferAttribute](../../../core/libs/prx/libSceVideoOut/InventoryExports.cpp) (libSceVideoOut) - take `(handle, index, a, b, c, reserved)`, `(handle, index)` and `(handle, index, attr)` and check them as firmware 13.42's `libSceVideoOut.sprx` does ([disassembly](https://github.com/boykopovar/AnyPS5/issues/15134#issuecomment-6938697064), not run on a console). `GetBufferInformation` refuses a null `a` or `b` with 0x80290002, then a non-null sixth argument with 0x80290001; `RegisterBufferAttribute` refuses a null `attr` with 0x80290002; all five then give 0x8029000b for a handle that is not open. Past the checks each calls a slot of the port's per-bus function table, which the reading does not resolve, so a call on an open port throws. The module checks no index.
