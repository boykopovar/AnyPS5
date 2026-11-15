# libSceNKWebKit

## add Functional

- [WebCore::HistoryItem lifecycle](../../../core/libs/prx/libSceNKWebKit/src/HistoryItem.cpp) - not compared with a console module. The constructors, destructor and `copy` follow pinned [HistoryItem.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/history/HistoryItem.cpp); like its copy constructor, `copy` leaves `documentState`, `shouldOpenExternalURLsPolicy`, `wasRestoredFromSession`, `wasCreatedByJSWithoutUserInteraction`, `shouldRestoreScrollPosition`, `stateObject`, `cachedPage` and the policy container at defaults. `copy` throws for `formData` in the item or a child, a child listed twice or in a cycle, and nesting over 4096. The destructor throws, before changing anything, for `stateObject`, `formData`, `cachedPage`, an engaged policy container or an atom or symbol string it would free. Guest `operator new` and `fastMalloc` use is unchecked.

## remove | `_ZN7WebCore11HistoryItemC1Ev` | `G9Hp-BbB1Cs` |

## remove | `_ZN7WebCore11HistoryItemC2Ev` | `p9lalSG5Ois` |

## remove | `_ZN7WebCore11HistoryItemC1ERKN3WTF6StringES4_` | `5AfAYG74PQE` |

## remove | `_ZN7WebCore11HistoryItemC2ERKN3WTF6StringES4_` | `OWbX4UakOPI` |

## remove | `_ZN7WebCore11HistoryItemC1ERKN3WTF6StringES4_S4_` | `QBp4IOFhbaA` |

## remove | `_ZN7WebCore11HistoryItemC2ERKN3WTF6StringES4_S4_` | `4ZjyKz4IjQo` |

## remove | `_ZN7WebCore11HistoryItemD1Ev` | `ahAkwbH9gio` |

## remove | `_ZN7WebCore11HistoryItemD2Ev` | `D3lMEqYuTXc` |

## remove | `_ZNK7WebCore11HistoryItem4copyEv` | `keZTgaBCdFs` |
