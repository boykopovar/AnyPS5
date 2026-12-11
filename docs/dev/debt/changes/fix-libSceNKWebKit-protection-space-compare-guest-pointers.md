# libSceNKWebKit

## add Unknown function info

- [WebCore::ProtectionSpaceBase::compare guest pointer validation](../../../core/libs/prx/libSceNKWebKit/src/ProtectionSpaceCompare.cpp) (libSceNKWebKit) - console fault behavior for invalid guest pointers is unverified; `compare` copies and validates guest `ProtectionSpace`, `WTF::StringImpl`, character buffers, `CertificateChain`, and `ByteVector` spans through `GuestArenaPrepareHostRead` / `GuestReadable` / `GuestCopyIn` before comparing, throwing `std::invalid_argument` on unreadable or inconsistent guest state while preserving `errno`.
