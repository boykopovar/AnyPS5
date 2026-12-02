# libSceJsc

## add Functional

- [WTF::StackTrace::captureStackTrace, demangle and dump](../../../core/libs/prx/libSceJsc/src/WtfStackTrace.cpp) (libSceJsc) - not compared with a console module; the WTF version, the `StackTrace` layout (32-bit size and capacity, frames at byte 16) and the `Optional` flag at byte 0 are unverified. It follows pinned [StackTrace.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/StackTrace.cpp#L47-L152), without `HAVE(BACKTRACE)` or `HAVE(DLADDR)`, which [PlatformHave.h](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/PlatformHave.h#L236-L246) sets only for Darwin and Linux: a capture holds no frames (capacity at least 1, storage from libSceNKWebKit `fastMalloc`), `demangle` is disengaged, and `dump` prints `%s%-3d %p\n` per frame through the guest stream's `vprintf`. Null or unreadable inputs throw. Closes when: compared with a console module.

- [WTF::FileSystemImpl::openTemporaryFile](../../../core/libs/prx/libSceJsc/src/WtfTemporaryFile.cpp) (libSceJsc) - not compared with a console module; the WTF version, a 1024-byte `PATH_MAX` and the module taking `mkstemp` from libScePosixForWebKit are unverified. It follows pinned [FileSystemPOSIX.cpp](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/posix/FileSystemPOSIX.cpp#L445-L468): `TMPDIR` from libc `getenv` (libScePosixForWebKit's [wrapped](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/cmake/OptionsPlayStation.cmake#L567) `__wrap_getenv` forwards to it, and the NID patch renames that export, so it is not imported) or `/tmp`, then the lenient UTF-8 prefix and `XXXXXX`, for libScePosixForWebKit `mkstemp`. A path of 1024 bytes or more or a failed `mkstemp` gives handle -1 and a null `String`; a created non-UTF-8 path gives a null `String` and the open handle. The suffix is ignored, as in release builds. Null references throw. Closes when: compared with a console module.

## add Unknown function info

- [WTF::Lock::unlockFairlySlow](../../../core/libs/prx/libSceJsc/Export.cpp) (libSceJsc) - throws: a guest `Lock` parks through a `ParkingLot`, and libSceJsc has none and exports no `Lock::lockSlow` or `ParkingLot` functions, while libSceNKWebKit exports both and links libSceJsc. Whether the console libSceJsc shares libSceNKWebKit's `ParkingLot` or carries its own, which would leave threads parked through libSceNKWebKit asleep, is unknown. Closes when: the console module's `ParkingLot` is identified.

## remove | `_ZN3WTF10StackTrace17captureStackTraceEii` | `fyBcK2uVX9E` |

## remove | `_ZN3WTF10StackTrace8demangleEPv` | `9U1DoHp0Kcs` |

## remove | `_ZNK3WTF10StackTrace4dumpERNS_11PrintStreamEPKc` | `gfTs2aPeHoM` |

## remove | `_ZN3WTF14FileSystemImpl17openTemporaryFileERKNS_6StringERiS3_` | `kMydohzpE+Q` |
