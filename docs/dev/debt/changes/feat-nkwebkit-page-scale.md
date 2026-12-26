# libSceNKWebKit

## remove | `WKPageGetBackingScaleFactor` |

## remove | `WKPageGetScaleFactor` |

## remove | `WKPageSetCustomBackingScaleFactor` |

## add Functional

- [Page and backing scale factors](../../../core/libs/prx/libSceNKWebKit/src/PageZoom.cpp) (libSceNKWebKit) - nothing is laid out or painted at these factors: `WKPageSetCustomBackingScaleFactor` changes only what `WKPageGetBackingScaleFactor` returns, and the factor of the screen is always 1. A commit sets the page scale back to 1, as upstream does; in a program of SDK version below 6.00 it stays when the load has the address of the current list item, as in 610.2.2. A scale set inside `didStartProvisionalNavigation` is lost at the commit, where WebKit mostly keeps it: there the web process takes the scale after its own reset and reports it back. From 6.00 to 8.60 the scale is also lost when an alternate page takes over the item of an open policy question, where 613.1.17 restores it after the commit.
