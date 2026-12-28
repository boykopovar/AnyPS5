# libSceNKWebKit

## add Functional

- [Page settings](../../../core/libs/prx/libSceNKWebKit/src/WebCoreSettings.cpp) (libSceNKWebKit) - only the finished exports read the `WebCore::Settings` object of a loaded page: loading still asks the preferences. Only a program from 6.00 to 8.60 or without a version gets the object; for any other the documents have none and the exports throw `NotImplemented`, because it has another layout there. The page pointer stays empty and the image loading timer never starts, so `setMinimumDOMTimerInterval` only stores the value. The background flag starts as the page's own value: a new page that starts with false has it off, where WebKit has it on. The rest follows a compiled 613.1.17, not a console module. That was built without Sony's media player library; with it media source and encrypted media would add three settings and move the flags. An inspector override counts as set when its flag byte is not 0; the compiled 613 ignores a byte above 1.

## remove | `_ZNK7WebCore8Settings15isScriptEnabledEv` | `qDQ3PKPFeKc` |

## remove | `_ZNK7WebCore8Settings16areImagesEnabledEv` | `nNudbOEqKVI` |

## remove | `_ZNK7WebCore8Settings16showDebugBordersEv` | `jXkt81d8RC8` |

## remove | `_ZNK7WebCore8Settings18showRepaintCounterEv` | `1xbdPOXWMkY` |

## remove | `_ZNK7WebCore8Settings18webSecurityEnabledEv` | `ZThM23+9DUQ` |

## remove | `_ZNK7WebCore8Settings23needsSiteSpecificQuirksEv` | `ueZqqz5clfg` |

## remove | `_ZNK7WebCore8Settings26authorAndUserStylesEnabledEv` | `yP8syAvWyWI` |

## remove | `_ZNK7WebCore8Settings28iceCandidateFilteringEnabledEv` | `4QzvMaxdGlw` |
