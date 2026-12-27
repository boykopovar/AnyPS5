# libSceNKWebKit

## add Unknown function info

- [WebCore::ParsedContentType](../../../core/libs/prx/libSceNKWebKit/src/ParsedContentType.cpp) (libSceNKWebKit) - not compared with a console module. Non-Latin-1 whitespace in `Rfc2045` mode is a fixed list, not ICU's `u_charDirection`. The 40-byte object and its table follow [ParsedContentType.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/network/ParsedContentType.h) and [HashTable.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/HashTable.h#L577-L592): a second hash below 9.00, [quadratic probing](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/HashTable.h#L721) after. `create` returns 48 bytes, the flag first below 6.00 and at 40 after. Outside `Rfc2045` mode programs from 6.00 on also lose tab, line feed and carriage return behind a token, earlier ones only spaces.

## remove `_ZNK7WebCore17ParsedContentType9serializeEv`
