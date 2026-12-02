# libSceNKWebKit

## change [WebCore MIME type cache and media queries]

- [WebCore MIME type cache and media queries](../../../core/libs/prx/libSceNKWebKit/src/Mime.cpp) (libSceNKWebKit) - MIMETypeCache, supportedMediaMIMETypes, supportedNonImageMIMETypes and systemPreviewMIMETypes throw (needs mediaplayer.sprx, unpinned HashSet, PS5-only systemPreviewMIMETypes); isSupportedMediaMIMEType answers false for every input until the media engine provides its type set (upstream returns supportedMediaMIMETypes() membership from MediaPlayer::getSupportedTypes under ENABLE(VIDEO)). canShowMIMEType uses [MIMETypeRegistry.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/MIMETypeRegistry.cpp): image, non-image, then the media result, then JSON, text/ types (unsupported text/ false), false otherwise. extensionsForMIMEType returns an empty Vector, matching PlayStation release [ASSERT_NOT_IMPLEMENTED_YET](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/playstation/MIMETypeRegistryPlayStation.cpp#L86-L90); allowedFileExtensions trims one leading dot, dedups case-sensitively.

## remove | `_ZN7WebCore16MIMETypeRegistry15canShowMIMETypeERKN3WTF6StringE` | `HJ3vdF4LmxM` |

## remove | `_ZN7WebCore16MIMETypeRegistry21allowedFileExtensionsERKN3WTF6VectorINS1_6StringELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEES8_` | `GnTXkxscE8k` |

## remove | `_ZN7WebCore16MIMETypeRegistry21extensionsForMIMETypeERKN3WTF6StringE` | `2iORhW4G1F4` |

## remove | `_ZN7WebCore16MIMETypeRegistry24isSupportedMediaMIMETypeERKN3WTF6StringE` | `RNAdd6DpntM` |
