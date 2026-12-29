# libSceNKWebKit

## add Functional

- [WebCore::operator<<(TextStream&, const Color&)](../../../core/libs/prx/libSceNKWebKit/src/ColorTextStream.cpp) (libSceNKWebKit) - not compared with a console module. The text is wrong for a title below 3.00: its [WebKit 608.1.48](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WebCore/platform/graphics/Color.h#L76-L79) stores ARGB, this library reads RGBA, so `rgb(0, 8, 0)` gives `#FF000800`, not `#000800`. The `TextStream` of a title of 6.00 and later has 40 bytes; this library writes the older 56, so such a title cannot use this function or the one for a `ColorSpace`. For those titles out-of-line colors and colors flagged `UseColorFunctionSerialization` throw through `NotImplemented_nid_no_patch`. The rest follows [Color.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/platform/graphics/Color.cpp#L224-L227). Closes when: compared with a console module.

## remove | `_ZN7WebCorelsERN3WTF10TextStreamERKNS_5ColorE` | `MkKcrZ9pT0Q` |
