# libSceNKWebKit

## add Functional

- [WebCore::CharacterData mutations](../../../core/libs/prx/libSceNKWebKit/src/DomExports.cpp) (libSceNKWebKit) - not compared with a console module. `setData`, `appendData`, `insertData`, `deleteData` and `replaceData` reuse `CharacterData`, `ExceptionOrVoid` and `WtfAbi::MakeString` to update `node.data` and return `IndexSizeError` when `offset > length` (clamping `count` to avoid 32-bit overflow). `Document` range updates, `MutationObserver` records, layout invalidation and `childrenChanged` notifications are not dispatched. Closes when: compared with a console module.

## remove | `_ZN7WebCore13CharacterData10appendDataERKN3WTF6StringE` | `oENf1QxsRcU` |

## remove | `_ZN7WebCore13CharacterData10deleteDataEjj` | `bl5399SXCSc` |

## remove | `_ZN7WebCore13CharacterData10insertDataEjRKN3WTF6StringE` | `6v9-ne7wt+4` |

## remove | `_ZN7WebCore13CharacterData11replaceDataEjjRKN3WTF6StringE` | `75xioEk4rX0` |

## remove | `_ZN7WebCore13CharacterData7setDataERKN3WTF6StringE` | `nR-7G2rX8Kc` |
