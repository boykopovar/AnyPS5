# libSceNKWebKit

## add Functional

- [WebKit member accessors](../../../core/libs/prx/libSceNKWebKit/src/DomState.cpp) (libSceNKWebKit) - 85 accessors, setters and small constructors in `DomState`, `EditingValueState`, `InspectorState`, `JscRuntimeState`, `PageLoaderState`, `RenderingPlatformState`, `TextureMapperLayerState` and `WtfThreadState` read and write guest WebKit objects at offsets compiled from the May 2021 WebKit headers (`e12a212a`; `JSCell::getObject` and the two `createPrototype` use 11.x, where 2021 disagreed). The console's WebKit revision is unknown: the offsets were compared offline with one `libSceNKWebKit.sprx` on randomized memory, never on objects it created. `InspectorFrontendHost` assumes no context menus, `LibWebRTCProvider` no libwebrtc. Parameters are untyped pointers. A null object throws; other invalid pointers fault.

## remove | `_ZN3JSC11FuzzerAgent13getPredictionEPNS_9CodeBlockERKNS_10CodeOriginEm` | `bPu4g9cnHTE` |

## remove | `_ZN3JSC11MarkedBlock13areMarksStaleEv` | `k4PNvKkDUxg` |

## remove | `_ZN3JSC11MarkedBlock6Handle13areMarksStaleEv` | `fmDMZjA+Eg4` |

## remove | `_ZN3JSC13RuntimeMethod15createPrototypeERNS_2VMERNS_14JSGlobalObjectE` | `38B5Qc5Doj0` |

## remove | `_ZN3JSC6JSCell9getObjectEv` | `MNu0IMCZZ6A` |

## remove | `_ZN3JSC8Bindings13RuntimeObject15createPrototypeERNS_2VMERNS_14JSGlobalObjectE` | `HIWq9DRwkyc` |

## remove | `_ZN3WTF10StringView16GraphemeClusters8IteratorC1EOS2_` | `WKOxC3orqKk` |

## remove | `_ZN3WTF10StringView16GraphemeClusters8IteratorC2EOS2_` | `Tuygbxm9F-A` |

## remove | `_ZN3WTF15AutomaticThread9isWaitingERKNS_14AbstractLockerE` | `qGldV9JFaJ8` |

## remove | `_ZN3WTF24AutomaticThreadConditionC1Ev` | `eyBB0eDGq5Y` |

## remove | `_ZN3WTF24AutomaticThreadConditionC2Ev` | `AiOIdr8qlv8` |

## remove | `_ZN7WebCore11DisplayList20FillRectWithGradientC1ERKNS_9FloatRectERNS_8GradientE` | `hgbEy0LBEgc` |

## remove | `_ZN7WebCore11DisplayList20FillRectWithGradientC2ERKNS_9FloatRectERNS_8GradientE` | `J+uDQ2Xphdo` |

## remove | `_ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_` | `Yh3Q1rMIGXo` |

## remove | `_ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_` | `qrmirrWJQR8` |

## remove | `_ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_` | `4vKq7BQr9Og` |

## remove | `_ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_` | `PtI6Z08-raU` |

## remove | `_ZN7WebCore12NamedNodeMap3refEv` | `9GasEzC4uFE` |

## remove | `_ZN7WebCore13GraphicsLayer12setZPositionEf` | `KrJLG5ck2IA` |

## remove | `_ZN7WebCore14ResourceHandle11clearClientEv` | `xCU2xwTBJP8` |

## remove | `_ZN7WebCore16VisibleSelectionC1Ev` | `M2dlUKAGMNM` |

## remove | `_ZN7WebCore16VisibleSelectionC2Ev` | `erxK6j2uncY` |

## remove | `_ZN7WebCore18TextureMapperLayer10setOpacityEf` | `yn2JoBJXOik` |

## remove | `_ZN7WebCore18TextureMapperLayer11setPositionERKNS_10FloatPointE` | `z9VhBzk67Yw` |

## remove | `_ZN7WebCore18TextureMapperLayer12setTransformERKNS_20TransformationMatrixE` | `ETBRnmr8FCA` |

## remove | `_ZN7WebCore18TextureMapperLayer14setAnchorPointERKNS_12FloatPoint3DE` | `490GyRIQAu0` |

## remove | `_ZN7WebCore18TextureMapperLayer15setContentsRectERKNS_9FloatRectE` | `iaaAR8GaGaU` |

## remove | `_ZN7WebCore18TextureMapperLayer19setContentsTileSizeERKNS_9FloatSizeE` | `AO0LHG1yvPw` |

## remove | `_ZN7WebCore18TextureMapperLayer20setChildrenTransformERKNS_20TransformationMatrixE` | `K7YUr62EN+E` |

## remove | `_ZN7WebCore18TextureMapperLayer20setContentsTilePhaseERKNS_9FloatSizeE` | `rvjIztKWq64` |

## remove | `_ZN7WebCore18TextureMapperLayer23setContentsClippingRectERKNS_16FloatRoundedRectE` | `VrIbNi47c+o` |

## remove | `_ZN7WebCore18TextureMapperLayer7setSizeERKNS_9FloatSizeE` | `uD5cnILClQk` |

