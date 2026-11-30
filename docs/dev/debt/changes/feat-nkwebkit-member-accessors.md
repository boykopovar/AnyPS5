# libSceNKWebKit

## add Functional

- [Inspector console, agent and remote inspector state](../../../core/libs/prx/libSceNKWebKit/src/InspectorAccessors.cpp) (libSceNKWebKit) - follows the May 2021 WebKit tree ([ScriptArguments.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/JavaScriptCore/inspector/ScriptArguments.cpp), [RemoteInspector.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/JavaScriptCore/inspector/remote/RemoteInspector.cpp) and the other files the source names); member offsets are compiled from its headers. An offline check against the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` agreed on every export here; that module's WebKit is newer than the 2021 tree, so other members of these classes may sit elsewhere.
- [JSC bindings, debugger, Yarr and WTF thread state](../../../core/libs/prx/libSceNKWebKit/src/JscWtfAccessors.cpp) (libSceNKWebKit) - follows the May 2021 WebKit tree ([DebuggerCallFrame.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/JavaScriptCore/debugger/DebuggerCallFrame.cpp), [AutomaticThread.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WTF/wtf/AutomaticThread.cpp) and the other files the source names); member offsets are compiled from its headers. An offline check against the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` agreed on every export here; that module's WebKit is newer than the 2021 tree, so other members of these classes may sit elsewhere.
- [DOM element, list, guarded-object and command state](../../../core/libs/prx/libSceNKWebKit/src/DomAccessors.cpp) (libSceNKWebKit) - follows the May 2021 WebKit tree ([Element.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/dom/Element.cpp), [XPathResult.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/xml/XPathResult.cpp) and the other files the source names); member offsets are compiled from its headers. An offline check against the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` agreed on every export here; that module's WebKit is newer than the 2021 tree, so other members of these classes may sit elsewhere.
- [frame tree, frame loader and resource loader links](../../../core/libs/prx/libSceNKWebKit/src/FrameAccessors.cpp) (libSceNKWebKit) - follows the May 2021 WebKit tree ([FrameTree.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/page/FrameTree.cpp), [FrameLoader.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/loader/FrameLoader.cpp) and the other files the source names); member offsets are compiled from its headers. An offline check against the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` agreed on every export here; that module's WebKit is newer than the 2021 tree, so other members of these classes may sit elsewhere.
- [widget, scroll view, renderer and hit-test state](../../../core/libs/prx/libSceNKWebKit/src/RenderingAccessors.cpp) (libSceNKWebKit) - follows the May 2021 WebKit tree ([Widget.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/platform/Widget.cpp), [HitTestResult.cpp](https://github.com/WebKit/WebKit/blob/e12a212a531aeddc11259e8515671cf5188e038d/Source/WebCore/rendering/HitTestResult.cpp) and the other files the source names); member offsets are compiled from its headers. An offline check against the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` agreed on every export here; that module's WebKit is newer than the 2021 tree, so other members of these classes may sit elsewhere.

## remove | `_ZN3JSC17DebuggerCallFrame11callerFrameEv` | `zqzpiMbGPjk` |

## remove | `_ZN3JSC4Yarr17RegularExpressionC1ERKS1_` | `MEted8DT97Y` |

## remove | `_ZN3JSC4Yarr17RegularExpressionC2ERKS1_` | `W0owwPgCHfg` |

## remove | `_ZN3WTF15AutomaticThread7tryStopERKNS_14AbstractLockerE` | `EuCGceMHgS8` |


## remove | `_ZN7WebCore11FrameLoader6openerEv` | `P+T9JtolZRw` |



## remove | `_ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv` | `Bi4hN2Y66TM` |

## remove | `_ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE` | `yqlejW6-6OE` |

## remove | `_ZNK3JSC8Bindings10RootObject12globalObjectEv` | `toA08wQSTX8` |

## remove | `_ZNK7WebCore10RenderText8textNodeEv` | `tZoBhu3Y-qY` |

## remove | `_ZNK7WebCore10ScrollView14scrollbarModesERNS_13ScrollbarModeES2_` | `B7gQbkr+FVU` |

## remove | `_ZNK7WebCore10StorageMap6lengthEv` | `R78-0PPJcBk` |

## remove | `_ZNK7WebCore11MessagePort3refEv` | `8qdVicknu9M` |

## remove | `_ZNK7WebCore11XPathResult20invalidIteratorStateEv` | `CtVkHM1vW7A` |

## remove | `_ZNK7WebCore13CSSImportRule4hrefEv` | `Lr3a15XWIGw` |

## remove | `_ZNK7WebCore13HitTestResult10targetNodeEv` | `p8H37RdDza0` |

## remove | `_ZNK7WebCore13HitTestResult21innerNonSharedElementEv` | `B5icjC5-YJ0` |

## remove | `_ZNK7WebCore14ResourceLoader11frameLoaderEv` | `ZeJH5yn7Ye4` |

## remove | `_ZNK7WebCore14StaticNodeList4itemEj` | `ljRSoeZdr5s` |

## remove | `_ZNK7WebCore15SecurityContext14securityOriginEv` | `LJaVcBjiivQ` |

## remove | `_ZNK7WebCore16DOMGuardedObject12globalObjectEv` | `vUx-PsH0wAA` |

## remove | `_ZNK7WebCore16DOMGuardedObject13guardedObjectEv` | `w90fasGOyHU` |

## remove | `_ZNK7WebCore16DOMGuardedObject7isEmptyEv` | `E0LGxTnifDc` |


## remove | `_ZNK7WebCore4Node9renderBoxEv` | `z1-BWq3Vxa4` |

## remove | `_ZNK7WebCore6Editor7Command15isTextInsertionEv` | `zpyebY9tjPM` |

## remove | `_ZNK7WebCore6Widget6parentEv` | `ZRfyTwW-Xx8` |

## remove | `_ZNK7WebCore6Widget9frameRectEv` | `p8dGWrY3d1s` |


## remove | `_ZNK7WebCore7Element18afterPseudoElementEv` | `0mSwGG8QhX4` |

## remove | `_ZNK7WebCore7Element19beforePseudoElementEv` | `ZgKTOshxDEw` |

## remove | `_ZNK7WebCore8FileList4itemEj` | `QmpZNJfjuNE` |

## remove | `_ZNK7WebCore9FrameTree6parentEv` | `1Ohhg185yUQ` |

## remove | `_ZNK9Inspector14ConsoleMessage13argumentCountEv` | `DR5-oCJNvBU` |

## remove | `_ZNK9Inspector15ScriptArguments12globalObjectEv` | `UFKbZ7T8IB4` |

## remove | `_ZNK9Inspector18InjectedScriptBase10hasNoValueEv` | `zm28lXJU440` |

## remove | `_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv` | `Dcu5h6UKIKE` |
