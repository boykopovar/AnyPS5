# libSceNKWebKit

## add Unknown function info

- [WebCore::ParsedContentType](../../../core/libs/prx/libSceNKWebKit/src/ParsedContentType.cpp) (libSceNKWebKit) - not compared with a console module. Non-Latin-1 whitespace in `Rfc2045` mode is a fixed list, not ICU's `u_charDirection`. The 40-byte object and its `HashMap` table follow [ParsedContentType.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WebCore/platform/network/ParsedContentType.h) and [HashTable.h](https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/HashTable.h#L577-L592). From 9.00 on a taken place leads to the next one by [quadratic probing](https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/HashTable.h#L721), before by a second hash. `create` returns 48 bytes: flag first for a program built below 6.00 (`WTF::Optional`), flag at 40 for a later one (`std::optional`). Outside `Rfc2045` mode a later program also loses tab, line feed and carriage return behind a token, as in [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/ParsedContentType.cpp#L76-L84); before it was only spaces.

## remove `_ZNK7WebCore17ParsedContentType9serializeEv`
