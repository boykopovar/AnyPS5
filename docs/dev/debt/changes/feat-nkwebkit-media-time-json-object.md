# libSceNKWebKit

## add Functional

- [WTF::MediaTime::toJSONObject](../../../core/libs/prx/libSceNKWebKit/src/WtfMediaTimeRangeJson.cpp) (libSceNKWebKit) - SDK cutoff, return ABI and invalid inputs unverified on console. Follows [MediaTime.cpp](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/MediaTime.cpp#L555-L585). Invalid rational times use `"value":"NaN"` below SDK 3 ([608](https://github.com/WebKit/WebKit/blob/5a12c04a0d361b7501778a0f172752d340be2795/Source/WTF/wtf/MediaTime.cpp#L601-L628)) and `"invalid":true` from [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/MediaTime.cpp#L579-L602) onward, including SDK zero. Double-backed values stay numeric even when serialized as null. Null or unreadable receivers throw std::invalid_argument.

## remove | `_ZNK3WTF9MediaTime12toJSONObjectEv` | `E75NKjfPoEg` |
