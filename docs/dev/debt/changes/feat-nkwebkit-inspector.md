# libSceNKWebKit

## add Functional

- [Inspector::BackendDispatcher](../../../core/libs/prx/libSceNKWebKit/src/InspectorBackendDispatcher.cpp) (libSceNKWebKit) - not compared with a console module. The object layouts, error texts and reply format follow [InspectorBackendDispatcher.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/JavaScriptCore/inspector/InspectorBackendDispatcher.cpp#L58-L318) of WebKit 613.1.17 and were compared with a build of WebKit 610.2.8. Two points differ from that build: request ids are `int` instead of `long`, as in 613, and an error code past the table throws where the source reads outside it. After a collision its tables step by a second hash, as in 613, while the `JSON` objects of [WtfJsonObject.cpp](../../../core/libs/prx/libSceNKWebKit/src/WtfJsonObject.cpp) step by 1, 2, 3. Null objects throw. Closes when: compared with a console module.
- [Inspector deleting destructors](../../../core/libs/prx/libSceNKWebKit/src/InspectorBackendDispatcher.cpp) (libSceNKWebKit) - `D0` of `SupplementalBackendDispatcher` ends in `GuestFault` for every object: the classes have pure virtual functions, and the compiler emits only a trap for the deleting destructor of such a class, as a build of WebKit 610.2.8 shows. Closes when: compared with a console module.

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBase11sendFailureERKN3WTF6StringE` | `uEN6W+91atQ` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBase7disableEv` | `GvHRNpJ7Qts` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBaseD1Ev` | `Tp+Q2ZxmFn4` |

## remove | `_ZN9Inspector17BackendDispatcher12CallbackBaseD2Ev` | `eaSD4VTr548` |

## remove | `_ZN9Inspector17BackendDispatcher17sendPendingErrorsEv` | `s8kM7N-y-eI` |

## remove | `_ZN9Inspector17BackendDispatcher19reportProtocolErrorENS0_15CommonErrorCodeERKN3WTF6StringE` | `ayoDeN-D0MM` |

## remove | `_ZN9Inspector17BackendDispatcher27registerDispatcherForDomainERKN3WTF6StringEPNS_29SupplementalBackendDispatcherE` | `PvizYcVs3Zc` |

## remove | `_ZN9Inspector17BackendDispatcher8dispatchERKN3WTF6StringE` | `1HngmisEcBY` |

## remove | `_ZN9Inspector17BackendDispatcherD2Ev` | `l33jN8bqpfs` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherC2ERNS_17BackendDispatcherE` | `r2RAGCixu6c` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD0Ev` | `WmpYOowrcIE` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD1Ev` | `AjSWJSHcOIk` |

## remove | `_ZN9Inspector29SupplementalBackendDispatcherD2Ev` | `YbwxxrfPW10` |

## remove | `_ZNK9Inspector17BackendDispatcher12CallbackBase8isActiveEv` | `5nd7FB7MQhE` |

## remove | `_ZNK9Inspector17BackendDispatcher17hasProtocolErrorsEv` | `ODo1XDHSsx0` |

## remove | `_ZNK9Inspector17BackendDispatcher8isActiveEv` | `dSs0x+rJyoI` |
