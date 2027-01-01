# libSceNKWebKit

## remove | `WKPageLoadAlternateHTMLString` |

## remove | `WKPageLoadAlternateHTMLStringWithUserData` |

## add Functional

- [List items with a blob address below SDK version 6.00](../../../core/libs/prx/libSceNKWebKit/src/PageLoader.cpp) (libSceNKWebKit) - in a program below 6.00 a load of a back-forward list item with a `blob:` address asks the policy question with that address and keeps it as the pending address. Upstream 610.2.2 makes a new `blob:` address, asks with it and stops counting the old one as pending. Closes when: such an item gets a new address below 6.00.