## remove | `_ZN7WebCore20PasteboardCustomDataC1EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE` | `ec46hZwJups` |

## remove | `_ZN7WebCore20PasteboardCustomDataC1EOS0_` | `71MqbV1TZQA` |

## remove | `_ZN7WebCore20PasteboardCustomDataC1Ev` | `cSUfCJp7YEw` |

## remove | `_ZN7WebCore20PasteboardCustomDataC2EON3WTF6StringEONS1_6VectorINS0_5EntryELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE` | `y-m7ObwVY-8` |

## remove | `_ZN7WebCore20PasteboardCustomDataC2EOS0_` | `HuHO7Bn9W5k` |

## remove | `_ZN7WebCore20PasteboardCustomDataC2Ev` | `8htex21zoHw` |

## remove | `_ZN7WebCore20ScrollingCoordinator13pageDestroyedEv` | `2Nlpj99LvVo` |

## remove | `_ZN7WebCore21InspectorFrontendHost16disconnectClientEv` | `-1X3PhkFDT8` |

## remove | `_ZN7WebCore21InspectorFrontendHostC1EPNS_23InspectorFrontendClientEPNS_4PageE` | `-KdbpcGgEXU` |

## remove | `_ZN7WebCore21InspectorFrontendHostC2EPNS_23InspectorFrontendClientEPNS_4PageE` | `Sdm1lxP+5yA` |

## remove | `_ZN7WebCore24CoordinatedGraphicsLayer21invalidateCoordinatorEv` | `ultFJQj8-yY` |

## remove | `_ZN7WebCore26ContextDestructionObserver16contextDestroyedEv` | `yDx4ChtWlr8` |

## remove | `_ZN7WebCore27CSSComputedStyleDeclaration3refEv` | `p46F89e+PsY` |

## remove | `_ZN7WebCore6Editor7CommandC1Ev` | `WPZPyKB1qYY` |

## remove | `_ZN7WebCore6Editor7CommandC2Ev` | `SjNoAv1glVM` |

## remove | `_ZN7WebCore6Widget12setFrameRectERKNS_7IntRectE` | `PcOXjZjsab4` |

## remove | `_ZN7WebCore7CSSRule10setCssTextERKN3WTF6StringE` | `ix+R6upTWRo` |

## remove | `_ZN9Inspector14ConsoleMessage14incrementCountEv` | `uIIZREKsTQU` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb` | `Po-3sCgpU9c` |

## remove | `_ZN9Inspector22RemoteInspectionTargetaSERKS0_` | `yWefaqPBkOE` |

## remove | `_ZN9Inspector24RemoteControllableTargetaSERKS0_` | `IO2yE8-du0I` |

## remove | `_ZNK7WebCore11FrameLoader20activeDocumentLoaderEv` | `qv3QDQALDk0` |

## remove | `_ZNK7WebCore14ResourceHandle6clientEv` | `Cgh0i6SAWZo` |

## remove | `_ZNK7WebCore17MouseRelatedEvent1xEv` | `B+anQG1XI-A` |

## remove | `_ZNK7WebCore18TextureMapperLayer10hasFiltersEv` | `VLD5cTfiN0o` |

## remove | `_ZNK7WebCore18TextureMapperLayer7opacityEv` | `sWGGR-emFt0` |

## remove | `_ZNK7WebCore18TextureMapperLayer9layerRectEv` | `og6IDmhKqO4` |

## remove | `_ZNK7WebCore18TextureMapperLayer9transformEv` | `gj02Pc41dZk` |

## remove | `_ZNK7WebCore21RenderLayerCompositor15rootRenderLayerEv` | `oYipfXRE1HQ` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine15firstLayoutDoneEv` | `YAoMMSxEIkE` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine23committingFirstRealLoadEv` | `mUNgfT4aGQs` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine28creatingInitialEmptyDocumentEv` | `1Zy6+G3PD0M` |

## remove | `_ZNK7WebCore23FrameLoaderStateMachine32isDisplayingInitialEmptyDocumentEv` | `CeSQvxUUIYs` |

## remove | `_ZNK7WebCore24CachedResourceHandleBase3getEv` | `1yNctDJdXNM` |

## remove | `_ZNK7WebCore24CachedResourceHandleBasecvMS0_PNS_14CachedResourceEEv` | `uTd181B3Y58` |

## remove | `_ZNK7WebCore24CachedResourceHandleBasentEv` | `LwiybUx9yTw` |

## remove | `_ZNK7WebCore24CoordinatedGraphicsLayer17usesContentsLayerEv` | `pf2fwfamoG0` |

## remove | `_ZNK7WebCore4Node13ownerDocumentEv` | `z2YMNmnyqa0` |

## remove | `_ZNK7WebCore6JSNode8nodeTypeERN3JSC14JSGlobalObjectE` | `e9NdD5ijfyA` |

## remove | `_ZNK9Inspector14ConsoleMessage6sourceEv` | `tRhekl227Io` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv` | `Fpchv+-9IbQ` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent8isPausedEv` | `Jgg+mJLsHHs` |
