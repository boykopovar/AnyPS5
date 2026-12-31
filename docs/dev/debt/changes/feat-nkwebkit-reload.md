# libSceNKWebKit

## remove | `WKPageReloadExpiredOnly` |

## remove | `WKPageReloadFromOrigin` |

## remove | `WKPageReload` |

## remove | `WKPageReloadWithoutContentBlockers` |

## add Functional

- [Page reloads](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - every reload asks the server for the whole page: the disk cache of the network process, which upstream uses when the program names a cache directory it can write to, is missing. `WKPageReloadExpiredOnly` therefore sends the request of `WKPageReload`, and `WKPageReloadWithoutContentBlockers` differs in nothing, because content blockers are missing. Compared with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Not compared with a console module. Closes when: the network process has a cache and pages have content blockers.
- [Loading a restored entry](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - an entry with form data stops by name, upstream sends the form again as a `POST` request. The saved referrer of an entry is not sent as `Referer`. Scroll position, state object and form control states of an entry are not given to the page. Only a restored list has entries with these values. Closes when: the request of an entry has its method, body and referrer, and the page gets the saved values.
