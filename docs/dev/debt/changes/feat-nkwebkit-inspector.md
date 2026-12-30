# libSceNKWebKit

## add Functional

- [Inspector::BackendDispatcher](../../../core/libs/prx/libSceNKWebKit/src/InspectorBackendDispatcher.cpp) (libSceNKWebKit) - not compared with a console module. The object layouts, error texts and reply format follow [InspectorBackendDispatcher.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InspectorBackendDispatcher.cpp#L58-L318) of WebKit 613.1.17 and were compared with a build of WebKit 610.2.8. A request id is a `long` for a program below SDK 6.00, as in that build, and an `int` from 6.00 on. An error code past the table throws where the source reads outside it. The optional id keeps its flag last, where 610 has it first; no header reads it. After a collision its tables step by a second hash, as in 613. The `JSON` objects of [WtfJsonObject.cpp](../../../core/libs/prx/libSceNKWebKit/src/WtfJsonObject.cpp) do so below SDK 9.00, later by 1, 2, 3. Null objects throw. Closes when: compared with a console module.
- [Inspector protocol dispatchers](../../../core/libs/prx/libSceNKWebKit/src/InspectorProtocolExports.cpp) (libSceNKWebKit) - not compared with a console module. The commands of the 22 domains follow the [protocol files](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/protocol) of WebKit 613.1.17. 204 of the 218 gave the same replies as a build of WebKit 610.2.8, which lacks the other 14 or has them with other parameters. Where that build differs the 613 text is followed: a handler error with an empty text is still an error, the dispatcher resolves enum strings, and an async callback arrives with one reference. A number outside the `int` range becomes `INT_MIN`, as the target's conversion gives. Closes when: compared with a console module.
- [Inspector protocol handler calls](../../../core/libs/prx/libSceNKWebKit/src/InspectorProtocol.cpp) (libSceNKWebKit) - all 218 commands call their handlers as in WebKit 613.1.17: the handler returns one `Expected` object through the hidden first argument, as its [generator](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_backend_dispatcher_implementation.py) writes it. For other programs `BackendDispatcher::dispatch` stops by name: below SDK 6.00 for every domain, because WebKit 610 passes an error string and references to the results, and from SDK 9.00 on for Animation, CSS, Console, DOM, DOMDebugger, Debugger, Network, Page and Runtime, which differ in WebKit 616.1.27. A null handler, a null object or array that the protocol requires in a result, and an enum result outside its type throw. Closes when: the handlers of 610 and 616 are called too and one is compared with a console module.
- [Inspector deleting destructors](../../../core/libs/prx/libSceNKWebKit/src/InspectorProtocolExports.cpp) (libSceNKWebKit) - `D0` of `SupplementalBackendDispatcher`, `InspectorTarget`, `RemoteControllableTarget`, `RemoteAutomationTarget`, `RemoteInspector::Client`, `InjectedScriptModule`, the 21 `<Domain>BackendDispatcherHandler` classes, `InspectorAuditAgent`, `InspectorRuntimeAgent` and `InspectorDebuggerAgent` with their thunks ends in `GuestFault` for every object: the classes have pure virtual functions, and the compiler emits only a trap for the deleting destructor of such a class, as a build of WebKit 610.2.8 shows. Closes when: compared with a console module.
- [Inspector::RemoteInspector](../../../core/libs/prx/libSceNKWebKit/src/RemoteInspector.cpp) (libSceNKWebKit) - not compared with a console module. It follows [RemoteInspector.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote/RemoteInspector.cpp#L38-L266) of WebKit 613.1.17 and was compared with a build of WebKit 610.2.8, whose `stop` does not call `closeAutomationSession`. Below SDK 6.00 the client table and the key order of a listing follow the source of 610.2.2 only. The client of WebKit 608 (SDK 1.00 to 2.70), which has six functions, is not served. `connect`, `setup` and `RemoteInspectorServer::start` stay stubs: they need the run loop and the socket thread. Everything that needs a connection throws. Only Cocoa code pauses for automatic inspection, so `waitingForAutomaticInspection` is always false. The destructor throws if parsers are set. Closes when: compared with a console module and `connect` works.
- [Inspector remote targets](../../../core/libs/prx/libSceNKWebKit/src/RemoteInspectorTargets.cpp) (libSceNKWebKit) - not compared with a console module. `RemoteControllableTarget`, `RemoteAutomationTarget` and `RemoteInspectionTarget` follow the [headers](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/remote) of WebKit 613.1.17 and were compared with a build of WebKit 610.2.8. For a program built for SDK 9.00 or later `RemoteInspectionTarget` has the 24 bytes of WebKit 616.1.27, where the byte at 12 is `Inspectable` (0 is allowed) and the process id of the presenting application stands at 16; that form follows the source only. The flag that 616 adds to `RemoteAutomationTarget` at 13 is always written. WebKit 608 (SDK 1.00 to 2.70) has other numbers for the target types; that form is not served. Closes when: compared with a console module.
- [Inspector frontend events](../../../core/libs/prx/libSceNKWebKit/src/InspectorFrontendDispatchers.cpp) (libSceNKWebKit) - not compared with a console module. The 55 events follow the [protocol files](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/protocol) of WebKit 613.1.17 and gave the same messages as a build of WebKit 610.2.8. `customElementStateChanged` and `recordingStarted` take the enum numbers of WebKit 610, 613 and 616, which do not overlap, and stop by name for any other. Closes when: compared with a console module.
- [Inspector::InspectorAgent and InspectorTargetAgent](../../../core/libs/prx/libSceNKWebKit/src/InspectorTargetAgent.cpp) (libSceNKWebKit) - not compared with a console module. They follow [InspectorAgent.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorAgent.cpp#L37-L110) and [InspectorTargetAgent.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorTargetAgent.cpp#L31-L181) of WebKit 613.1.17 and behaved like a build of 610.2.8, whose commands take the error text as a reference; a program below SDK 6.00 gets that form. The form of WebKit 608 (SDK 1.00 to 2.70) is not served: the command `exists` for `setPauseOnStart` and `resume`, a virtual `frontendChannel` and no router in the target agent, no pause state in `InspectorTarget`, whose `connect` and `disconnect` take a channel. Closes when: compared with a console module.
- [Inspector injected scripts](../../../core/libs/prx/libSceNKWebKit/src/InspectorInjectedScript.cpp) (libSceNKWebKit) - not compared with a console module. `InjectedScriptBase`, `InjectedScript`, `InjectedScriptModule`, `InjectedScriptHost`, `InjectedScriptManager` and `PerGlobalObjectWrapperWorld` behaved like a build of WebKit 610.2.8. `InjectedScriptBase` keeps the handle at 16 and the global object at 24, as measured for the getters in FieldGetters.cpp and as in WebKit 613.1.17. WebKit 616.1.27 swaps the two and returns the object itself from `injectedScriptObject`: the getters go by SDK version, and a script that holds either of them stops from SDK 9.00 on. The alias flag of `InjectedScriptHost` stands before the value below SDK 6.00 and behind it from 6.00 on; 608.1.48 (SDK 1.00 to 2.70) has no alias, which is not served. A null global object throws. Nothing here creates an injected script or a wrapper: that needs the script engine. Closes when: compared with a console module.
- [JSC::HandleSet](../../../core/libs/prx/libSceNKWebKit/src/JscStrongHandle.cpp) (libSceNKWebKit) - not compared with a console module. Node, block and set follow [HandleSet.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/heap/HandleSet.h) and HandleBlock.h of WebKit 613.1.17: 80 bytes with a list for cells and one for all other handles. Contents and order of both lists were equal to a build of WebKit 610.2.8. The set has 128 bytes in WebKit 610 and 48 in 616.1.27, so for programs below SDK 6.00 and from 9.00 on `grow` and every copy, assignment or release of a filled handle stop. A handle made from a `VM` does not exist yet. Closes when: compared with a console module.
- [Inspector::ConsoleMessage](../../../core/libs/prx/libSceNKWebKit/src/InspectorConsoleMessage.cpp) (libSceNKWebKit) - not compared with a console module. The accessors, `clear` and the destructors of `ConsoleMessage` and `ScriptArguments` behaved like a build of WebKit 610.2.8; the 88-byte layout follows [ConsoleMessage.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/ConsoleMessage.h) of WebKit 613.1.17. In WebKit 608 (SDK 1.00 to 2.70) the type has four bytes, so the text stands at 16. Only `incrementCount` and `updateRepeatCountInConsole` account for that layout change. The constructors of `ScriptArguments`, `createScriptArguments` and everything that converts a script value stay stubs because they need the script engine. An index past the arguments throws. Closes when: compared with a console module and the constructors exist.
- [Inspector::ScriptDebugServer::removeBreakpointActions](../../../core/libs/prx/libSceNKWebKit/src/InspectorScriptDebugServer.cpp) (libSceNKWebKit) - not compared with a console module. The class does not exist in WebKit 613.1.17, so the function, the offset 160 of its table and the search after a hash collision follow [WebKit 610.2.8](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/JavaScriptCore/inspector/ScriptDebugServer.cpp#L64-L69). 240 sets of colliding ids gave the same buckets as its build. Closes when: compared with a console module.
- [Inspector::InspectorConsoleAgent](../../../core/libs/prx/libSceNKWebKit/src/InspectorConsoleAgent.cpp) (libSceNKWebKit) - not compared with a console module. It follows [InspectorConsoleAgent.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorConsoleAgent.cpp) of WebKit 613.1.17 and behaved like a build of WebKit 610.2.8 except for the newer source names. Below SDK 6.00 the commands take the error text as an argument and source names are those of 610.2.2; WebKit 608 (below 3.00) has other source and level numbers, not served. Script values, or clearing while injected scripts exist, throw because they need the script engine; `enable` has then dropped the stored messages. A frontend of WebKit 616.1.27 also expects a `reason` in `messagesCleared`, a `timestamp` in `messageAdded` and the stack trace as an object; those are not sent. Closes when: compared with a console module and script values are sent.
- [Inspector script agents](../../../core/libs/prx/libSceNKWebKit/src/InspectorJavaScriptAgents.cpp) (libSceNKWebKit) - not compared with a console module. The destructors and small functions of `InspectorAuditAgent`, `InspectorHeapAgent`, `InspectorRuntimeAgent` and `InspectorScriptProfilerAgent` follow their [sources](https://github.com/WebKit/WebKit/tree/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents) in WebKit 613.1.17 and behaved like a build of WebKit 610.2.8. The constructors, the functions that start or stop a profiler and `clearHeapSnapshots` stay stubs because they need `JSC::VM`, so no code here creates these agents. `InspectorRuntimeAgent::enable(String&)` has the signature of 610. The heap agent sends the collection type numbers of the WebKit the program was built against (610, 613 or 616), takes all three and stops by name for any other. Closes when: compared with a console module and the constructors exist.
- [Inspector::InspectorDebuggerAgent](../../../core/libs/prx/libSceNKWebKit/src/InspectorDebuggerAgent.cpp) (libSceNKWebKit) - not compared with a console module. The 232-byte object, its tables, `JSC::Breakpoint`, the flags of `JSC::Debugger` at 40 and the virtual slot 47 of `didClearAsyncStackTraceData` follow [InspectorDebuggerAgent.h](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/agents/InspectorDebuggerAgent.h) and Debugger.h of WebKit 613.1.17. For programs below SDK 6.00 only `assertPaused` and `setPauseOnAssertions(String&, bool)` work, on the object of WebKit 610; from 9.00 on the functions that read past 184, the debugger or a pause reason stop by name, and so do the destructors. A null listener throws. The constructor and the functions that call `JSC::Debugger` or `JSC::VM` stay stubs. Closes when: compared with a console module and the constructor exists.

## change [No-op exports]
- [No-op exports](../../../core/libs/prx/libSceNKWebKit/src/NoOpExports.cpp) (libSceNKWebKit) - 203 exports whose 11.00 body is a bare `ret` still throw (152 C++, 51 C API): no evidence they return `void`. `JSRemoteInspectorServerStart` and `JSRemoteInspectorSetLogToSystemConsole` also throw: upstream they depend on the build or global state (JSRemoteInspector.cpp L72-75, JSRemoteInspectorServer.cpp L33-46). The other 155 bare-`ret` exports are empty: 113 destructors, 2 constructors and 40 declared `void`, among them `JSRemoteInspectorStart`, whose source creates the inspector (L53-58); measured only on 11.00 `libSceNKWebKit.sprx` (SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d`). `JSRemoteInspectorSetParentProcessInformation` is `void` by source only ([JSRemoteInspector.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/API/JSRemoteInspector.cpp#L60-L70)); its 11.00 body was not checked.

## remove | `JSRemoteInspectorStart` | `u2XjomABnhY` |

## remove | `_ZN3JSC9HandleSet4growEv` | `EtAkabgjh3U` |

## remove | `_ZN9Inspector14ConsoleMessage14incrementCountEv` | `uIIZREKsTQU` |

## remove | `_ZN9Inspector14ConsoleMessage5clearEv` | `FjP4ZsLHhpI` |

## remove | `_ZN9Inspector14ConsoleMessageD1Ev` | `iC8g+ZWxbFE` |

## remove | `_ZN9Inspector14ConsoleMessageD2Ev` | `JHSSw7eLWAg` |

## remove | `_ZN9Inspector14InjectedScriptC1ERKS0_` | `w1bUtZYR1Y4` |

## remove | `_ZN9Inspector14InjectedScriptC1Ev` | `gVbkspALW1k` |

## remove | `_ZN9Inspector14InjectedScriptC2ERKS0_` | `VcDzy9LLnYg` |

## remove | `_ZN9Inspector14InjectedScriptC2Ev` | `quDzSFP+4w8` |

## remove | `_ZN9Inspector14InjectedScriptD0Ev` | `FA5W-aFckfU` |

## remove | `_ZN9Inspector14InjectedScriptD1Ev` | `kNbP1x4atrg` |

## remove | `_ZN9Inspector14InjectedScriptD2Ev` | `YEKoSHIvP70` |

## remove | `_ZN9Inspector14InjectedScriptaSERKS0_` | `4cZX7bAkRdA` |

## remove | `_ZN9Inspector14InspectorAgent25evaluateForTestInFrontendERKN3WTF6StringE` | `ikHEfVYiB5g` |

## remove | `_ZN9Inspector14InspectorAgentD0Ev` | `XEzAnNpXVaw` |

## remove | `_ZN9Inspector14InspectorAgentD2Ev` | `evOComLiuD4` |

## remove | `_ZN9Inspector15InspectorTarget17setResumeCallbackEON3WTF8FunctionIFvvEEE` | `mpk5RNj6HKg` |

## remove | `_ZN9Inspector15InspectorTarget5pauseEv` | `JGYMjGdyi+E` |

## remove | `_ZN9Inspector15InspectorTargetC2Ev` | `42nlgcQ5Rv8` |

## remove | `_ZN9Inspector15InspectorTargetD1Ev` | `GtEbqvEBuK4` |

## remove | `_ZN9Inspector15InspectorTargetD2Ev` | `1pOW-QRdqbE` |

## remove | `_ZN9Inspector15RemoteInspector11setupFailedEj` | `Oww35T-VZ34` |

## remove | `_ZN9Inspector15RemoteInspector12stopInternalENS0_10StopSourceE` | `yU4Ev02ViDc` |

## remove | `_ZN9Inspector15RemoteInspector12updateTargetEPNS_24RemoteControllableTargetE` | `PVX51Pp3iFo` |

## remove | `_ZN9Inspector15RemoteInspector13startDisabledEv` | `hvtNX8toVTk` |

## remove | `_ZN9Inspector15RemoteInspector14registerTargetEPNS_24RemoteControllableTargetE` | `OyNM6zDYiTo` |

## remove | `_ZN9Inspector15RemoteInspector14setupCompletedEj` | `gY1GiSuGTtU` |

## remove | `_ZN9Inspector15RemoteInspector15pushListingsNowEv` | `5yD7mtyHFIs` |

## remove | `_ZN9Inspector15RemoteInspector15updateTargetMapEPNS_24RemoteControllableTargetE` | `7GlkHqJMVSc` |

## remove | `_ZN9Inspector15RemoteInspector16pushListingsSoonEv` | `4asyR6+TvFE` |

## remove | `_ZN9Inspector15RemoteInspector16unregisterTargetEPNS_24RemoteControllableTargetE` | `cLwJi62oO5E` |

## remove | `_ZN9Inspector15RemoteInspector19sendMessageToRemoteEjRKN3WTF6StringE` | `PnbfogQQRus` |

## remove | `_ZN9Inspector15RemoteInspector19sendMessageToTargetEjPKc` | `caF3ritf1d4` |

## remove | `_ZN9Inspector15RemoteInspector19updateTargetListingERKNS_24RemoteControllableTargetE` | `lCLtbKBM05c` |

## remove | `_ZN9Inspector15RemoteInspector19updateTargetListingEj` | `XQg8Mv1VjjM` |

## remove | `_ZN9Inspector15RemoteInspector24updateClientCapabilitiesEv` | `VheCZrwJ7hg` |

## remove | `_ZN9Inspector15RemoteInspector27clientCapabilitiesDidChangeEv` | `aanMqRmIwds` |

## remove | `_ZN9Inspector15RemoteInspector27updateHasActiveDebugSessionEv` | `Bi4hN2Y66TM` |

## remove | `_ZN9Inspector15RemoteInspector29nextAvailableTargetIdentifierEv` | `cDm890W5EK8` |

## remove | `_ZN9Inspector15RemoteInspector29waitingForAutomaticInspectionEj` | `1LXGEu7l1es` |

## remove | `_ZN9Inspector15RemoteInspector34updateAutomaticInspectionCandidateEPNS_22RemoteInspectionTargetE` | `viUDmJaqUSw` |

## remove | `_ZN9Inspector15RemoteInspector4stopEv` | `nIUaIX+FH2c` |

## remove | `_ZN9Inspector15RemoteInspector5startEv` | `xxNgaOEz9Es` |

## remove | `_ZN9Inspector15RemoteInspector6ClientC2ERKS1_` | `fm5iMf1GSvg` |

## remove | `_ZN9Inspector15RemoteInspector6ClientC2Ev` | `VwdSDjyPJ6s` |

## remove | `_ZN9Inspector15RemoteInspector6ClientD0Ev` | `qM6EjseJ7ro` |

## remove | `_ZN9Inspector15RemoteInspectorC1Ev` | `XK+J28qoso8` |

## remove | `_ZN9Inspector15RemoteInspectorC2Ev` | `9GV+bfjgtYw` |

## remove | `_ZN9Inspector15RemoteInspectorD0Ev` | `akjIhi9hoC4` |

## remove | `_ZN9Inspector15RemoteInspectorD2Ev` | `fRpvLQylHb0` |

## remove | `_ZN9Inspector15ScriptArgumentsD1Ev` | `cALfJh14EPs` |

## remove | `_ZN9Inspector15ScriptArgumentsD2Ev` | `Y9SIVGvL-80` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE` | `uEN6W+91atQ` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBase7disableEv` | `GvHRNpJ7Qts` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev` | `Tp+Q2ZxmFn4` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev` | `eaSD4VTr548` |

## remove | `_ZN9Inspector17BackendDispatcher17sendPendingErrorsEv` | `s8kM7N-y-eI` |

## remove | `_ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE` | `ayoDeN-D0MM` |

## remove | `_ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE` | `PvizYcVs3Zc` |

## remove | `_ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE` | `1HngmisEcBY` |

## remove | `_ZN9Inspector17BackendDispatcherD2Ev` | `l33jN8bqpfs` |

## remove | `_ZN9Inspector18InjectedScriptBaseC1ERKN3WTF6StringE` | `9j+Pah7d6mg` |

## remove | `_ZN9Inspector18InjectedScriptBaseC1ERKS0_` | `Kd+yyekmbjg` |

## remove | `_ZN9Inspector18InjectedScriptBaseC2ERKN3WTF6StringE` | `8pViWaQiKhA` |

## remove | `_ZN9Inspector18InjectedScriptBaseC2ERKS0_` | `BhGX3nzI6QI` |

## remove | `_ZN9Inspector18InjectedScriptBaseD0Ev` | `BetsiFQjxSU` |

## remove | `_ZN9Inspector18InjectedScriptBaseD1Ev` | `5YuPh3NUQ9Q` |

## remove | `_ZN9Inspector18InjectedScriptBaseD2Ev` | `AMhoOLgG9e8` |

## remove | `_ZN9Inspector18InjectedScriptBaseaSERKS0_` | `5pMktPrQ1pg` |

## remove | `_ZN9Inspector18InjectedScriptHost16clearAllWrappersEv` | `c+YCXKe0E34` |

## remove | `_ZN9Inspector18InjectedScriptHost6createEv` | `2SMzgmzR-6Q` |

## remove | `_ZN9Inspector18InjectedScriptHostC1Ev` | `QFj6QQ4cxXU` |

## remove | `_ZN9Inspector18InjectedScriptHostC2Ev` | `G9G4n6xskuE` |

## remove | `_ZN9Inspector18InjectedScriptHostD0Ev` | `jLnpY6jw8GY` |

## remove | `_ZN9Inspector18InjectedScriptHostD1Ev` | `exkh5YVuwLo` |

## remove | `_ZN9Inspector18InjectedScriptHostD2Ev` | `igYCKlMX2RI` |

## remove | `_ZN9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE` | `FuyOGJaB15A` |

## remove | `_ZN9Inspector18InspectorHeapAgent18willGarbageCollectEv` | `sUpnddNKE3A` |

## remove | `_ZN9Inspector18InspectorHeapAgent29dispatchGarbageCollectedEventENS_8Protocol4Heap17GarbageCollection4TypeEN3WTF7SecondsES6_` | `NQ4SAyyv9yk` |

## remove | `_ZN9Inspector18InspectorHeapAgentD0Ev` | `cbxQvl0FscU` |

## remove | `_ZN9Inspector18InspectorHeapAgentD1Ev` | `nC0Zgj4tVAY` |

## remove | `_ZN9Inspector18InspectorHeapAgentD2Ev` | `t7Sao1Z9Vgc` |

## remove | `_ZN9Inspector19InspectorAuditAgentD0Ev` | `QRVGV6+ykOU` |

## remove | `_ZN9Inspector19InspectorAuditAgentD1Ev` | `seiFdosfod4` |

## remove | `_ZN9Inspector19InspectorAuditAgentD2Ev` | `6jTdIXHSF4E` |

## remove | `_ZN9Inspector20CSSBackendDispatcher6createERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE` | `hEA4jRhQHeE` |

## remove | `_ZN9Inspector20CSSBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE` | `LN2PdsxVp4k` |

## remove | `_ZN9Inspector20CSSBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27CSSBackendDispatcherHandlerE` | `uk137jXZTd8` |

## remove | `_ZN9Inspector20CSSBackendDispatcherD0Ev` | `YylKwUHOZS4` |

## remove | `_ZN9Inspector20DOMBackendDispatcher6createERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE` | `bW3WshEIgsA` |

## remove | `_ZN9Inspector20DOMBackendDispatcherC1ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE` | `khIC4oLafeY` |

## remove | `_ZN9Inspector20DOMBackendDispatcherC2ERNS_17BackendDispatcherEPNS_27DOMBackendDispatcherHandlerE` | `PlM8QvuGgq8` |

## remove | `_ZN9Inspector20DOMBackendDispatcherD0Ev` | `rd+L-TM71fk` |

## remove | `_ZN9Inspector20InjectedScriptModuleC2ERKN3WTF6StringE` | `kyfuY2YfrwA` |

## remove | `_ZN9Inspector20InjectedScriptModuleC2ERKS0_` | `KP6q-p7tajM` |

## remove | `_ZN9Inspector20InjectedScriptModuleD0Ev` | `TnCgJO3CzGw` |

## remove | `_ZN9Inspector20InspectorTargetAgent13targetCreatedERNS_15InspectorTargetE` | `O51Z4cnLYDk` |

## remove | `_ZN9Inspector20InspectorTargetAgent15targetDestroyedERNS_15InspectorTargetE` | `R3QGYKdeeYI` |

## remove | `_ZN9Inspector20InspectorTargetAgent16connectToTargetsEv` | `u6aU7eizxRM` |

## remove | `_ZN9Inspector20InspectorTargetAgent21disconnectFromTargetsEv` | `hb+0MXp9Cgc` |

## remove | `_ZN9Inspector20InspectorTargetAgent26didCommitProvisionalTargetERKN3WTF6StringES4_` | `wny-gONKbF8` |

## remove | `_ZN9Inspector20InspectorTargetAgent27didCreateFrontendAndBackendEPNS_14FrontendRouterEPNS_17BackendDispatcherE` | `DtwAECfqj1w` |

## remove | `_ZN9Inspector20InspectorTargetAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE` | `c4n8cDBXLZ0` |

## remove | `_ZN9Inspector20InspectorTargetAgent31sendMessageFromTargetToFrontendERKN3WTF6StringES4_` | `YyLUhjo8VdI` |

## remove | `_ZN9Inspector20InspectorTargetAgentC1ERNS_14FrontendRouterERNS_17BackendDispatcherE` | `WPvQCdvn+6U` |

## remove | `_ZN9Inspector20InspectorTargetAgentC2ERNS_14FrontendRouterERNS_17BackendDispatcherE` | `9YY6kfBKCV4` |

## remove | `_ZN9Inspector20InspectorTargetAgentD0Ev` | `WerviCFtn04` |

## remove | `_ZN9Inspector20InspectorTargetAgentD1Ev` | `9shFdrb5VAs` |

## remove | `_ZN9Inspector20InspectorTargetAgentD2Ev` | `nIY9DpOIvR8` |

## remove | `_ZN9Inspector21CSSFrontendDispatcher17styleSheetChangedERKN3WTF6StringE` | `ki3Vuu7oPhg` |

## remove | `_ZN9Inspector21CSSFrontendDispatcher17styleSheetRemovedERKN3WTF6StringE` | `OxDS41BqXws` |

## remove | `_ZN9Inspector21CSSFrontendDispatcher23mediaQueryResultChangedEv` | `PQ3n7JgVcUw` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher15documentUpdatedEv` | `jwsSD7ZhRvw` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher16attributeRemovedEiRKN3WTF6StringE` | `xzkqkH5qWbc` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher16childNodeRemovedEii` | `v+mo-+xOSx8` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher16shadowRootPoppedEii` | `73OOfmlKsoY` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher17attributeModifiedEiRKN3WTF6StringES4_` | `HRpZp6CCUcM` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher19didAddEventListenerEi` | `BWgXtAe6mPM` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher20pseudoElementRemovedEii` | `tMyRfRbu-90` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher21characterDataModifiedEiRKN3WTF6StringE` | `NMTIQpo3uXs` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher21childNodeCountUpdatedEii` | `vw0sBeeULiY` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher23willRemoveEventListenerEi` | `WqzBma32q5c` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher25customElementStateChangedEiNS_8Protocol3DOM18CustomElementStateE` | `GYqyvAJtRdw` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher34powerEfficientPlaybackStateChangedEidb` | `B-fuSvib9CA` |

## remove | `_ZN9Inspector21DOMFrontendDispatcher7inspectEi` | `JcUZCNbdFGA` |

## remove | `_ZN9Inspector21HeapBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE` | `zd3EU-HBSf8` |

## remove | `_ZN9Inspector21HeapBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28HeapBackendDispatcherHandlerE` | `vfjcDZZ8eBY` |

## remove | `_ZN9Inspector21InjectedScriptManager10disconnectEv` | `uK-XPIiI+jQ` |

## remove | `_ZN9Inspector21InjectedScriptManager19injectedScriptIdForEPN3JSC14JSGlobalObjectE` | `kqcVtm9p8GE` |

## remove | `_ZN9Inspector21InjectedScriptManager22discardInjectedScriptsEv` | `NW4U-4dzVIU` |

## remove | `_ZN9Inspector21InjectedScriptManagerD0Ev` | `HywoTZ3E+V4` |

## remove | `_ZN9Inspector21InjectedScriptManagerD1Ev` | `dgy+itLNWbM` |

## remove | `_ZN9Inspector21InjectedScriptManagerD2Ev` | `jPHPessHa1Q` |

## remove | `_ZN9Inspector21InspectorConsoleAgent13discardValuesEv` | `Jw82p29mYBk` |

## remove | `_ZN9Inspector21InspectorConsoleAgent29willDestroyFrontendAndBackendENS_16DisconnectReasonE` | `yqlejW6-6OE` |

## remove | `_ZN9Inspector21InspectorConsoleAgentC1ERNS_12AgentContextE` | `11Kr-BPqNGE` |

## remove | `_ZN9Inspector21InspectorConsoleAgentC2ERNS_12AgentContextE` | `BPsYUrdqw34` |

## remove | `_ZN9Inspector21InspectorConsoleAgentD0Ev` | `Cbgna+rzoKg` |

## remove | `_ZN9Inspector21InspectorConsoleAgentD1Ev` | `8-R5U3iiEI8` |

## remove | `_ZN9Inspector21InspectorConsoleAgentD2Ev` | `9majkc5-mso` |

## remove | `_ZN9Inspector21InspectorRuntimeAgentD0Ev` | `ilvKlfjyUHo` |

## remove | `_ZN9Inspector21InspectorRuntimeAgentD1Ev` | `TJmeruk9Dh4` |

## remove | `_ZN9Inspector21InspectorRuntimeAgentD2Ev` | `ME+KyIgladA` |

## remove | `_ZN9Inspector21PageBackendDispatcher6createERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE` | `QUJD3ow+ARM` |

## remove | `_ZN9Inspector21PageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE` | `IYEzYmDr9lQ` |

## remove | `_ZN9Inspector21PageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_28PageBackendDispatcherHandlerE` | `bMH1rw20+e8` |

## remove | `_ZN9Inspector21RemoteInspectorServer9singletonEv` | `T6jaOV62tbI` |

## remove | `_ZN9Inspector22AuditBackendDispatcher6createERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE` | `fYPW6rJM4Lw` |

## remove | `_ZN9Inspector22AuditBackendDispatcherC1ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE` | `wXfO-QmzhV4` |

## remove | `_ZN9Inspector22AuditBackendDispatcherC2ERNS_17BackendDispatcherEPNS_29AuditBackendDispatcherHandlerE` | `Y5miljnycaI` |

## remove | `_ZN9Inspector22AuditBackendDispatcherD0Ev` | `Q10zljdilhw` |

## remove | `_ZN9Inspector22HeapFrontendDispatcher16trackingCompleteEdRKN3WTF6StringE` | `kD4ppqGHUsI` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent11addListenerERNS0_8ListenerE` | `gVyCSJTFRbY` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent12assertPausedERN3WTF6StringE` | `Hkm3Dfu-aW4` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent14removeListenerERNS0_8ListenerE` | `52gEDarUguI` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent17clearPauseDetailsEv` | `5rbqI4X4rOs` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent19failedToParseSourceERKN3WTF6StringES4_iiS4_` | `XYqzGj07i5U` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent20setSuppressAllPausesEb` | `Po-3sCgpU9c` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent21breakpointActionSoundEi` | `lzEtlJdFYEI` |

## remove | `_ZN9Inspector22InspectorDebuggerAgent24clearAsyncStackTraceDataEv` | `DHm6fDoGDBs` |

## remove | `_ZN9Inspector22InspectorDebuggerAgentD0Ev` | `XMJPvWiQWd4` |

## remove | `_ZN9Inspector22InspectorDebuggerAgentD1Ev` | `FB4JbLYOZmA` |

## remove | `_ZN9Inspector22InspectorDebuggerAgentD2Ev` | `z-Wy213lFiE` |

## remove | `_ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE` | `cOEmyDiWGOM` |

## remove | `_ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd` | `O7LqfJ24JqM` |

## remove | `_ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE` | `RWWT2HmVAGQ` |

## remove | `_ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE` | `SNxP9g4ifrE` |

## remove | `_ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd` | `hk2Vi4aJODY` |

## remove | `_ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd` | `e50w9CgqAVM` |

## remove | `_ZN9Inspector22RemoteAutomationTarget11setIsPairedEb` | `VyeMG5If2f8` |

## remove | `_ZN9Inspector22RemoteAutomationTargetC2Ev` | `R1UArToVtOY` |

## remove | `_ZN9Inspector22RemoteAutomationTargetD0Ev` | `ewpJla+Xdkk` |

## remove | `_ZN9Inspector22RemoteAutomationTargetD1Ev` | `tA4JXxjzLVA` |

## remove | `_ZN9Inspector22RemoteAutomationTargetD2Ev` | `yk3V1q4WZhI` |

## remove | `_ZN9Inspector22RemoteInspectionTarget30unpauseForInitializedInspectorEv` | `ECv+6+YUPCE` |

## remove | `_ZN9Inspector22RemoteInspectionTargetC2ERKS0_` | `ShZDGe2pqmk` |

## remove | `_ZN9Inspector22RemoteInspectionTargetC2Ev` | `wurmB0Y21Xs` |

## remove | `_ZN9Inspector22RemoteInspectionTargetD1Ev` | `gw6eHbjfARY` |

## remove | `_ZN9Inspector22RemoteInspectionTargetaSERKS0_` | `yWefaqPBkOE` |

## remove | `_ZN9Inspector23CanvasBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30CanvasBackendDispatcherHandlerE` | `63irgN+Sqf4` |

## remove | `_ZN9Inspector23CanvasBackendDispatcherD0Ev` | `qdKPuKgz4dE` |

## remove | `_ZN9Inspector23TargetBackendDispatcher6createERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE` | `vQzQFaYfxtg` |

## remove | `_ZN9Inspector23TargetBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE` | `LXppT-p0ojg` |

## remove | `_ZN9Inspector23TargetBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30TargetBackendDispatcherHandlerE` | `EgKNWVm7Pv4` |

## remove | `_ZN9Inspector23TargetBackendDispatcherD0Ev` | `h9v3R3VV5mM` |

## remove | `_ZN9Inspector23WorkerBackendDispatcher6createERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE` | `ouuS6yaSDvg` |

## remove | `_ZN9Inspector23WorkerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE` | `jM1GeUyL2ZI` |

## remove | `_ZN9Inspector23WorkerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_30WorkerBackendDispatcherHandlerE` | `NFOpTpQBrc8` |

## remove | `_ZN9Inspector23WorkerBackendDispatcherD0Ev` | `srJj-3x1CkA` |

## remove | `_ZN9Inspector24BrowserBackendDispatcher6createERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE` | `QSyVGX2GyXQ` |

## remove | `_ZN9Inspector24BrowserBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE` | `w4RYpvkqVzY` |

## remove | `_ZN9Inspector24BrowserBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31BrowserBackendDispatcherHandlerE` | `AoNF3RLJ4W8` |

## remove | `_ZN9Inspector24BrowserBackendDispatcherD0Ev` | `s1UIJXfLWkA` |

## remove | `_ZN9Inspector24CanvasFrontendDispatcher13canvasRemovedERKN3WTF6StringE` | `8A0knFNsfrQ` |

## remove | `_ZN9Inspector24CanvasFrontendDispatcher16extensionEnabledERKN3WTF6StringES4_` | `mHLewiXwbMo` |

## remove | `_ZN9Inspector24CanvasFrontendDispatcher16recordingStartedERKN3WTF6StringENS_8Protocol9Recording9InitiatorE` | `16iE1U5SFuk` |

## remove | `_ZN9Inspector24CanvasFrontendDispatcher18clientNodesChangedERKN3WTF6StringE` | `6Ah3qEzF5fg` |

## remove | `_ZN9Inspector24CanvasFrontendDispatcher19canvasMemoryChangedERKN3WTF6StringEd` | `XrTJtDbKnHg` |

## remove | `_ZN9Inspector24ConsoleBackendDispatcher6createERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE` | `lJ3w1fkalI0` |

## remove | `_ZN9Inspector24ConsoleBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE` | `XFzf4GhJqa0` |

## remove | `_ZN9Inspector24ConsoleBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31ConsoleBackendDispatcherHandlerE` | `wSISvG5+77c` |

## remove | `_ZN9Inspector24NetworkBackendDispatcher6createERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE` | `DowkuRBDu1c` |

## remove | `_ZN9Inspector24NetworkBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE` | `e8x71aUZBe4` |

## remove | `_ZN9Inspector24NetworkBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31NetworkBackendDispatcherHandlerE` | `6ahgTYgo898` |

## remove | `_ZN9Inspector24NetworkBackendDispatcherD0Ev` | `6SKAMuUgdIg` |

## remove | `_ZN9Inspector24RemoteControllableTarget4initEv` | `B6OMnyK7ouA` |

## remove | `_ZN9Inspector24RemoteControllableTarget6updateEv` | `mGd9i+ILujA` |

## remove | `_ZN9Inspector24RemoteControllableTargetC2ERKS0_` | `XRmIkQ5gbwA` |

## remove | `_ZN9Inspector24RemoteControllableTargetC2Ev` | `pngra5JlGpI` |

## remove | `_ZN9Inspector24RemoteControllableTargetD0Ev` | `z1TlnsoaCKY` |

## remove | `_ZN9Inspector24RemoteControllableTargetD1Ev` | `Wyh34qiSCN0` |

## remove | `_ZN9Inspector24RemoteControllableTargetD2Ev` | `Zxwv65E2iCs` |

## remove | `_ZN9Inspector24RemoteControllableTargetaSERKS0_` | `IO2yE8-du0I` |

## remove | `_ZN9Inspector24RuntimeBackendDispatcher6createERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE` | `7pQUqytL4AY` |

## remove | `_ZN9Inspector24RuntimeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE` | `VVNqKCMGKTs` |

## remove | `_ZN9Inspector24RuntimeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_31RuntimeBackendDispatcherHandlerE` | `UQLOia3yTW0` |

## remove | `_ZN9Inspector24RuntimeBackendDispatcherD0Ev` | `LKZcmQ6G+v0` |

## remove | `_ZN9Inspector24TargetFrontendDispatcher15targetDestroyedERKN3WTF6StringE` | `eVUG1wzRuAA` |

## remove | `_ZN9Inspector24TargetFrontendDispatcher25dispatchMessageFromTargetERKN3WTF6StringES4_` | `E6XSG7zCNk8` |

## remove | `_ZN9Inspector24TargetFrontendDispatcher26didCommitProvisionalTargetERKN3WTF6StringES4_` | `NWZbcznrH4E` |

## remove | `_ZN9Inspector24WorkerFrontendDispatcher13workerCreatedERKN3WTF6StringES4_S4_` | `Nk-XIvILlUQ` |

## remove | `_ZN9Inspector24WorkerFrontendDispatcher16workerTerminatedERKN3WTF6StringE` | `apl6KD3oTLg` |

## remove | `_ZN9Inspector24WorkerFrontendDispatcher25dispatchMessageFromWorkerERKN3WTF6StringES4_` | `4Mbb6GJcxos` |

## remove | `_ZN9Inspector25DatabaseBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE` | `o34cne4Sze8` |

## remove | `_ZN9Inspector25DatabaseBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE` | `t4zuLZWFIwE` |

## remove | `_ZN9Inspector25DatabaseBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DatabaseBackendDispatcherHandlerE` | `bQh0h2PF49M` |

## remove | `_ZN9Inspector25DatabaseBackendDispatcherD0Ev` | `UDQUp4iBK2A` |

## remove | `_ZN9Inspector25DebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE` | `MYWGcogoxsw` |

## remove | `_ZN9Inspector25DebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE` | `xA129Wck6j4` |

## remove | `_ZN9Inspector25DebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32DebuggerBackendDispatcherHandlerE` | `5Ev5KNi-bdE` |

## remove | `_ZN9Inspector25DebuggerBackendDispatcherD0Ev` | `LSxaF7YhbHs` |

## remove | `_ZN9Inspector25NetworkFrontendDispatcher12dataReceivedERKN3WTF6StringEdii` | `ogFCy9EBtYo` |

## remove | `_ZN9Inspector25NetworkFrontendDispatcher15webSocketClosedERKN3WTF6StringEd` | `NgTYaNYsSsk` |

## remove | `_ZN9Inspector25NetworkFrontendDispatcher16webSocketCreatedERKN3WTF6StringES4_` | `X9OuYB-jm2A` |

## remove | `_ZN9Inspector25NetworkFrontendDispatcher19webSocketFrameErrorERKN3WTF6StringEdS4_` | `RZsx7hJC89c` |

## remove | `_ZN9Inspector25TimelineBackendDispatcher6createERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE` | `aY2-NdiJ7es` |

## remove | `_ZN9Inspector25TimelineBackendDispatcherC1ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE` | `3u2GoRYVhr8` |

## remove | `_ZN9Inspector25TimelineBackendDispatcherC2ERNS_17BackendDispatcherEPNS_32TimelineBackendDispatcherHandlerE` | `aMhqQdD0-Ho` |

## remove | `_ZN9Inspector25TimelineBackendDispatcherD0Ev` | `veTpNwFxcog` |

## remove | `_ZN9Inspector26AnimationBackendDispatcher6createERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE` | `hWtTMIOy3Xc` |

## remove | `_ZN9Inspector26AnimationBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE` | `kmZFGloXNak` |

## remove | `_ZN9Inspector26AnimationBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33AnimationBackendDispatcherHandlerE` | `QXoN8WJ6Elc` |

## remove | `_ZN9Inspector26AnimationBackendDispatcherD0Ev` | `pQ+OGYuSoTM` |

## remove | `_ZN9Inspector26DebuggerFrontendDispatcher19globalObjectClearedEv` | `To0+90ONW9w` |

## remove | `_ZN9Inspector26DebuggerFrontendDispatcher19scriptFailedToParseERKN3WTF6StringES4_iiS4_` | `a-YNP4O13AU` |

## remove | `_ZN9Inspector26DebuggerFrontendDispatcher25playBreakpointActionSoundEi` | `nz2Vn7gXKYE` |

## remove | `_ZN9Inspector26DebuggerFrontendDispatcher7resumedEv` | `CNQLeYqffyw` |

## remove | `_ZN9Inspector26InspectorBackendDispatcher6createERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE` | `4mDB1uYisIk` |

## remove | `_ZN9Inspector26InspectorBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE` | `HngShRrV5kE` |

## remove | `_ZN9Inspector26InspectorBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33InspectorBackendDispatcherHandlerE` | `iA-vC0yvhuU` |

## remove | `_ZN9Inspector26InspectorBackendDispatcherD0Ev` | `98-71sEmEjM` |

## remove | `_ZN9Inspector26LayerTreeBackendDispatcher6createERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE` | `qUWj0hHoNrc` |

## remove | `_ZN9Inspector26LayerTreeBackendDispatcherC1ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE` | `CRqfzns7jWc` |

## remove | `_ZN9Inspector26LayerTreeBackendDispatcherC2ERNS_17BackendDispatcherEPNS_33LayerTreeBackendDispatcherHandlerE` | `aZDf8iQPKdk` |

## remove | `_ZN9Inspector26TimelineFrontendDispatcher16recordingStartedEd` | `zptosxCqOgw` |

## remove | `_ZN9Inspector26TimelineFrontendDispatcher16recordingStoppedEd` | `MzZ1vXfWlaY` |

## remove | `_ZN9Inspector26TimelineFrontendDispatcher18autoCaptureStartedEv` | `gSjDXUEB5Uk` |

## remove | `_ZN9Inspector27AnimationFrontendDispatcher13targetChangedERKN3WTF6StringE` | `hd9m4Ozb-zU` |

## remove | `_ZN9Inspector27AnimationFrontendDispatcher13trackingStartEd` | `bb5o-YHu8vM` |

## remove | `_ZN9Inspector27AnimationFrontendDispatcher16trackingCompleteEd` | `RZHQT5QnVPQ` |

## remove | `_ZN9Inspector27AnimationFrontendDispatcher18animationDestroyedERKN3WTF6StringE` | `bMlLM2uzdB8` |

## remove | `_ZN9Inspector27CSSBackendDispatcherHandlerC2ERKS0_` | `EgHudGJawMs` |

## remove | `_ZN9Inspector27CSSBackendDispatcherHandlerC2Ev` | `CEQjJzzBB+M` |

## remove | `_ZN9Inspector27CSSBackendDispatcherHandlerD0Ev` | `k801tcAVuJg` |

## remove | `_ZN9Inspector27DOMBackendDispatcherHandlerC2ERKS0_` | `6ZXtFYaM5Os` |

## remove | `_ZN9Inspector27DOMBackendDispatcherHandlerC2Ev` | `I+pR0r79q1A` |

## remove | `_ZN9Inspector27DOMBackendDispatcherHandlerD0Ev` | `Nj40sbvN+pk` |

## remove | `_ZN9Inspector27DOMStorageBackendDispatcher6createERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE` | `IU2hAFuSeo0` |

## remove | `_ZN9Inspector27DOMStorageBackendDispatcherC1ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE` | `61EC2LTV350` |

## remove | `_ZN9Inspector27DOMStorageBackendDispatcherC2ERNS_17BackendDispatcherEPNS_34DOMStorageBackendDispatcherHandlerE` | `KP5mNSzvl9M` |

## remove | `_ZN9Inspector27DOMStorageBackendDispatcherD0Ev` | `xcuJj4t8vWQ` |

## remove | `_ZN9Inspector27InspectorFrontendDispatcher25evaluateForTestInFrontendERKN3WTF6StringE` | `jALEBkxiGfU` |

## remove | `_ZN9Inspector27LayerTreeFrontendDispatcher18layerTreeDidChangeEv` | `eS6QfGn5eCY` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorld10getWrapperEPN3JSC14JSGlobalObjectE` | `RVTSv7erUVw` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorld16clearAllWrappersEv` | `aTRth+22E8I` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC1ERKS0_` | `L-Fn-NcbXuk` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC1Ev` | `bgd3ki6qpxU` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC2ERKS0_` | `WN6O1SjvVRo` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldC2Ev` | `8rjATNfmywY` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldD1Ev` | `N4KQNE+qIp8` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldD2Ev` | `s4-olElR8+M` |

## remove | `_ZN9Inspector27PerGlobalObjectWrapperWorldaSERKS0_` | `RE9ECIrD-9U` |

## remove | `_ZN9Inspector28DOMDebuggerBackendDispatcher6createERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE` | `sFGaQpsGDc4` |

## remove | `_ZN9Inspector28DOMDebuggerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE` | `n169H+q43G0` |

## remove | `_ZN9Inspector28DOMDebuggerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_35DOMDebuggerBackendDispatcherHandlerE` | `a-1bf8VqyHk` |

## remove | `_ZN9Inspector28HeapBackendDispatcherHandlerC2ERKS0_` | `IDYAnLE0+kM` |

## remove | `_ZN9Inspector28HeapBackendDispatcherHandlerC2Ev` | `tai-HSaPBZU` |

## remove | `_ZN9Inspector28HeapBackendDispatcherHandlerD0Ev` | `k4HfprWhc0Q` |

## remove | `_ZN9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE` | `2SiHIPaxvxw` |

## remove | `_ZN9Inspector28InspectorScriptProfilerAgent8addEventEN3WTF7SecondsES2_N3JSC15ProfilingReasonE` | `CCjsMjCwCWE` |

## remove | `_ZN9Inspector28InspectorScriptProfilerAgentD0Ev` | `ikTNlkIaVhU` |

## remove | `_ZN9Inspector28InspectorScriptProfilerAgentD1Ev` | `XAqBKPLfJnQ` |

## remove | `_ZN9Inspector28PageBackendDispatcherHandlerC2ERKS0_` | `Eh7uskcjFl4` |

## remove | `_ZN9Inspector28PageBackendDispatcherHandlerC2Ev` | `xAE5zO3kEi0` |

## remove | `_ZN9Inspector28PageBackendDispatcherHandlerD0Ev` | `AEnBqqmNJBA` |

## remove | `_ZN9Inspector29AuditBackendDispatcherHandlerC2ERKS0_` | `SZRzgfkPiGA` |

## remove | `_ZN9Inspector29AuditBackendDispatcherHandlerC2Ev` | `4hsvw3h04JU` |

## remove | `_ZN9Inspector29AuditBackendDispatcherHandlerD0Ev` | `m+Ju06sMg5k` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE` | `r2RAGCixu6c` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD0Ev` | `WmpYOowrcIE` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD1Ev` | `AjSWJSHcOIk` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD2Ev` | `YbwxxrfPW10` |

## remove | `_ZN9Inspector30CanvasBackendDispatcherHandlerC2ERKS0_` | `60+np84nu94` |

## remove | `_ZN9Inspector30CanvasBackendDispatcherHandlerC2Ev` | `eNLB1x1rwMk` |

## remove | `_ZN9Inspector30CanvasBackendDispatcherHandlerD0Ev` | `Rcqpep1AOTM` |

## remove | `_ZN9Inspector30TargetBackendDispatcherHandlerC2ERKS0_` | `9RYsSzqyNrM` |

## remove | `_ZN9Inspector30TargetBackendDispatcherHandlerC2Ev` | `vfXUizQrSRo` |

## remove | `_ZN9Inspector30TargetBackendDispatcherHandlerD0Ev` | `qjHCYVd2NH0` |

## remove | `_ZN9Inspector30WorkerBackendDispatcherHandlerC2ERKS0_` | `3fxY0RvS5h0` |

## remove | `_ZN9Inspector30WorkerBackendDispatcherHandlerC2Ev` | `JZZchPyTk2k` |

## remove | `_ZN9Inspector30WorkerBackendDispatcherHandlerD0Ev` | `MPv4gGj4a4I` |

## remove | `_ZN9Inspector31BrowserBackendDispatcherHandlerC2ERKS0_` | `Uj4E1Axicy4` |

## remove | `_ZN9Inspector31BrowserBackendDispatcherHandlerC2Ev` | `bAc0bWqJiE0` |

## remove | `_ZN9Inspector31BrowserBackendDispatcherHandlerD0Ev` | `w4tKwcFJp-c` |

## remove | `_ZN9Inspector31ConsoleBackendDispatcherHandlerC2ERKS0_` | `F3ILcSPTa-c` |

## remove | `_ZN9Inspector31ConsoleBackendDispatcherHandlerC2Ev` | `iBQ6lAQw5Hw` |

## remove | `_ZN9Inspector31ConsoleBackendDispatcherHandlerD0Ev` | `cEcdsDQcKXU` |

## remove | `_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallback11sendSuccessERKN3WTF6StringES5_i` | `g3ladeyxtWk` |

## remove | `_ZN9Inspector31NetworkBackendDispatcherHandler20LoadResourceCallbackD1Ev` | `6nkw2jvWJUY` |

## remove | `_ZN9Inspector31NetworkBackendDispatcherHandlerC2ERKS0_` | `wFpxQmjDScM` |

## remove | `_ZN9Inspector31NetworkBackendDispatcherHandlerC2Ev` | `zm2i2w7R9tU` |

## remove | `_ZN9Inspector31NetworkBackendDispatcherHandlerD0Ev` | `6eATaUH-V4Q` |

## remove | `_ZN9Inspector31RuntimeBackendDispatcherHandlerC2ERKS0_` | `ZVwY7ywc-0U` |

## remove | `_ZN9Inspector31RuntimeBackendDispatcherHandlerC2Ev` | `fK+DFgxPnbY` |

## remove | `_ZN9Inspector31RuntimeBackendDispatcherHandlerD0Ev` | `P01hbLcSwL8` |

## remove | `_ZN9Inspector31ScriptProfilerBackendDispatcher6createERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE` | `pvAkZRnxwHg` |

## remove | `_ZN9Inspector31ScriptProfilerBackendDispatcherC1ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE` | `3i2WgunIGIQ` |

## remove | `_ZN9Inspector31ScriptProfilerBackendDispatcherC2ERNS_17BackendDispatcherEPNS_38ScriptProfilerBackendDispatcherHandlerE` | `HVKPCah7GPU` |

## remove | `_ZN9Inspector31ScriptProfilerBackendDispatcherD0Ev` | `8fxZwyicsRQ` |

## remove | `_ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD1Ev` | `vlJgDNWp6EM` |

## remove | `_ZN9Inspector32DatabaseBackendDispatcherHandler18ExecuteSQLCallbackD2Ev` | `UpfMQXD5L4M` |

## remove | `_ZN9Inspector32DatabaseBackendDispatcherHandlerC2ERKS0_` | `B1a1QgRyfug` |

## remove | `_ZN9Inspector32DatabaseBackendDispatcherHandlerC2Ev` | `PL2LcQggy9Q` |

## remove | `_ZN9Inspector32DatabaseBackendDispatcherHandlerD0Ev` | `8XCozccg+jU` |

## remove | `_ZN9Inspector32DebuggerBackendDispatcherHandlerC2ERKS0_` | `JhsJWxsvkZg` |

## remove | `_ZN9Inspector32DebuggerBackendDispatcherHandlerC2Ev` | `tGIL+vkTlJA` |

## remove | `_ZN9Inspector32DebuggerBackendDispatcherHandlerD0Ev` | `TI5ES3rnuTI` |

## remove | `_ZN9Inspector32ScriptProfilerFrontendDispatcher13trackingStartEd` | `wf6EuM9IZW0` |

## remove | `_ZN9Inspector32TimelineBackendDispatcherHandlerC2ERKS0_` | `kFw-B-SsQUM` |

## remove | `_ZN9Inspector33AnimationBackendDispatcherHandlerC2ERKS0_` | `ueohGT35aPU` |

## remove | `_ZN9Inspector33AnimationBackendDispatcherHandlerC2Ev` | `Az0wDZ2JLeY` |

## remove | `_ZN9Inspector33AnimationBackendDispatcherHandlerD0Ev` | `sHIZ2KSx1C4` |

## remove | `_ZN9Inspector33ApplicationCacheBackendDispatcher6createERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE` | `40j-usQaBwE` |

## remove | `_ZN9Inspector33ApplicationCacheBackendDispatcherC1ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE` | `DS4MYWsBtZM` |

## remove | `_ZN9Inspector33ApplicationCacheBackendDispatcherC2ERNS_17BackendDispatcherEPNS_40ApplicationCacheBackendDispatcherHandlerE` | `NDsGZA8ppAQ` |

## remove | `_ZN9Inspector33ApplicationCacheBackendDispatcherD0Ev` | `IzIy0lJWD08` |

## remove | `_ZN9Inspector33InspectorBackendDispatcherHandlerC2ERKS0_` | `RSa71yEfRqU` |

## remove | `_ZN9Inspector33InspectorBackendDispatcherHandlerC2Ev` | `psb-WHk17uM` |

## remove | `_ZN9Inspector33InspectorBackendDispatcherHandlerD0Ev` | `REOBGOfo4WE` |

## remove | `_ZN9Inspector33LayerTreeBackendDispatcherHandlerC2ERKS0_` | `p+K1iHfbEbY` |

## remove | `_ZN9Inspector33LayerTreeBackendDispatcherHandlerC2Ev` | `xnIArSSzecM` |

## remove | `_ZN9Inspector33LayerTreeBackendDispatcherHandlerD0Ev` | `ClO-QNFpK2k` |

## remove | `_ZN9Inspector34ApplicationCacheFrontendDispatcher19networkStateUpdatedEb` | `hMmahzTAYpo` |

## remove | `_ZN9Inspector34ApplicationCacheFrontendDispatcher29applicationCacheStatusUpdatedERKN3WTF6StringES4_i` | `WuHl28C+7k0` |

## remove | `_ZN9Inspector34DOMStorageBackendDispatcherHandlerC2ERKS0_` | `ti05wqo4hwA` |

## remove | `_ZN9Inspector34DOMStorageBackendDispatcherHandlerC2Ev` | `8Y6RLatuTeM` |

## remove | `_ZN9Inspector34DOMStorageBackendDispatcherHandlerD0Ev` | `kfT6hC5SF+g` |

## remove | `_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2ERKS0_` | `NlMX-au+A9M` |

## remove | `_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerC2Ev` | `54Tc57Y9FUA` |

## remove | `_ZN9Inspector35DOMDebuggerBackendDispatcherHandlerD0Ev` | `VF5HDDm3ZMk` |

## remove | `_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2ERKS0_` | `HK0XarL0FJ0` |

## remove | `_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerC2Ev` | `4dhx-ioq00U` |

## remove | `_ZN9Inspector38ScriptProfilerBackendDispatcherHandlerD0Ev` | `yaBlj3xh9TA` |

## remove | `_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2ERKS0_` | `jHgwTMWTHPc` |

## remove | `_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerC2Ev` | `YUU0Q9XyjqE` |

## remove | `_ZN9Inspector40ApplicationCacheBackendDispatcherHandlerD0Ev` | `pbs5-GMRRKY` |

## remove | `_ZNK9Inspector14ConsoleMessage12globalObjectEv` | `ijTy57nFYLw` |

## remove | `_ZNK9Inspector14ConsoleMessage13argumentCountEv` | `DR5-oCJNvBU` |

## remove | `_ZNK9Inspector14ConsoleMessage4typeEv` | `mX2cjtETZtI` |

## remove | `_ZNK9Inspector14ConsoleMessage5levelEv` | `gD32LzUw9AQ` |

## remove | `_ZNK9Inspector14ConsoleMessage6sourceEv` | `tRhekl227Io` |

## remove | `_ZNK9Inspector15AsyncStackTrace20buildInspectorObjectEv` | `XS8CSiOlDVI` |

## remove | `_ZNK9Inspector15InspectorTarget8isPausedEv` | `KrfpsXXdW-w` |

## remove | `_ZNK9Inspector15RemoteInspector16listingForTargetERKNS_24RemoteControllableTargetE` | `w+T7oawE1mg` |

## remove | `_ZNK9Inspector15RemoteInspector21hasActiveDebugSessionEv` | `P0V8cbW+Z-E` |

## remove | `_ZNK9Inspector15RemoteInspector26listingForInspectionTargetERKNS_22RemoteInspectionTargetE` | `jsYJFoq3pQo` |

## remove | `_ZNK9Inspector15RemoteInspector6Client11browserNameEv` | `36hv5tEW5cc` |

## remove | `_ZNK9Inspector15RemoteInspector6Client14browserVersionEv` | `NcuyC-lqbs4` |

## remove | `_ZNK9Inspector15RemoteInspector7enabledEv` | `iTANhsf3zHk` |

## remove | `_ZNK9Inspector15ScriptArguments10argumentAtEm` | `8cAU0GeME54` |

## remove | `_ZNK9Inspector15ScriptArguments12globalObjectEv` | `UFKbZ7T8IB4` |

## remove | `_ZNK9Inspector15ScriptCallFrame20buildInspectorObjectEv` | `k0+WgfI1FWM` |

## remove | `_ZNK9Inspector15ScriptCallFrame7isEqualERKS0_` | `osFy-sM72sI` |

## remove | `_ZNK9Inspector15ScriptCallStack19buildInspectorArrayEv` | `7SpuXhuQ4xs` |

## remove | `_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv` | `5nd7FB7MQhE` |

## remove | `_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv` | `ODo1XDHSsx0` |

## remove | `_ZNK9Inspector17BackendDispatcher8isActiveEv` | `dSs0x+rJyoI` |

## remove | `_ZNK9Inspector18InjectedScriptBase10hasNoValueEv` | `zm28lXJU440` |

## remove | `_ZNK9Inspector18InjectedScriptBase31hasAccessToInspectedScriptStateEv` | `gNQcjhVwM+U` |

## remove | `_ZNK9Inspector19InspectorAuditAgent14hasActiveAuditEv` | `Dcu5h6UKIKE` |

## remove | `_ZNK9Inspector20InspectorTargetAgent14connectionTypeEv` | `3wDKZRIqEA0` |

## remove | `_ZNK9Inspector21InspectorConsoleAgent22developerExtrasEnabledEv` | `7zFt1IsCMf4` |

## remove | `_ZNK9Inspector21InspectorConsoleAgent7enabledEv` | `2IKm-BXcq9g` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent17breakpointsActiveEv` | `Fpchv+-9IbQ` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent27pauseOnNextStatementEnabledEv` | `25lgQJ93JO4` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent7enabledEv` | `1DD+9cjt3hU` |

## remove | `_ZNK9Inspector22InspectorDebuggerAgent8isPausedEv` | `Jgg+mJLsHHs` |

## remove | `_ZNK9Inspector22RemoteAutomationTarget8isPairedEv` | `ew8ebxoQMLo` |

## remove | `_ZNK9Inspector22RemoteInspectionTarget20remoteControlAllowedEv` | `QGapaf1-Pp0` |

## remove | `_ZNK9Inspector22RemoteInspectionTarget3urlEv` | `r20Y87D+ibY` |

## remove | `_ZNK9Inspector22RemoteInspectionTarget4nameEv` | `hep5VUibI2A` |

## remove | `_ZNK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv` | `tH-+IbGsGNE` |

## remove | `_ZThn16_N9Inspector14InspectorAgentD0Ev` | `UQzEKNbOEzI` |

## remove | `_ZThn16_N9Inspector14InspectorAgentD1Ev` | `EbEbBKHhqvM` |

## remove | `_ZThn16_N9Inspector18InspectorHeapAgentD0Ev` | `6ZG4asYB-+M` |

## remove | `_ZThn16_N9Inspector18InspectorHeapAgentD1Ev` | `L+EQZi9lhrE` |

## remove | `_ZThn16_N9Inspector19InspectorAuditAgentD0Ev` | `OqPy5+E3JrY` |

## remove | `_ZThn16_N9Inspector20InspectorTargetAgentD0Ev` | `tSxzKJq0HIw` |

## remove | `_ZThn16_N9Inspector20InspectorTargetAgentD1Ev` | `5U-VsLRlRsY` |

## remove | `_ZThn16_N9Inspector21InspectorConsoleAgentD0Ev` | `wCnSbQWYyP4` |

## remove | `_ZThn16_N9Inspector21InspectorConsoleAgentD1Ev` | `gal08O8mPU4` |

## remove | `_ZThn16_N9Inspector21InspectorRuntimeAgentD0Ev` | `AqqoCHSoK7Y` |

## remove | `_ZThn16_N9Inspector21InspectorRuntimeAgentD1Ev` | `TxVzovyEODc` |

## remove | `_ZThn16_N9Inspector22InspectorDebuggerAgentD0Ev` | `Bt4ps1bQCis` |

## remove | `_ZThn16_N9Inspector22InspectorDebuggerAgentD1Ev` | `a7fTFoY9UJw` |

## remove | `_ZThn16_N9Inspector28InspectorScriptProfilerAgentD0Ev` | `dbzPEmNY4C0` |

## remove | `_ZThn16_N9Inspector28InspectorScriptProfilerAgentD1Ev` | `8h1tiaq-9Fc` |

## remove | `_ZThn24_N9Inspector18InspectorHeapAgent17didGarbageCollectEN3JSC15CollectionScopeE` | `pyCXumhqCwA` |

## remove | `_ZThn24_N9Inspector18InspectorHeapAgent18willGarbageCollectEv` | `uvdBMpdVn1A` |

## remove | `_ZThn24_N9Inspector18InspectorHeapAgentD1Ev` | `kyf-GqSLmwg` |

## remove | `_ZThn24_N9Inspector22InspectorDebuggerAgentD0Ev` | `U6TtqBmL14A` |

## remove | `_ZThn24_N9Inspector22InspectorDebuggerAgentD1Ev` | `L9K9PzqUWDA` |

## remove | `_ZThn24_N9Inspector28InspectorScriptProfilerAgent17didEvaluateScriptEN3WTF7SecondsEN3JSC15ProfilingReasonE` | `wOPGv1BomT4` |

## remove | `_ZThn24_N9Inspector28InspectorScriptProfilerAgentD0Ev` | `ei92h4vDiPU` |

## remove | `_ZThn24_N9Inspector28InspectorScriptProfilerAgentD1Ev` | `G4J2MwKCa2Q` |

## remove | `_ZThn24_NK9Inspector28InspectorScriptProfilerAgent18isAlreadyProfilingEv` | `W5zgLuJ-xXU` |
