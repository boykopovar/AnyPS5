# libSceNKWebKit

## remove | `WKPageReloadExpiredOnly` |

## remove | `WKPageReloadFromOrigin` |

## remove | `WKPageReload` |

## remove | `WKPageReloadWithoutContentBlockers` |

## add Functional

- [Page reloads](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - every reload asks the server for the whole page: the disk cache of the network process, which upstream uses when the program names a cache directory it can write to, is missing. `WKPageReloadExpiredOnly` therefore sends the request of `WKPageReload`, and `WKPageReloadWithoutContentBlockers` differs in nothing, because content blockers are missing. Compared with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Not compared with a console module. Closes when: the network process has a cache and pages have content blockers.
- [Loading a restored entry](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - a blob in the form of an entry is left out of the request, as upstream does with a blob it does not know, because no blob can be registered here. A file is only sent from a guest folder: a path on a drive or share of the host, a relative path and a link that leaves its folder are answered like a file that cannot be opened, and a device stops by name; upstream opens every path the console allows. More than 4096 child frames inside each other in a saved state stop by name. So does going to a restored copy of the entry that is shown, where upstream stays on the page. Going to the shown entry sends its form again, which upstream answers from its cache before 6.00. Scroll position, state object and form control states of an entry are not given to the page. Only a restored list has entries with these values. Closes when: the page gets the saved values.
