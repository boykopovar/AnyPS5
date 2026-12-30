# libSceNKWebKit

## remove | `WKPageReloadExpiredOnly` |

## remove | `WKPageReloadFromOrigin` |

## remove | `WKPageReload` |

## remove | `WKPageReloadWithoutContentBlockers` |

## add Functional

- [Page reloads](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - every reload asks the server for the whole page: the disk cache of the network process, which upstream uses when the program names a cache directory it can write to, is missing. `WKPageReloadExpiredOnly` therefore sends the request of `WKPageReload`, and `WKPageReloadWithoutContentBlockers` differs in nothing, because content blockers are missing. Compared with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Not compared with a console module. Closes when: the network process has a cache.
