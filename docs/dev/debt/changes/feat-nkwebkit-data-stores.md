# libSceNKWebKit

## remove | `WKHTTPCookieStoreDeleteAllCookies` |

## remove | `WKHTTPCookieStoreSetCookieForHostname` |

## remove | `WKHTTPCookieStoreSetHTTPCookieAcceptPolicy` |

## remove | `WKWebsiteDataStoreCreateNonPersistentDataStore` |

## remove | `WKWebsiteDataStoreCreateWithConfiguration` |

## remove | `WKWebsiteDataStoreDisableNetworkProxySettings` |

## remove | `WKWebsiteDataStoreEnableCustomNetworkProxySettings` |

## remove | `WKWebsiteDataStoreEnableDefaultNetworkProxySettings` |

## remove | `WKWebsiteDataStoreGetHTTPCookieStore` |

## remove | `WKWebsiteDataStoreSetAdditionalRootCA` |

## add Functional

- [Website data stores](../../../core/libs/prx/libSceNKWebKit/src/WebsiteDataStore.cpp) (libSceNKWebKit) - a data store keeps cookies and network settings only. A configured store reads its cookie file name and none of its other paths, limits and flags: a page load has no disk cache, local storage or database. Cookie files are not written: stores with the same file share one jar in memory until the program ends. With a single web process all pages use the cookies and network settings of the first page's store, as upstream. Below 6.00 the functions for cookies, proxy and certificates read the page lists without a lock, as upstream: off the main thread they can crash the program while pages are opened or closed. There a context that has closed its pages of a store can also miss a new proxy and use the old one for its next page, as upstream. Not compared with a console module. Closes when: the cookie file and the caches of a store are kept on disk and compared with a console module.
- [HTTP cookie stores](../../../core/libs/prx/libSceNKWebKit/src/HTTPCookieStore.cpp) (libSceNKWebKit) - which behaviour a program gets depends on its SDK version, which is our rule and not a measurement: below 6.00 the texts of 3.00 to 5.00, from 6.00 to 8.60 the one of 613, from 9.00 on the one of 616. The accept policies 0 and 2 store what the loads of a page bring, because a page load here is always one of the main document. A cookie that a program sets has the same limits as one of a page load. A cookie that replaces another one keeps its place among the cookies that a request sends, upstream moves it to the end. A stop, or a new load that replaces one, takes effect when the main run loop gets to it: when the page is closed, ended or released before that, an answer that comes in between still sets its cookies, while upstream's web process stops the load at once. Closes when: compared with a console module.
- [Network settings of a data store](../../../core/libs/prx/libSceNKWebKit/src/NetworkProxy.cpp) (libSceNKWebKit) - the default is no proxy, one in the environment of the host is not used. An answer that came through the old proxy can still set the sign-in method of a new one, as upstream. The certificates that a program adds are put behind the list of the console; without that list only the added ones count, upstream ignores them then. From 6.00 on they count for all stores until new ones replace them, as upstream. Each load is checked with the present list; upstream before 9.00 goes on using an open connection after a change. An `https` proxy ends every load with curl error 4, our libcurl supports none. The name and password of a proxy are decoded three times, as upstream; a space, `@`, `/`, `?` or `#` works here after one escape, upstream needs three. Client certificates, the network bandwidth and the disk cache of a store are missing. Closes when: compared with a console module.
