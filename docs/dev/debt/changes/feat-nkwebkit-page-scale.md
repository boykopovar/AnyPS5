# libSceNKWebKit

## remove | `WKPageGetBackingScaleFactor` |

## remove | `WKPageGetScaleFactor` |

## remove | `WKPageSetCustomBackingScaleFactor` |

## add Functional

- [Page and backing scale factors](../../../core/libs/prx/libSceNKWebKit/src/PageZoom.cpp) (libSceNKWebKit) - nothing is laid out or painted at these factors: `WKPageSetCustomBackingScaleFactor` changes only what `WKPageGetBackingScaleFactor` returns, and the factor of the screen is always 1. A commit sets the page scale back to 1, as upstream does; in a program of SDK version below 6.00 it stays when the load has the address of the current list item, as in 610.2.2. The scale comes back before the finish callback when an alternate page takes over an item of the list. A scale set inside a callback of the load may be 1 again until the web process has read it. Both as in PC builds of upstream 610.2.8, 613.1.17 and 616.1.27. Not compared with a console module. Closes when: compared with a console module.
