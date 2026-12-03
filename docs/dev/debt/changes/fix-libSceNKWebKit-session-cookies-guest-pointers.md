# libSceNKWebKit

## add Unknown function info

- [WebCore::NetworkStorageSession cookie exports guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/SessionCookies.cpp) (libSceNKWebKit) - `getCookies`, `setCookies`, and `deleteCookie` copy and validate guest `URL`, `CookieVector`, `Cookie`, `StringImpl`, character buffers, and port vectors through `GuestArenaPrepareHostRead` / `GuestReadable` / `GuestCopyIn` before querying or mutating the host cookie jar, cloning guest strings into host-owned `WTF::StringImpl` instances and throwing `std::invalid_argument` on unreadable or inconsistent guest state while preserving `errno`; console behavior for invalid pointers is unverified.
