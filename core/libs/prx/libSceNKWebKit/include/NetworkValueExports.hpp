#pragma once

#include "prx/libSceNKWebKit/src/NetworkValueAbi.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>

extern "C" {

void APS5_VABI _ZN7WebCore20ResourceResponseBaseC1Ev(void* self);
void APS5_VABI _ZN7WebCore20ResourceResponseBaseC2Ev(void* self);
void APS5_VABI _ZN7WebCore20ResourceResponseBaseC1ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* mimeType, long long expectedLength, const NKWebKit::WtfAbi::String* textEncodingName);
void APS5_VABI _ZN7WebCore20ResourceResponseBaseC2ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* mimeType, long long expectedLength, const NKWebKit::WtfAbi::String* textEncodingName);
void* APS5_VABI _ZN7WebCore20ResourceResponseBase25syntheticRedirectResponseERKN3WTF3URLES4_(void* result, const NKWebKit::WtfAbi::URL* from, const NKWebKit::WtfAbi::URL* to);
void APS5_VABI _ZN7WebCore20ResourceResponseBase6setURLERKN3WTF3URLE(void* self, const NKWebKit::WtfAbi::URL* url);
void APS5_VABI _ZN7WebCore20ResourceResponseBase24setExpectedContentLengthEx(void* self, long long expectedContentLength);
void APS5_VABI _ZN7WebCore20ResourceResponseBase17setHTTPStatusCodeEi(void* self, int statusCode);
void APS5_VABI _ZN7WebCore20ResourceResponseBase7setTypeENS0_4TypeE(void* self, std::uint8_t type);
int APS5_VABI _ZNK7WebCore20ResourceResponseBase14httpStatusCodeEv(const void* self);
bool APS5_VABI _ZNK7WebCore20ResourceResponseBase12isSuccessfulEv(const void* self);
bool APS5_VABI _ZNK7WebCore20ResourceResponseBase13isRedirectionEv(const void* self);
std::uint8_t APS5_VABI _ZNK7WebCore20ResourceResponseBase6sourceEv(const void* self);

void APS5_VABI _ZN7WebCore20ResourceResponseBase11setMimeTypeERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* mimeType);
void APS5_VABI _ZN7WebCore20ResourceResponseBase19setTextEncodingNameERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* encodingName);
void APS5_VABI _ZN7WebCore20ResourceResponseBase17setHTTPStatusTextERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* statusText);
void APS5_VABI _ZN7WebCore20ResourceResponseBase14setHTTPVersionERKN3WTF6StringE(void* self, const NKWebKit::WtfAbi::String* versionText);
void APS5_VABI _ZNK7WebCore20ResourceResponseBase22includeCertificateInfoEv(const void* self);
void APS5_VABI _ZN7WebCore16ResourceResponseC1Ev(void* self);
void APS5_VABI _ZN7WebCore16ResourceResponseC2Ev(void* self);
void APS5_VABI _ZN7WebCore16ResourceResponseC1ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* mimeType, long long expectedLength, const NKWebKit::WtfAbi::String* textEncodingName);
void APS5_VABI _ZN7WebCore16ResourceResponseC2ERKN3WTF3URLERKNS1_6StringExS7_(void* self, const NKWebKit::WtfAbi::URL* url, const NKWebKit::WtfAbi::String* mimeType, long long expectedLength, const NKWebKit::WtfAbi::String* textEncodingName);
void APS5_VABI _ZN7WebCore16ResourceResponseC1ERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore16ResourceResponseC2ERKS0_(void* self, const void* other);
void* APS5_VABI _ZN7WebCore16ResourceResponseaSERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore16ResourceResponseD1Ev(void* self);
void APS5_VABI _ZN7WebCore16ResourceResponseD2Ev(void* self);
void* APS5_VABI _ZNK7WebCore16ResourceResponse13cfURLResponseEv(const void* self);
NKWebKit::WtfAbi::String APS5_VABI _ZNK7WebCore16ResourceResponse25platformSuggestedFilenameEv(const void* self);

void* APS5_VABI _ZNK7WebCore17ResourceErrorBase12isolatedCopyEv(void* result, const void* self);
void APS5_VABI _ZN7WebCore17ResourceErrorBase7setTypeENS0_4TypeE(NKWebKit::NetworkAbi::ResourceError* self, NKWebKit::WebCoreAbi::ResourceErrorType type);
void* APS5_VABI _ZN7WebCore23SynchronousLoaderClient24platformBadResponseErrorEv(void* result);

void* APS5_VABI _ZNK7WebCore15CertificateInfo12isolatedCopyEv(void* result, const void* self);

void APS5_VABI _ZN7WebCore27AuthenticationChallengeBaseC1Ev(void* self);
void APS5_VABI _ZN7WebCore27AuthenticationChallengeBaseC2Ev(void* self);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeC1Ev(void* self);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeC2Ev(void* self);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeC1ERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeC2ERKS0_(void* self, const void* other);
void* APS5_VABI _ZN7WebCore23AuthenticationChallengeaSERKS0_(void* self, const void* other);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeD1Ev(void* self);
void APS5_VABI _ZN7WebCore23AuthenticationChallengeD2Ev(void* self);

}
