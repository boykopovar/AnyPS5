# libSceCustomMusicSysCallWrapper

## change sceCustomMusic forwarder exports

- [sceCustomMusic forwarder exports](../../../core/libs/prx/libSceCustomMusicSysCallWrapper/Export.cpp) (libSceCustomMusicSysCallWrapper) - not measured on a console: their parameter lists and return types are the callees', taken from the sister library, not verified against the PS5 wrapper; if it validates arguments or interposes instead of delegating to the callee, that is missing here. The 54 named exports forward in one line, following the merged sister library libSceSpSysCallWrapper; mapped callees are `sceCustomMusicFile*` to `sceKernel*`, `sceCustomMusicNetBind` to `sceNetBind_nid_postfix`, `sceCustomMusicNetErrnoLoc` to `sceNetErrnoLoc` and `sceCustomMusicSelect` to `select_nid_postfix`, and the rest drop `CustomMusic` from their name. Where the callee's header returns other than `int` the wrapper copies it, as the sister does: `int* sceCustomMusicNetErrnoLoc`, `const char* sceCustomMusicNetInetNtop`. The 53 `Unknown_*` NID placeholders stay parameterless throw-stubs.

## change 101 entries present in both

- [Additional callable exports](../../../core/libs/prx/libSceCustomMusicSysCallWrapper/Export.cpp) - 53 entries present in both version-labelled images are import-resolution declarations only. None is listed in the pinned public 3.20 catalogue for this library. Neither label independently authenticates retail firmware provenance. Parameter lists, return types and behavior are unverified; parameterless `int` declarations are placeholders, not verified ABI contracts. Every entry throws through `NotImplemented_nid_no_patch`. Unidentified names use literal NID aliases. No runtime functionality is implemented.

## remove | `sceCustomMusicAudiodecClearContext` |

## remove | `sceCustomMusicAudiodecCpuDecode` |

## remove | `sceCustomMusicAudiodecCreateDecoder` |

## remove | `sceCustomMusicAudiodecDecode` |

## remove | `sceCustomMusicAudiodecDeleteDecoder` |

## remove | `sceCustomMusicFileClose` |

## remove | `sceCustomMusicFileLseek` |

## remove | `sceCustomMusicFileOpenRead` |

## remove | `sceCustomMusicFileRead` |

## remove | `sceCustomMusicKernelGettimeofday` |

## remove | `sceCustomMusicKernelNanosleep` |

## remove | `sceCustomMusicNetAccept` |

## remove | `sceCustomMusicNetBind` |

## remove | `sceCustomMusicNetConnect` |

## remove | `sceCustomMusicNetCtlInit` |

## remove | `sceCustomMusicNetCtlTerm` |

## remove | `sceCustomMusicNetEpollAbort` |

## remove | `sceCustomMusicNetEpollControl` |

## remove | `sceCustomMusicNetEpollCreate` |

## remove | `sceCustomMusicNetEpollDestroy` |

## remove | `sceCustomMusicNetEpollWait` |

## remove | `sceCustomMusicNetErrnoLoc` |

## remove | `sceCustomMusicNetInetPton` |

## remove | `sceCustomMusicNetListen` |

## remove | `sceCustomMusicNetPoolCreate` |

## remove | `sceCustomMusicNetPoolDestroy` |

## remove | `sceCustomMusicNetRecv` |

## remove | `sceCustomMusicNetResolverAbort` |

## remove | `sceCustomMusicNetResolverCreate` |

## remove | `sceCustomMusicNetResolverDestroy` |

## remove | `sceCustomMusicNetSend` |

## remove | `sceCustomMusicNetSetsockopt` |

## remove | `sceCustomMusicNetSocketClose` |

## remove | `sceCustomMusicNetSocket` |

## remove | `sceCustomMusicPthreadAttrDestroy` |

## remove | `sceCustomMusicPthreadAttrInit` |

## remove | `sceCustomMusicPthreadCondDestroy` |

## remove | `sceCustomMusicPthreadCondInit` |

## remove | `sceCustomMusicPthreadCondWait` |

## remove | `sceCustomMusicPthreadCreate` |

## remove | `sceCustomMusicPthreadDetach` |

## remove | `sceCustomMusicPthreadExit` |

## remove | `sceCustomMusicPthreadJoin` |

## remove | `sceCustomMusicPthreadMutexDestroy` |

## remove | `sceCustomMusicPthreadMutexInit` |

## remove | `sceCustomMusicPthreadMutexLock` |

## remove | `sceCustomMusicPthreadSetprio` |

## remove | `sceCustomMusicPthreadYield` |

## remove [sceCustomMusicSelect]

## remove [sceCustomMusicNetInetNtop]

## remove [sceCustomMusicNetShutdown]

## remove [sceCustomMusicNetSocketAbort]

## remove [sceCustomMusicPthreadAttrGet]

## remove [sceCustomMusicPthreadSelf]
