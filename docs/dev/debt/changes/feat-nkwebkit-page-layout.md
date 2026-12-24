# libSceNKWebKit

## add Functional

- [WKPage layout, pagination, and scrollbar controls](../../../core/libs/prx/libSceNKWebKit/src/PageLayout.cpp) (libSceNKWebKit) - the fixed layout, pagination, scroll pinning and scrollbar animation setters store their value on the page and the getters return it; nothing is laid out from it. `WKPageHasHorizontalScrollbar` and `WKPageHasVerticalScrollbar` return false until a document is committed and throw after that, because the answer then depends on layout. `WKPageGetPageCount` returns 0, and throws for a committed document while pagination is on.

## remove | `WKPageAreScrollbarAnimationsSuppressed` | `OQYQvowtC6I` |

## remove | `WKPageFixedLayoutSize` | `qMOzfrrKkfo` |

## remove | `WKPageGetGapBetweenPages` | `F-vtAS2uuns` |

## remove | `WKPageGetPageLength` | `FeYrnuEZxkI` |

## remove | `WKPageGetPaginationBehavesLikeColumns` | `QyAWkI0ffLQ` |

## remove | `WKPageGetPaginationMode` | `kk2zHgt--8E` |

## remove | `WKPageGetScrollPinningBehavior` | `L6HDX5ZnQps` |

## remove | `WKPageHasHorizontalScrollbar` | `gqkmh6zYT9U` |

## remove | `WKPageHasVerticalScrollbar` | `gmh9dPLZ8rE` |

## remove | `WKPageSetFixedLayoutSize` | `hwMqSlpTWCk` |

## remove | `WKPageSetGapBetweenPages` | `1UKzOMAA3bM` |

## remove | `WKPageSetPageLength` | `ikZjNtJlWTs` |

## remove | `WKPageSetPaginationBehavesLikeColumns` | `iUarLNk0Dkg` |

## remove | `WKPageSetPaginationLineGridEnabled` | `uqcmh9mV7sI` |

## remove | `WKPageSetPaginationMode` | `JjOoUWau3hA` |

## remove | `WKPageSetScrollPinningBehavior` | `XxfxrsCBl5o` |

## remove | `WKPageSetSuppressScrollbarAnimations` | `mCIjZT8nfvg` |

## remove | `WKPageSetUseFixedLayout` | `0M-vF0rurfc` |

## remove | `WKPageUseFixedLayout` | `OufFIenC01c` |

## remove | `WKPageWillHandleHorizontalScrollEvents` | `pYHt5lL67G8` |
