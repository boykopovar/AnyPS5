# libSceNKWebKit

## add Functional

- [Website data stores](../../../core/libs/prx/libSceNKWebKit/src/WebsiteDataStore.cpp) (libSceNKWebKit) - WKWebsiteDataStoreCreateNonPersistentDataStore and WKWebsiteDataStoreGetDefaultDataStore build the same object; neither persistence nor a session is modelled, so the two differ only in object identity. The default store singleton is leaked intentionally to avoid destructor-order issues. The HTTPCookieStore holds no cookies. WKWebsiteDataStoreCreateWithConfiguration keeps a shared reference to the caller's configuration instead of copying it. Console module ABI and behaviour are unverified. Closes when: compared with a console module.

## remove | `WKWebsiteDataStoreCreateNonPersistentDataStore` | `hzBAQGt4hMw` |

## remove | `WKWebsiteDataStoreCreateWithConfiguration` | `gJCqCiXkwDU` |

## remove | `WKWebsiteDataStoreGetDefaultDataStore` | `1Y6ds6X6q+8` |

## remove | `WKWebsiteDataStoreGetHTTPCookieStore` | `hOXOdd6Lp5g` |
