# libSceNKWebKit

## add Unknown function info

- [WebCore::NetworkStorageSession cookie exports guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/SessionCookies.cpp) (libSceNKWebKit) - console behavior for invalid guest pointers or malformed URLs is unverified; `getCookies`, `setCookies`, and `deleteCookie` copy and validate guest `URL` (including component offset ordering and bounds against the cloned string), `CookieVector`, `Cookie`, `StringImpl`, character buffers, and port vectors through `GuestCopyIn`, cloning guest strings into host-owned `WTF::StringImpl` instances and throwing `std::invalid_argument` on unreadable or inconsistent guest state while preserving `errno`.
