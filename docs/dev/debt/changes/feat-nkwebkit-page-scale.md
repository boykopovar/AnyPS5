# libSceNKWebKit

## remove | `WKPageGetBackingScaleFactor` |

## remove | `WKPageGetScaleFactor` |

## remove | `WKPageSetCustomBackingScaleFactor` |

## add Functional

- [Page and backing scale factors](../../../core/libs/prx/libSceNKWebKit/src/PageZoom.cpp) (libSceNKWebKit) - nothing is laid out or painted at these factors: `WKPageSetCustomBackingScaleFactor` changes only what `WKPageGetBackingScaleFactor` returns, and the factor of the screen is always 1. A commit sets the page scale back to 1, as upstream does.
