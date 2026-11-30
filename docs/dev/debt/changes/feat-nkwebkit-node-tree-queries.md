# libSceNKWebKit

## add Functional

- [Node tree queries](../../../core/libs/prx/libSceNKWebKit/src/NodeTreeQueries.cpp) (libSceNKWebKit) - the seven exports follow the pinned [Node.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/dom/Node.cpp#L952-L1201), ContainerNode.cpp and TreeScope.cpp. Node fields come from NodeAbi.hpp; `TreeScope::m_rootNode` 0, `ShadowRoot::m_host` 0xb8 and `WeakPtrImpl::m_ptr` 8 were compiled from the WebKit e12a212a headers (PlayStation features) and agreed with the module with SHA-256 `3af992253665387feeb5df90ff27dff683e3aa270cc4d92a0535b46ab18fa20d` offline.

## remove | `_ZNK7WebCore4Node16computeNodeIndexEv` | `bYKYwPaS8Hw` |

## remove | `_ZNK7WebCore13ContainerNode15countChildNodesEv` | `8B4VW7ug08U` |

## remove | `_ZNK7WebCore4Node14isDescendantOfERKS0_` | `vWbEQjE5O9g` |

## remove | `_ZNK7WebCore4Node26containsIncludingShadowDOMEPKS0_` | `gdWx1H0BU3k` |

## remove | `_ZNK7WebCore4Node10shadowHostEv` | `t-lgJRT2GeA` |

## remove | `_ZNK7WebCore9TreeScope23ancestorNodeInThisScopeEPNS_4NodeE` | `ViHXU52nAU4` |

## remove | `_ZNK7WebCore9TreeScope26ancestorElementInThisScopeEPNS_7ElementE` | `PbiFMWQuGuI` |
