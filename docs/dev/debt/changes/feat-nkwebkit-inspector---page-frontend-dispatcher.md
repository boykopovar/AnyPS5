# libSceNKWebKit

## add Functional

- [Inspector::PageFrontendDispatcher events](../../../core/libs/prx/libSceNKWebKit/src/PageFrontendDispatcher.cpp) (libSceNKWebKit) - Implements the six `Inspector::PageFrontendDispatcher` event exports from [Page.json](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/protocol/Page.json) and [generate_cpp_frontend_dispatcher_implementation.py](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_frontend_dispatcher_implementation.py). Events serialize directly with `StringBuilder::appendQuotedJSONString` and `NumberToString` (emitting `null` for non-finite numbers and preserving `method`/`params` key order) and dispatch via `FrontendRouter::sendEvent`; guest `frameId` copies are bounded at `0x10000000` code units. Closes when: compared with a console module.

## remove | `_ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE` | `cOEmyDiWGOM` |

## remove | `_ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd` | `O7LqfJ24JqM` |

## remove | `_ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE` | `RWWT2HmVAGQ` |

## remove | `_ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE` | `SNxP9g4ifrE` |

## remove | `_ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd` | `hk2Vi4aJODY` |

## remove | `_ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd` | `e50w9CgqAVM` |
