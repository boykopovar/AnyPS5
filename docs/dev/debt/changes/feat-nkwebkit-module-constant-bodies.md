# libSceNKWebKit

## add Functional

- [Constant-body exports](../../../core/libs/prx/libSceNKWebKit/src/ModuleConstantBodies.cpp) (libSceNKWebKit) - 36 exports whose body in [WebKit e12a212a](https://github.com/WebKit/WebKit/tree/e12a212a531aeddc11259e8515671cf5188e038d) only returns a constant in the PlayStation build (libwpe `Pasteboard`, curl `ResourceResponse`, non-Cocoa `CredentialStorage`): `FrameLoaderClient` and `EmptyFrameLoaderClient` defaults, `notImplemented()` or `ASSERT_NOT_REACHED()` bodies returning `{ }`, and the `CachedResourceHandleBase` and `PerGlobalObjectWrapperWorld` default constructors, which store a null pointer. Return-slot values (null `String`/`RefPtr`, empty `Vector`/`HashSet`, zero `WKRect`) are zero bytes; a null object or return-slot pointer throws. The two `FrameLoaderClient` placement `operator new` exports return their pointer argument, as `WTF_MAKE_FAST_ALLOCATED` does, in [ArgumentReturn.cpp](../../../core/libs/prx/libSceNKWebKit/src/ArgumentReturn.cpp).

## remove | `WKBundleNodeHandleGetHTMLInputElementAutoFillButtonBounds` | `hjt6ZGKuEfo` |

## remove | `WKBundleNodeHandleGetRenderRect` | `TBGBVDzPzh0` |

## remove | `_ZN7WebCore10Pasteboard10readOriginEv` | `kBiv08+TCFs` |

## remove | `_ZN7WebCore10Pasteboard20typesSafeForBindingsERKN3WTF6StringE` | `LyRrwIE5yMA` |

## remove | `_ZN7WebCore10Pasteboard22readStringInCustomDataERKN3WTF6StringE` | `gygzdpUOeyI` |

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
