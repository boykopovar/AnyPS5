# libSceNKWebKit

## add Unknown function info

- [WKGeolocationManagerSetProvider guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/GeolocationManager.cpp) (libSceNKWebKit) - console fault behavior for invalid guest pointers is unverified; `WKGeolocationManagerSetProvider` validates and copies `WKGeolocationProviderBase` through `GuestArenaPrepareHostRead` / `GuestReadable` / `GuestCopyIn` before updating host manager state, throwing `std::invalid_argument` on unreadable guest memory while preserving `errno`, and `WKGeolocationManagerProviderDidFailToDeterminePositionWithErrorMessage` validates `errorMessageRef` before mutating `hasError`.
