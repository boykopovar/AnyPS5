#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include "prx/libSceLibreSsl/include/Api.hpp"

LibreSslX509Name* LibreSsl3DecodeX509Name_nid_no_patch(std::span<const unsigned char>& input);
bool LibreSsl3ReencodeX509Name_nid_no_patch(LibreSslX509Name* name);
void LibreSsl3FreeX509Name_nid_no_patch(LibreSslX509Name* name);

struct LibreSsl3X509CertInfo {
    Asn1String* version;
    std::array<std::uint8_t, 88> fields;
    std::int32_t encModified;
    std::int32_t padding;
};

struct LibreSsl3X509 {
    LibreSsl3X509CertInfo* certInfo;
    void* sigAlg;
    void* signature;
    std::int32_t valid;
    std::int32_t references;
};

static_assert(sizeof(LibreSsl3X509CertInfo) == 104);
static_assert(offsetof(LibreSsl3X509CertInfo, encModified) == 96);
static_assert(sizeof(LibreSsl3X509) == 32);
static_assert(offsetof(LibreSsl3X509, references) == 28);

void APS5_VABI FreeCertificate_nid_no_patch(LibreSsl3X509* certificate);
