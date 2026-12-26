# libSceNKWebKit

## add Functional

- [WKPage layout, pagination, and scrollbar controls](../../../core/libs/prx/libSceNKWebKit/src/PageLayout.cpp) (libSceNKWebKit) - nothing is laid out from the fixed layout, pagination, scroll pinning and scrollbar animation values that the setters store for the getters. `WKPageHasHorizontalScrollbar` and `WKPageHasVerticalScrollbar` throw while a document is committed, because the answer then depends on layout, and return false before that and after the web process ends. `WKPageGetPageCount` returns 0. It throws for a committed document while pagination is on, and from then on if the web process ends in that state, because upstream keeps the last count. `WKPageSetPaginationLineGridEnabled` stores nothing; its getter has its own entry.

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
