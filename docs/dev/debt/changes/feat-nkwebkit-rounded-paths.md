# libSceNKWebKit

## add Functional

- [Path::addRoundedRect](../../../core/libs/prx/libSceNKWebKit/src/Path.cpp) (libSceNKWebKit) - neither overload is measured on a console. Both use the existing path layout when the SDK version is zero or at least 6.00 and below 9.00. Other versions stop by name. Both strategies use cubic curves on Cairo and fall back to a plain rectangle for radii that do not fit per WebKit 613.1.17 [Path.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/Path.cpp#L83-L166) and [FloatRoundedRect.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/FloatRoundedRect.cpp#L159-L168). Closes when: all title versions are supported and compared with a console module.
