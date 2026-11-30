# libSceNKWebKit

## add Functional

- [Constant-body exports](../../../core/libs/prx/libSceNKWebKit/src/ModuleConstantBodies.cpp) (libSceNKWebKit) - 37 exports whose body in the `libSceNKWebKit.sprx` with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` (the module the Constant-return exports entry reads as 11.00) only produces a constant: `xor eax,eax; ret` or `mov al,1; ret` (declared here as `bool`, and `void*` for `ResourceResponse::cfURLResponse`), `mov qword [rdi],0; ret` for the two `CachedResourceHandleBase` and `PerGlobalObjectWrapperWorld` default constructors, and `mov rax,rdi` then zeroing 8, 16 or 32 bytes at `rdi` for functions returning a null `String`/`RefPtr`/`AtomString`, an empty `Vector` or a zero `WKRect` through the return slot. A null object or return-slot pointer throws, where the module would fault. The two `FrameLoaderClient` placement `operator new` exports, `mov rax,rsi; ret`, are in [ArgumentReturn.cpp](../../../core/libs/prx/libSceNKWebKit/src/ArgumentReturn.cpp).

## remove | `WKBundleNodeHandleGetHTMLInputElementAutoFillButtonBounds` | `hjt6ZGKuEfo` |

## remove | `WKBundleNodeHandleGetRenderRect` | `TBGBVDzPzh0` |

## remove | `_ZN7WebCore10Pasteboard10readOriginEv` | `kBiv08+TCFs` |

## remove | `_ZN7WebCore10Pasteboard20typesSafeForBindingsERKN3WTF6StringE` | `LyRrwIE5yMA` |

## remove | `_ZN7WebCore10Pasteboard22readStringInCustomDataERKN3WTF6StringE` | `gygzdpUOeyI` |

## remove | `_ZN7WebCore21NetworkStorageSession17domCookiesForHostERKN3WTF6StringE` | `6ajQEiaMYXw` |

## remove | `_ZN7WebCore24CachedResourceHandleBaseC1Ev` | `2pkq+agYpkc` |

## remove | `_ZN7WebCore24CachedResourceHandleBaseC2Ev` | `270EeLhlxKE` |

## remove | `_ZN7WebCore4Icon18createIconForFilesERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE` | `KJgvss90XpU` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC1Ev` | `bgd3ki6qpxU` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC2Ev` | `8rjATNfmywY` |

## remove | `_ZNK7WebCore14LoaderStrategy12ongoingLoadsEv` | `m8rqXLGqxH4` |

## remove | `_ZNK7WebCore18PlatformPasteboard29typesSafeForDOMToReadAndWriteERKN3WTF6StringE` | `LEoZMfSH6Ls` |

## remove | `_ZNK7WebCore22EmptyFrameLoaderClient17overrideMediaTypeEv` | `bh4bKfeivgQ` |

## remove | `_ZNK9Inspector15RemoteInspector6Client11browserNameEv` | `36hv5tEW5cc` |

## remove | `_ZNK9Inspector15RemoteInspector6Client14browserVersionEv` | `NcuyC-lqbs4` |

## remove | `_ZNK9Inspector22RemoteInspectionTarget3urlEv` | `r20Y87D+ibY` |

## remove | `_ZNK9Inspector22RemoteInspectionTarget4nameEv` | `hep5VUibI2A` |
