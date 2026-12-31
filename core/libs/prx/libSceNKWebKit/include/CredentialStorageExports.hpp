#pragma once

#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

extern "C" {

void APS5_VABI _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS_15ProtectionSpaceERKNS1_3URLE(void* self, const NKWebKit::WtfAbi::String* partition, const void* credential, const void* protectionSpace, const NKWebKit::WtfAbi::URL* url);
bool APS5_VABI _ZN7WebCore17CredentialStorage3setERKN3WTF6StringERKNS_10CredentialERKNS1_3URLE(void* self, const NKWebKit::WtfAbi::String* partition, const void* credential, const NKWebKit::WtfAbi::URL* url);
void* APS5_VABI _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS_15ProtectionSpaceE(void* result, void* self, const NKWebKit::WtfAbi::String* partition, const void* protectionSpace);
void* APS5_VABI _ZN7WebCore17CredentialStorage3getERKN3WTF6StringERKNS1_3URLE(void* result, void* self, const NKWebKit::WtfAbi::String* partition, const NKWebKit::WtfAbi::URL* url);
void APS5_VABI _ZN7WebCore17CredentialStorage6removeERKN3WTF6StringERKNS_15ProtectionSpaceE(void* self, const NKWebKit::WtfAbi::String* partition, const void* protectionSpace);
void APS5_VABI _ZN7WebCore17CredentialStorage27removeCredentialsWithOriginERKNS_18SecurityOriginDataE(void* self, const void* origin);
void** APS5_VABI _ZNK7WebCore17CredentialStorage22originsWithCredentialsEv(void** result, const void* self);
void* APS5_VABI _ZN7WebCore17CredentialStorage24getFromPersistentStorageERKNS_15ProtectionSpaceE(void* result, const void* protectionSpace);
void APS5_VABI _ZN7WebCore17CredentialStorage16clearCredentialsEv(void* self);
void** APS5_VABI _ZN7WebCore17CredentialStorage29originsWithSessionCredentialsEv(void** result);

}
