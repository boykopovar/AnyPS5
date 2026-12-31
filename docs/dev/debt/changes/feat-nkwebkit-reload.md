# libSceNKWebKit

## remove | `WKPageReloadExpiredOnly` |

## remove | `WKPageReloadFromOrigin` |

## remove | `WKPageReload` |

## remove | `WKPageReloadWithoutContentBlockers` |

## add Functional

- [Page reloads](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - every reload asks the server for the whole page: the disk cache of the network process, which upstream uses when the program names a cache directory it can write to, is missing. `WKPageReloadExpiredOnly` therefore sends the request of `WKPageReload`, and `WKPageReloadWithoutContentBlockers` differs in nothing, because content blockers are missing. Compared with PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Not compared with a console module. Closes when: the network process has a cache and pages have content blockers.
- [Loading a restored entry](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - a blob in the form of an entry is left out of the request, as upstream does with an unknown blob. A file is only sent from a guest folder: a host path, a relative path and a link that leaves its folder are answered like a file that cannot be opened, a device stops by name (the first folder may itself be a link); upstream opens every path the console allows. More than 4095 child frames inside each other in a saved state stop by name. So does a copy of the shown entry when the page shows another address than the entry, also after WKPageLoadHTMLString with another base address; upstream stays on the page. Going to the shown entry sends its form again; before 6.00 upstream has a cached answer. Scroll position, state object and form control states of an entry are not given to the page. Only a restored list has entries with these values. Closes when: the page gets the saved values.
- [Files of a page or a form](../../../core/libs/prx/libSceNKWebKit/src/GuestFile.cpp) (libSceNKWebKit) - a file behind a link that leads out of its guest folder is answered like a file that cannot be opened; upstream follows the link. The guest folder is the first folder of the path or the folder of an alias, and only that one may itself be a link. So a folder inside the game folder that was moved to another drive with a junction, or a volume mounted there, gives no pages and no files of a form. Neither does a drive whose driver does not answer `GetFinalPathNameByHandle` with a path, as some RAM disks may (found by reading, not tried). Closes when: the path mapping says which links belong to the setup of the PC.
- [Links behind long host paths](../../../core/libs/prx/libSceNKWebKit/src/GuestFile.cpp) (libSceNKWebKit) - on Linux and macOS the check that a file stays in its guest folder can miss a link that leads out when the host path has as many characters as the system allows (4096 on Linux) or more: the path mapping then gives a relative host path, which the check cannot compare with the folder above. Found by reading, not tried. Closes when: the check gets the folder of a guest path from the path mapping itself.
