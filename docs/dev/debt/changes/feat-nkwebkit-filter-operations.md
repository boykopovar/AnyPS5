# libSceNKWebKit

## change [Filter operations]

- [Filter operations](../../../core/libs/prx/libSceNKWebKit/src/FilterOperation.cpp) (libSceNKWebKit) - not compared with a console module. `Default`, `InvertLightness`, `Blur` and `DropShadow` follow 613.1.17 [FilterOperation.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/graphics/filters/FilterOperation.cpp) with the vtable, `Length` and type of the title's version. These stop by name: below 6.00 the drop shadow, whose `Color` has another form there, and the `blend` slot of blur; from 9.00 the `blend` slot of the drop shadow and that of blur with a composite operation other than Replace. `blend` with `double, bool`, `transformColor` and `inverseTransformColor` of `InvertLightness` are in the 3.20 list only and do not clamp. Blending a shadow colour outside sRGB stops too. Unreadable arguments and unwritable results throw. Closes when: compared with a console module.
