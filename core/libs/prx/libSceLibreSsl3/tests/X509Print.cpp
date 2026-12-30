#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <string>

namespace {

const unsigned char RsaCertificate[] = {
    0x30, 0x82, 0x01, 0xfe, 0x30, 0x82, 0x01, 0x67, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x01,
    0x30, 0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x30,
    0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x01, 0x61, 0x30, 0x1e, 0x17,
    0x0d, 0x32, 0x36, 0x31, 0x32, 0x32, 0x34, 0x32, 0x31, 0x33, 0x31, 0x35, 0x35, 0x5a, 0x17, 0x0d,
    0x33, 0x36, 0x31, 0x32, 0x32, 0x31, 0x32, 0x31, 0x33, 0x31, 0x35, 0x35, 0x5a, 0x30, 0x0c, 0x31,
    0x0a, 0x30, 0x08, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x01, 0x61, 0x30, 0x81, 0x9f, 0x30, 0x0d,
    0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x81, 0x8d,
    0x00, 0x30, 0x81, 0x89, 0x02, 0x81, 0x81, 0x00, 0xd4, 0xa5, 0xe6, 0x75, 0x3b, 0x2c, 0x7b, 0x67,
    0x9a, 0xc8, 0x56, 0x9a, 0x8f, 0x3d, 0xfa, 0x9f, 0x40, 0xb0, 0xea, 0x6a, 0xe9, 0xeb, 0x56, 0x7b,
    0x32, 0x76, 0xb2, 0xf7, 0x95, 0x56, 0xd0, 0xb0, 0xa1, 0x33, 0xd2, 0xe4, 0x46, 0x59, 0x39, 0x34,
    0x7a, 0x02, 0x1c, 0x5e, 0xe9, 0xcf, 0xd6, 0x69, 0x35, 0xde, 0xf6, 0xb7, 0xb2, 0xa1, 0xbd, 0x20,
    0x27, 0xb2, 0x95, 0x3f, 0x9a, 0xfb, 0x04, 0xe7, 0x64, 0xbd, 0x23, 0x96, 0x03, 0x5d, 0x82, 0x18,
    0x8e, 0x95, 0x6b, 0x10, 0x07, 0xc7, 0x61, 0xf5, 0x5c, 0xa5, 0xfe, 0x03, 0x77, 0x2a, 0xfb, 0x0b,
    0x1f, 0x00, 0x88, 0xab, 0x37, 0x5c, 0x13, 0xd0, 0x24, 0x74, 0x20, 0x3d, 0xd7, 0x21, 0xdb, 0xe8,
    0xff, 0x3b, 0xde, 0x57, 0xc4, 0x17, 0xbb, 0x08, 0x42, 0xe6, 0xa3, 0x38, 0xbe, 0x64, 0x98, 0x66,
    0xe7, 0xb9, 0x29, 0xe3, 0x05, 0xe6, 0xa7, 0xf1, 0x02, 0x03, 0x01, 0x00, 0x01, 0xa3, 0x70, 0x30,
    0x6e, 0x30, 0x0f, 0x06, 0x03, 0x55, 0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01,
    0x01, 0xff, 0x30, 0x0e, 0x06, 0x03, 0x55, 0x1d, 0x0f, 0x01, 0x01, 0xff, 0x04, 0x04, 0x03, 0x02,
    0x01, 0x06, 0x30, 0x13, 0x06, 0x03, 0x55, 0x1d, 0x25, 0x04, 0x0c, 0x30, 0x0a, 0x06, 0x08, 0x2b,
    0x06, 0x01, 0x05, 0x05, 0x07, 0x03, 0x01, 0x30, 0x17, 0x06, 0x03, 0x55, 0x1d, 0x11, 0x04, 0x10,
    0x30, 0x0e, 0x82, 0x06, 0x61, 0x2e, 0x74, 0x65, 0x73, 0x74, 0x87, 0x04, 0x0a, 0x00, 0x00, 0x01,
    0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0xa3, 0xb6, 0x22, 0x87, 0xf7,
    0x65, 0x31, 0x32, 0xea, 0x1c, 0x4b, 0x62, 0xdf, 0xf7, 0x20, 0x08, 0xe6, 0xf1, 0xe0, 0x4c, 0x30,
    0x0d, 0x06, 0x09, 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x03, 0x81,
    0x81, 0x00, 0x51, 0x79, 0x16, 0xc5, 0x75, 0x04, 0xc7, 0xf3, 0x8b, 0x98, 0x42, 0x11, 0x92, 0x51,
    0x5a, 0x55, 0x32, 0x1a, 0x19, 0x2e, 0xfe, 0xe6, 0x1e, 0x7c, 0x70, 0xb0, 0x39, 0x4c, 0x86, 0x61,
    0x8f, 0xf0, 0xc1, 0x04, 0x7a, 0xce, 0x5c, 0x10, 0x9d, 0xdb, 0x91, 0x2c, 0x7d, 0x28, 0x94, 0xe3,
    0x5b, 0x63, 0x00, 0x1b, 0xab, 0x14, 0xff, 0x66, 0xd1, 0xaf, 0xe6, 0xa6, 0xf7, 0xa1, 0xa0, 0x52,
    0x4b, 0x2a, 0xcd, 0x9a, 0x73, 0x5f, 0xab, 0xdb, 0x99, 0x1d, 0x7d, 0x32, 0xcd, 0xc6, 0xc5, 0x53,
    0x8f, 0x52, 0x10, 0x57, 0x4b, 0xd4, 0x31, 0xb0, 0x3d, 0xde, 0xd4, 0x44, 0xe2, 0x0d, 0x7b, 0x9d,
    0x31, 0x7c, 0x7e, 0x6a, 0x68, 0x13, 0x42, 0x4f, 0xb5, 0x3a, 0x7d, 0x3c, 0xd0, 0x89, 0xa3, 0xfa,
    0xda, 0x66, 0x0d, 0x97, 0x76, 0x9c, 0xc1, 0xb0, 0xd4, 0x09, 0xcd, 0x89, 0x2e, 0x9c, 0x8b, 0x9f,
    0xc4, 0x2b,
};

const char RsaText[] =
    "Certificate:\n"
    "    Data:\n"
    "        Version: 3 (0x2)\n"
    "        Serial Number: 1 (0x1)\n"
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "        Issuer: CN=a\n"
    "        Validity\n"
    "            Not Before: Dec 24 21:31:55 2026 GMT\n"
    "            Not After : Dec 21 21:31:55 2036 GMT\n"
    "        Subject: CN=a\n"
    "        Subject Public Key Info:\n"
    "            Public Key Algorithm: rsaEncryption\n"
    "                RSA Public-Key: (1024 bit)\n"
    "                Modulus:\n"
    "                    00:d4:a5:e6:75:3b:2c:7b:67:9a:c8:56:9a:8f:3d:\n"
    "                    fa:9f:40:b0:ea:6a:e9:eb:56:7b:32:76:b2:f7:95:\n"
    "                    56:d0:b0:a1:33:d2:e4:46:59:39:34:7a:02:1c:5e:\n"
    "                    e9:cf:d6:69:35:de:f6:b7:b2:a1:bd:20:27:b2:95:\n"
    "                    3f:9a:fb:04:e7:64:bd:23:96:03:5d:82:18:8e:95:\n"
    "                    6b:10:07:c7:61:f5:5c:a5:fe:03:77:2a:fb:0b:1f:\n"
    "                    00:88:ab:37:5c:13:d0:24:74:20:3d:d7:21:db:e8:\n"
    "                    ff:3b:de:57:c4:17:bb:08:42:e6:a3:38:be:64:98:\n"
    "                    66:e7:b9:29:e3:05:e6:a7:f1\n"
    "                Exponent: 65537 (0x10001)\n"
    "        X509v3 extensions:\n"
    "            X509v3 Basic Constraints: critical\n"
    "                CA:TRUE\n"
    "            X509v3 Key Usage: critical\n"
    "                Certificate Sign, CRL Sign\n"
    "            X509v3 Extended Key Usage:\n"
    "                TLS Web Server Authentication\n"
    "            X509v3 Subject Alternative Name:\n"
    "                DNS:a.test, IP Address:10.0.0.1\n"
    "            X509v3 Subject Key Identifier:\n"
    "                A3:B6:22:87:F7:65:31:32:EA:1C:4B:62:DF:F7:20:08:E6:F1:E0:4C\n"
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "         51:79:16:c5:75:04:c7:f3:8b:98:42:11:92:51:5a:55:32:1a:\n"
    "         19:2e:fe:e6:1e:7c:70:b0:39:4c:86:61:8f:f0:c1:04:7a:ce:\n"
    "         5c:10:9d:db:91:2c:7d:28:94:e3:5b:63:00:1b:ab:14:ff:66:\n"
    "         d1:af:e6:a6:f7:a1:a0:52:4b:2a:cd:9a:73:5f:ab:db:99:1d:\n"
    "         7d:32:cd:c6:c5:53:8f:52:10:57:4b:d4:31:b0:3d:de:d4:44:\n"
    "         e2:0d:7b:9d:31:7c:7e:6a:68:13:42:4f:b5:3a:7d:3c:d0:89:\n"
    "         a3:fa:da:66:0d:97:76:9c:c1:b0:d4:09:cd:89:2e:9c:8b:9f:\n"
    "         c4:2b\n";

const unsigned char EcCertificate[] = {
    0x30, 0x82, 0x01, 0x42, 0x30, 0x81, 0xe9, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x02, 0x30,
    0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30, 0x0c, 0x31, 0x0a, 0x30,
    0x08, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x01, 0x62, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x36, 0x31,
    0x32, 0x32, 0x34, 0x32, 0x31, 0x33, 0x31, 0x35, 0x35, 0x5a, 0x17, 0x0d, 0x33, 0x36, 0x31, 0x32,
    0x32, 0x31, 0x32, 0x31, 0x33, 0x31, 0x35, 0x35, 0x5a, 0x30, 0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06,
    0x03, 0x55, 0x04, 0x03, 0x0c, 0x01, 0x62, 0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48,
    0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03, 0x42,
    0x00, 0x04, 0x6e, 0xb2, 0x42, 0x07, 0x2d, 0x01, 0x58, 0x6a, 0x26, 0x7e, 0x1c, 0x42, 0xda, 0xeb,
    0x6f, 0xe3, 0xff, 0xa7, 0x80, 0xc8, 0x5d, 0xe8, 0xc1, 0x65, 0xac, 0x1b, 0x11, 0x27, 0x2f, 0xb9,
    0xfa, 0x0a, 0x53, 0xae, 0x60, 0xec, 0x17, 0x0d, 0xe7, 0x5f, 0x6f, 0xe6, 0xbd, 0xf4, 0xd6, 0x27,
    0xf6, 0x6a, 0x66, 0xb1, 0x2a, 0x9c, 0x2c, 0xb4, 0xa9, 0x92, 0x9b, 0xf5, 0x85, 0x05, 0x5b, 0xa1,
    0xa8, 0x49, 0xa3, 0x3c, 0x30, 0x3a, 0x30, 0x09, 0x06, 0x03, 0x55, 0x1d, 0x13, 0x04, 0x02, 0x30,
    0x00, 0x30, 0x0e, 0x06, 0x03, 0x55, 0x1d, 0x0f, 0x01, 0x01, 0xff, 0x04, 0x04, 0x03, 0x02, 0x07,
    0x80, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0xea, 0x3f, 0x5a, 0xbb,
    0xf8, 0x2a, 0x4d, 0x61, 0x11, 0xab, 0x23, 0x9c, 0xd2, 0x27, 0x51, 0xb4, 0x2a, 0x20, 0x22, 0xa8,
    0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x48, 0x00, 0x30,
    0x45, 0x02, 0x21, 0x00, 0xcc, 0x47, 0x26, 0xb0, 0x7c, 0x9b, 0x4d, 0x70, 0xbb, 0x37, 0x33, 0x90,
    0x31, 0x33, 0x40, 0x83, 0x2d, 0x83, 0xbc, 0x09, 0x4a, 0x25, 0x82, 0xc5, 0x49, 0xd8, 0x4a, 0x62,
    0x42, 0x26, 0x1e, 0xa9, 0x02, 0x20, 0x66, 0xc1, 0xc9, 0xcc, 0xd6, 0x53, 0xb7, 0xfe, 0x6a, 0xb8,
    0x0c, 0x06, 0xd7, 0xb9, 0x1b, 0x27, 0xf8, 0x52, 0xde, 0x71, 0x60, 0xcb, 0xa5, 0x4c, 0xed, 0x6f,
    0xac, 0x12, 0xc1, 0x55, 0x0f, 0x0c,
};

const char EcText[] =
    "Certificate:\n"
    "    Data:\n"
    "        Version: 3 (0x2)\n"
    "        Serial Number: 2 (0x2)\n"
    "    Signature Algorithm: ecdsa-with-SHA256\n"
    "        Issuer: CN=b\n"
    "        Validity\n"
    "            Not Before: Dec 24 21:31:55 2026 GMT\n"
    "            Not After : Dec 21 21:31:55 2036 GMT\n"
    "        Subject: CN=b\n"
    "        Subject Public Key Info:\n"
    "            Public Key Algorithm: id-ecPublicKey\n"
    "                Public-Key: (256 bit)\n"
    "                pub: \n"
    "                    04:6e:b2:42:07:2d:01:58:6a:26:7e:1c:42:da:eb:\n"
    "                    6f:e3:ff:a7:80:c8:5d:e8:c1:65:ac:1b:11:27:2f:\n"
    "                    b9:fa:0a:53:ae:60:ec:17:0d:e7:5f:6f:e6:bd:f4:\n"
    "                    d6:27:f6:6a:66:b1:2a:9c:2c:b4:a9:92:9b:f5:85:\n"
    "                    05:5b:a1:a8:49\n"
    "                ASN1 OID: prime256v1\n"
    "                NIST CURVE: P-256\n"
    "        X509v3 extensions:\n"
    "            X509v3 Basic Constraints:\n"
    "                CA:FALSE\n"
    "            X509v3 Key Usage: critical\n"
    "                Digital Signature\n"
    "            X509v3 Subject Key Identifier:\n"
    "                EA:3F:5A:BB:F8:2A:4D:61:11:AB:23:9C:D2:27:51:B4:2A:20:22:A8\n"
    "    Signature Algorithm: ecdsa-with-SHA256\n"
    "         30:45:02:21:00:cc:47:26:b0:7c:9b:4d:70:bb:37:33:90:31:\n"
    "         33:40:83:2d:83:bc:09:4a:25:82:c5:49:d8:4a:62:42:26:1e:\n"
    "         a9:02:20:66:c1:c9:cc:d6:53:b7:fe:6a:b8:0c:06:d7:b9:1b:\n"
    "         27:f8:52:de:71:60:cb:a5:4c:ed:6f:ac:12:c1:55:0f:0c\n";

void Require(bool condition, const char* what = nullptr, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_print check failed at line %u: %s\n", location.line(), what ? what : "");
    std::abort();
}

int liveBlocks = 0;

void* APS5_VABI Allocate(std::size_t bytes) {
    ++liveBlocks;
    return std::malloc(bytes ? bytes : 1);
}

void APS5_VABI Release(void* block) {
    if (block) --liveBlocks;
    std::free(block);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) {
    ++liveBlocks;
    return std::calloc(count ? count : 1, bytes ? bytes : 1);
}

void* APS5_VABI Reallocate(void* block, std::size_t bytes) {
    if (!block) return Allocate(bytes);
    return std::realloc(block, bytes ? bytes : 1);
}
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10] {
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

std::string printed;
int writesBeforeFailure = -1;
const char* shortWriteMatch = nullptr;

int APS5_VABI Write(LibreSsl::Bio*, const char* data, int size) {
    if (writesBeforeFailure == 0) return -1;
    if (writesBeforeFailure > 0) --writesBeforeFailure;
    if (shortWriteMatch && size > 1 &&
        size == static_cast<int>(std::strlen(shortWriteMatch)) &&
        std::memcmp(data, shortWriteMatch, static_cast<std::size_t>(size)) == 0) {
        printed.append(data, 1);
        return 1;
    }
    printed.append(data, static_cast<std::size_t>(size));
    return size;
}

int APS5_VABI Puts(LibreSsl::Bio* bio, const char* text) {
    return Write(bio, text, static_cast<int>(std::strlen(text)));
}

struct Output {
    LibreSsl::BioMethod method {};
    LibreSsl::Bio bio {};

    Output() {
        method.write = &Write;
        method.puts = &Puts;
        bio.method = &method;
        bio.initialized = 1;
    }
};

const unsigned char OidCommonName[] = {0x55, 0x04, 0x03};
const unsigned char OidCountry[] = {0x55, 0x04, 0x06};
const unsigned char OidJurisdictionCountry[] = {0x2b, 0x06, 0x01, 0x04, 0x01, 0x82, 0x37, 0x3c, 0x02, 0x01, 0x03};
const unsigned char OidSha256WithRsa[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
const unsigned char OidRsaEncryption[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
const unsigned char TinyRsaKey[] = {0x30, 0x08, 0x02, 0x01, 0x0b, 0x02, 0x03, 0x01, 0x00, 0x01};
const unsigned char CommonNameText[] = "AnyPS5 test";
const unsigned char CountryText[] = "JP";
const unsigned char NotBeforeText[] = "261117200104Z";
const unsigned char NotAfterText[] = "361114200104Z";
const unsigned char SignatureText[] = {
    0x30, 0x45, 0x02, 0x21, 0x00, 0x83, 0x08, 0xa4, 0xa1, 0x7a, 0x2e, 0x64, 0xc3, 0x69, 0x09, 0x5e, 0xfa, 0xfd, 0x74, 0x6f,
};

struct Certificate {
    unsigned char versionBytes[16] {};
    unsigned char serialBytes[16] {};
    unsigned char signatureBytes[24] {};
    unsigned char notBeforeBytes[16] {};
    unsigned char notAfterBytes[16] {};
    unsigned char algorithmBytes[16] {};
    LibreSsl3Asn1String version {};
    LibreSsl3Asn1String serial {};
    LibreSsl3Asn1String signature {};
    LibreSsl3Asn1String notBefore {};
    LibreSsl3Asn1String notAfter {};
    LibreSslAsn1Object commonName {};
    LibreSslAsn1Object country {};
    LibreSslAsn1Object algorithmObject {};
    LibreSsl3X509Algor algorithm {};
    LibreSsl3Certificate certificate {};
    LibreSsl3CertificateInfo info {};
    LibreSsl3X509Validity validity {};
    LibreSslAsn1Object keyObject {};
    LibreSsl3X509Algor keyAlgorithm {};
    LibreSsl3Asn1String keyBits {};
    LibreSsl3X509Pubkey key {};
    LibreSslX509Name issuer {};
    LibreSslX509Name subject {};
    LibreSslStack issuerStack {};
    LibreSslStack subjectStack {};
    LibreSslX509NameEntry issuerEntries[1] {};
    LibreSslX509NameEntry subjectEntries[2] {};
    void* issuerPointers[1] {};
    void* subjectPointers[2] {};
    LibreSsl3Asn1String issuerCommonName {};
    LibreSsl3Asn1String subjectCommonName {};
    LibreSsl3Asn1String subjectCountry {};

    void Wire();
};

void Certificate::Wire() {
    version.data = versionBytes;
    serial.data = serialBytes;
    signature.data = signatureBytes;
    notBefore.data = notBeforeBytes;
    notAfter.data = notAfterBytes;
    algorithmObject.data = algorithmBytes;
    issuerCommonName = LibreSsl3Asn1String {11, 12, const_cast<unsigned char*>(CommonNameText), 0};
    subjectCommonName = LibreSsl3Asn1String {11, 12, const_cast<unsigned char*>(CommonNameText), 0};
    subjectCountry = LibreSsl3Asn1String {2, 12, const_cast<unsigned char*>(CountryText), 0};
    commonName = LibreSslAsn1Object {nullptr, nullptr, 13, 3, OidCommonName, 0};
    country = LibreSslAsn1Object {nullptr, nullptr, 14, 3, OidCountry, 0};
    issuerEntries[0] = LibreSslX509NameEntry {&commonName, &issuerCommonName, 0, 1};
    subjectEntries[0] = LibreSslX509NameEntry {&country, &subjectCountry, 0, 1};
    subjectEntries[1] = LibreSslX509NameEntry {&commonName, &subjectCommonName, 0, 1};
    issuerStack.num = 1;
    issuerStack.data = reinterpret_cast<char**>(issuerPointers);
    issuerPointers[0] = &issuerEntries[0];
    subjectStack.num = 2;
    subjectStack.data = reinterpret_cast<char**>(subjectPointers);
    subjectPointers[0] = &subjectEntries[0];
    subjectPointers[1] = &subjectEntries[1];
    issuer.entries = &issuerStack;
    subject.entries = &subjectStack;
    validity.notBefore = &notBefore;
    validity.notAfter = &notAfter;
    info.version = &version;
    info.serialNumber = &serial;
    info.signature = &algorithm;
    info.issuer = &issuer;
    info.validity = &validity;
    info.subject = &subject;
    keyObject = LibreSslAsn1Object {nullptr, nullptr, 0, 9, OidRsaEncryption, 0};
    keyAlgorithm = LibreSsl3X509Algor {&keyObject, nullptr};
    keyBits = LibreSsl3Asn1String {10, 3, const_cast<unsigned char*>(TinyRsaKey), 0};
    key = LibreSsl3X509Pubkey {&keyAlgorithm, &keyBits, nullptr};
    info.key = &key;
    info.issuerUid = nullptr;
    info.subjectUid = nullptr;
    info.extensions = nullptr;
    algorithm = LibreSsl3X509Algor {&algorithmObject, nullptr};
    certificate.certInfo = &info;
    certificate.sigAlg = &algorithm;
    const LibreSsl3Asn1String* address = &signature;
    std::memcpy(certificate.rest, &address, sizeof(address));
}

const unsigned char VersionTwo[] = {0x02};
const unsigned char SerialValue[] = {0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef};

Certificate MakeCertificate() {
    Certificate value;
    std::memcpy(value.versionBytes, VersionTwo, 1);
    std::memcpy(value.serialBytes, SerialValue, 8);
    std::memcpy(value.signatureBytes, SignatureText, sizeof(SignatureText));
    std::memcpy(value.notBeforeBytes, NotBeforeText, 13);
    std::memcpy(value.notAfterBytes, NotAfterText, 13);
    std::memcpy(value.algorithmBytes, OidSha256WithRsa, 9);
    value.version = LibreSsl3Asn1String {1, 2, value.versionBytes, 0};
    value.serial = LibreSsl3Asn1String {8, 2, value.serialBytes, 0};
    value.signature = LibreSsl3Asn1String {20, 3, value.signatureBytes, 0};
    value.notBefore = LibreSsl3Asn1String {13, 23, value.notBeforeBytes, 0};
    value.notAfter = LibreSsl3Asn1String {13, 23, value.notAfterBytes, 0};
    value.algorithmObject = LibreSslAsn1Object {nullptr, nullptr, 0, 9, value.algorithmBytes, 0};
    value.Wire();
    return value;
}

const char Header[] = "Certificate:\n    Data:\n";
const char VersionLine[] = "        Version: 3 (0x2)\n";
const char SerialLine[] = "        Serial Number: 81985529216486895 (0x123456789abcdef)\n";
const char Body[] =
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "        Issuer: CN=AnyPS5 test\n"
    "        Validity\n"
    "            Not Before: Nov 17 20:01:04 2026 GMT\n"
    "            Not After : Nov 14 20:01:04 2036 GMT\n"
    "        Subject: C=JP, CN=AnyPS5 test\n";
const char KeyBlock[] =
    "        Subject Public Key Info:\n"
    "            Public Key Algorithm: rsaEncryption\n"
    "                RSA Public-Key: (4 bit)\n"
    "                Modulus: 11 (0xb)\n"
    "                Exponent: 65537 (0x10001)\n";
const char DumpBlock[] =
    "    Signature Algorithm: sha256WithRSAEncryption\n"
    "         30:45:02:21:00:83:08:a4:a1:7a:2e:64:c3:69:09:5e:fa:fd:\n"
    "         74:6f\n";

std::string Expected() {
    return std::string(Header) + VersionLine + SerialLine + Body + KeyBlock + DumpBlock;
}

void CheckPrintedCertificate() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a certificate prints");
    Require(printed == Expected(), "the printed text matches the literal");
    Require(liveBlocks == 0, "the flat name buffer is released");
}

void CheckModuleNameAttribute() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    LibreSslAsn1Object jurisdiction {nullptr, nullptr, 0, 11, OidJurisdictionCountry, 0};
    fixture.subjectEntries[0].object = &jurisdiction;
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a subject with a module object prints");
    std::string expected = Expected();
    const std::string subject = "Subject: C=JP";
    const std::size_t position = expected.find(subject);
    Require(position != std::string::npos, "the literal has the subject line");
    expected.replace(position, subject.size(), "Subject: jurisdictionCountryName=JP");
    Require(printed == expected, "the subject names jurisdictionCountryName from the module table");
    Require(liveBlocks == 0, "the flat name buffer is released");
}

void CheckNegativeControl() {
    Certificate fixture = MakeCertificate();
    fixture.signatureBytes[0] ^= 0x01;
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a perturbed certificate prints");
    std::string perturbed = Expected();
    const std::size_t position = perturbed.find("30:45:02:21");
    Require(position != std::string::npos, "the dump starts with the first signature byte");
    perturbed[position + 1] = '1';
    Require(printed == perturbed, "one printed byte follows one perturbed signature byte");
    Require(printed != Expected(), "a single perturbed byte is detected by the literal comparison");
}

void CheckVersionZeroAndNegativeSerial() {
    Certificate fixture = MakeCertificate();
    fixture.serial.type = 0x102;
    fixture.serial.length = 1;
    fixture.serialBytes[0] = 0x01;
    fixture.Wire();
    fixture.info.version = nullptr;
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a missing version prints");
    const std::string expected = std::string(Header) + "        Version: 1 (0x0)\n" +
        "        Serial Number:\n             (Negative)01\n" + Body + KeyBlock + DumpBlock;
    Require(printed == expected, "a missing version and a negative serial match the literal");
}

void CheckVersionAndSerialForms() {
    struct Case {
        int type;
        int length;
        unsigned char first;
        const char* line;
    };
    const Case cases[] = {
        {2, 1, 3, "        Version: unknown (3)\n"},
        {2, 1, 127, "        Version: unknown (127)\n"},
        {0x102, 1, 1, "        Version: unknown (-1)\n"},
        {2, 9, 1, "        Version: unknown (-1)\n"},
        {4, 1, 2, "        Version: unknown (-1)\n"},
    };
    for (const Case& entry : cases) {
        Certificate fixture = MakeCertificate();
        fixture.version.type = entry.type;
        fixture.version.length = entry.length;
        fixture.versionBytes[0] = entry.first;
        fixture.serial.type = 0x102;
        fixture.serial.length = 1;
        fixture.serialBytes[0] = 0x05;
        fixture.Wire();
        Output output;
        printed.clear();
        constexpr std::uint64_t HeaderVersionSerialOnly = 0x7f8;
        Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, HeaderVersionSerialOnly) == 1,
            "print_ex prints the version and the serial");
        const std::string start = "Certificate:\n    Data:\n" + std::string(entry.line) +
            "        Serial Number:\n             (Negative)05\n";
        Require(printed == start, "X509_print_ex prints the 4.0.0 version and serial forms");
        printed.clear();
        Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "print prints the same forms");
        Require(printed.compare(0, start.size(), start) == 0, "X509_print prints the 4.0.0 version and serial forms");
    }
}

void CheckLongSerial() {
    Certificate fixture = MakeCertificate();
    fixture.serial.length = 12;
    for (int index = 0; index < 12; ++index) fixture.serialBytes[index] = static_cast<unsigned char>(0xf0 + index);
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "a long serial prints");
    const std::string expected = std::string(Header) + VersionLine +
        "        Serial Number:\n            f0:f1:f2:f3:f4:f5:f6:f7:f8:f9:fa:fb\n" + Body + KeyBlock + DumpBlock;
    Require(printed == expected, "a serial number above eight bytes prints as a hexadecimal dump");
}

void CheckEmptySignature() {
    Certificate fixture = MakeCertificate();
    fixture.signature.length = 0;
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 1, "an empty signature prints");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body + KeyBlock +
        "    Signature Algorithm: sha256WithRSAEncryption\n";
    Require(printed == expected, "an empty signature prints only the algorithm line");
}

void CheckNullArguments() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(nullptr, &fixture.certificate) == 0, "a null BIO returns 0");
    Require(printed.empty(), "a null BIO prints nothing");
    Require(X509_print_nid_postfix(&output.bio, nullptr) == 0, "a null certificate returns 0");
    Require(printed.empty(), "a null certificate prints nothing");
    Require(X509_print_nid_postfix(nullptr, nullptr) == 0, "two null arguments return 0");
}

void CheckFailedWrites() {
    Certificate fixture = MakeCertificate();
    fixture.Wire();
    Output output;
    printed.clear();
    writesBeforeFailure = 0;
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 0, "a failed first write returns 0");
    Require(printed.empty(), "a failed first write prints nothing");
    writesBeforeFailure = 4;
    Require(X509_print_nid_postfix(&output.bio, &fixture.certificate) == 0, "a failed later write returns 0");
    Require(!printed.empty() && printed != Expected(), "a failed later write stops before the literal");
    writesBeforeFailure = -1;
}

void CheckPrintExDynamicExtensionHeading() {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const int moduleNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.1", "aps5-mod-ext", "AnyPS5 Module Extension");
    Require(moduleNid >= 1056, "module OBJ_create assigns dynamic NID");
    const int shortOnlyNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.2", "aps5-mod-short", nullptr);
    Require(shortOnlyNid == moduleNid + 1, "short-name-only OBJ_create assigns next dynamic NID");
    const int namelessNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.3", nullptr, nullptr);
    Require(namelessNid == shortOnlyNid + 1, "nameless OBJ_create assigns next dynamic NID");

    int parentNid = 0;
    for (int index = 1; index < moduleNid; ++index) {
        const std::string fillerOid = "1.3.6.1.4.1.99998." + std::to_string(index);
        const int created = OBJ_create_nid_postfix(fillerOid.c_str(), nullptr, nullptr);
        Require(created > 0 && created < moduleNid, "parent OBJ_create advances below module NID");
        if (created + 1 == moduleNid) {
            parentNid = OBJ_create_nid_postfix(
                "1.3.6.1.4.1.99998.999", "aps5-par-ext", "AnyPS5 Parent Extension");
            break;
        }
    }
    Require(parentNid == moduleNid, "module and parent OIDs share numeric dynamic NID");
    const int parentShortNid = OBJ_create_nid_postfix(
        "1.3.6.1.4.1.99998.1000", "aps5-par-short", "AnyPS5 Parent Short");
    Require(parentShortNid == shortOnlyNid, "parent OID shares short-only dynamic NID");
    const int parentNamelessNid = OBJ_create_nid_postfix(
        "1.3.6.1.4.1.99998.1001", "aps5-par-nameless", "AnyPS5 Parent Nameless");
    Require(parentNamelessNid == namelessNid, "parent OID shares nameless dynamic NID");
    {
        const char* const moduleShort = OBJ_nid2sn_nid_disambig1_nid_postfix(moduleNid);
        const char* const parentShort = OBJ_nid2sn_nid_postfix(parentNid);
        Require(moduleShort != nullptr && std::strcmp(moduleShort, "aps5-mod-ext") == 0, "module short name matches");
        Require(parentShort != nullptr && std::strcmp(parentShort, "aps5-par-ext") == 0, "parent short name matches");
    }

    Certificate fixture = MakeCertificate();
    fixture.Wire();
    fixture.issuerStack.numAlloc = 1;
    fixture.subjectStack.numAlloc = 2;

    const auto attachExtension = [&](int nid, const char* value, const char* label) {
        LibreSsl3X509Extension* const extension = X509V3_EXT_conf_nid_nid_postfix(nullptr, nullptr, nid, value);
        Require(extension != nullptr, label);
        Require(X509_add_ext_nid_postfix(&fixture.certificate, extension, -1) == 1, label);
        X509_EXTENSION_free_nid_postfix(extension);
    };
    attachExtension(366, "critical,DER:de:ad:be:ef", "static OCSP Nonce extension builds and attaches");
    attachExtension(moduleNid, "DER:61:62:63", "dynamic module extension builds and attaches");
    attachExtension(shortOnlyNid, "DER:64:65:66", "short-name-only dynamic extension builds and attaches");
    attachExtension(namelessNid, "DER:67:68:69", "nameless dynamic extension builds and attaches");

    constexpr std::uint64_t NoPubkeyFlag = 1ULL << 7;
    Output output;
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints certificate with dynamic module extensions");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            AnyPS5 Module Extension:\n"
        "                abc\n"
        "            aps5-mod-short:\n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3:\n"
        "                ghi\n" +
        DumpBlock;
    Require(printed == expected, "dynamic extension headings print module long name, short name, and numeric OID");
    Require(printed.find("AnyPS5 Parent") == std::string::npos, "parent long names are not printed");
    Require(printed.find("aps5-par-") == std::string::npos, "parent short names are not printed");

    shortWriteMatch = "AnyPS5 Module Extension";
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 0,
        "short write on dynamic extension heading fails");
    shortWriteMatch = nullptr;

    OBJ_cleanup_nid_disambig1_nid_postfix();
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints owned extension copies after module OBJ_cleanup");
    const std::string expectedAfterCleanup = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            1.3.6.1.4.1.99999.1:\n"
        "                abc\n"
        "            1.3.6.1.4.1.99999.2:\n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3:\n"
        "                ghi\n" +
        DumpBlock;
    Require(printed == expectedAfterCleanup, "cleaned dynamic extensions fall back to numeric OIDs");
    Require(printed.find("AnyPS5 Module Extension") == std::string::npos, "cleaned module long name is not printed");
    Require(printed.find("aps5-mod-") == std::string::npos, "cleaned module short names are not printed");
    Require(printed.find("AnyPS5 Parent") == std::string::npos, "parent long names remain excluded after cleanup");
    Require(printed.find("aps5-par-") == std::string::npos, "parent short names remain excluded after cleanup");

    auto* const stack = reinterpret_cast<LibreSslStack*>(const_cast<LibreSsl3Stack*>(fixture.info.extensions));
    for (int index = 0; index < stack->num; ++index)
        X509_EXTENSION_free_nid_postfix(stack->data[index]);
    sk_free_nid_postfix(stack);
    fixture.info.extensions = nullptr;

    OBJ_cleanup_nid_postfix();
    ERR_clear_error_nid_postfix();
    Require(liveBlocks == 0, "dynamic extension test releases all guest allocations");
}

void CheckPrintExDecodedExtensionHeading() {
    OBJ_cleanup_nid_postfix();
    OBJ_cleanup_nid_disambig1_nid_postfix();
    ERR_clear_error_nid_postfix();

    const int moduleNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.1", "aps5-mod-ext", "AnyPS5 Module Extension");
    Require(moduleNid >= 1056, "module OBJ_create assigns dynamic NID for decoded check");
    const int shortOnlyNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.2", "aps5-mod-short", nullptr);
    Require(shortOnlyNid == moduleNid + 1, "short-name-only OBJ_create assigns next dynamic NID");
    const int namelessNid = OBJ_create_nid_disambig1_nid_postfix(
        "1.3.6.1.4.1.99999.3", nullptr, nullptr);
    Require(namelessNid == shortOnlyNid + 1, "nameless OBJ_create assigns next dynamic NID");

    Certificate fixture = MakeCertificate();
    fixture.Wire();
    fixture.issuerStack.numAlloc = 1;
    fixture.subjectStack.numAlloc = 2;

    const auto attachDecodedExtension = [&](const char* oid, const char* value, const char* label) {
        LibreSsl3X509Extension* const extension = X509V3_EXT_conf_nid_nid_postfix(nullptr, nullptr, 366, value);
        Require(extension != nullptr, label);
        Asn1Object_nid_no_patch* const decoded = OBJ_txt2obj_nid_postfix(oid, 1);
        Require(decoded != nullptr && decoded->nid == 0 && !decoded->shortName && !decoded->longName, label);
        extension->object = reinterpret_cast<const LibreSslAsn1Object*>(decoded);
        Require(X509_add_ext_nid_postfix(&fixture.certificate, extension, -1) == 1, label);
        extension->object = nullptr;
        ASN1_OBJECT_free_nid_postfix(decoded);
        X509_EXTENSION_free_nid_postfix(extension);
    };
    attachDecodedExtension("1.3.6.1.5.5.7.48.1.2", "critical,DER:de:ad:be:ef", "decoded static OCSP Nonce attaches");
    attachDecodedExtension("1.3.6.1.4.1.11129.2.4.2", "DER:6a:6b:6c", "decoded static CT Precertificate SCTs attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.1", "DER:61:62:63", "decoded registered long-name OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.2", "DER:64:65:66", "decoded registered short-name OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.3", "DER:67:68:69", "decoded registered nameless OID attaches");
    attachDecodedExtension("1.3.6.1.4.1.99999.5", "DER:6d:6e:6f", "decoded unregistered OID attaches");

    constexpr std::uint64_t NoPubkeyFlag = 1ULL << 7;
    Output output;
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, &fixture.certificate, 0, NoPubkeyFlag) == 1,
        "X509_print_ex prints decoded extensions with nid 0");
    const std::string expected = std::string(Header) + VersionLine + SerialLine + Body +
        "        X509v3 extensions:\n"
        "            OCSP Nonce: critical\n"
        "                DEADBEEF\n"
        "            CT Precertificate SCTs:\n"
        "                jkl\n"
        "            AnyPS5 Module Extension:\n"
        "                abc\n"
        "            aps5-mod-short:\n"
        "                def\n"
        "            1.3.6.1.4.1.99999.3:\n"
        "                ghi\n"
        "            1.3.6.1.4.1.99999.5:\n"
        "                mno\n" +
        DumpBlock;
    Require(printed == expected,
        "decoded extension headings print static, module-local, and dotted OIDs for nid 0");

    OBJ_cleanup_nid_disambig1_nid_postfix();

    auto* const stack = reinterpret_cast<LibreSslStack*>(const_cast<LibreSsl3Stack*>(fixture.info.extensions));
    for (int index = 0; index < stack->num; ++index)
        X509_EXTENSION_free_nid_postfix(stack->data[index]);
    sk_free_nid_postfix(stack);
    fixture.info.extensions = nullptr;

    ERR_clear_error_nid_postfix();
    Require(liveBlocks == 0, "decoded extension test releases all guest allocations");
}

const unsigned char Ed25519Certificate[] = {
    0x30, 0x82, 0x01, 0x02, 0x30, 0x81, 0xb5, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x01, 0x03, 0x30,
    0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x30, 0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06, 0x03, 0x55, 0x04,
    0x03, 0x0c, 0x01, 0x65, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x32, 0x32, 0x34, 0x32, 0x32,
    0x34, 0x32, 0x34, 0x37, 0x5a, 0x17, 0x0d, 0x33, 0x36, 0x31, 0x32, 0x32, 0x31, 0x32, 0x32, 0x34,
    0x32, 0x34, 0x37, 0x5a, 0x30, 0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c,
    0x01, 0x65, 0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x21, 0x00, 0xd6, 0x04,
    0x2f, 0x68, 0x89, 0x85, 0x82, 0x5f, 0x7b, 0x5e, 0xd4, 0x93, 0x4a, 0x63, 0x14, 0xee, 0x0e, 0xe9,
    0x2c, 0xbe, 0x37, 0x20, 0x70, 0xf5, 0xbf, 0xd7, 0xd4, 0xba, 0x72, 0x47, 0x56, 0x1e, 0xa3, 0x3c,
    0x30, 0x3a, 0x30, 0x09, 0x06, 0x03, 0x55, 0x1d, 0x13, 0x04, 0x02, 0x30, 0x00, 0x30, 0x0e, 0x06,
    0x03, 0x55, 0x1d, 0x0f, 0x01, 0x01, 0xff, 0x04, 0x04, 0x03, 0x02, 0x07, 0x80, 0x30, 0x1d, 0x06,
    0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0x31, 0xc9, 0xa3, 0x85, 0x29, 0x19, 0x9a, 0x67,
    0x82, 0xe5, 0xfd, 0xc4, 0x7c, 0x3d, 0x90, 0xa5, 0xba, 0x38, 0xa0, 0x55, 0x30, 0x05, 0x06, 0x03,
    0x2b, 0x65, 0x70, 0x03, 0x41, 0x00, 0xd3, 0x6f, 0xb0, 0x67, 0x9a, 0x04, 0xba, 0xed, 0xd5, 0x92,
    0xed, 0xdf, 0xa8, 0x38, 0x03, 0x58, 0x87, 0x8f, 0x64, 0x15, 0xe7, 0x8f, 0x6c, 0x86, 0xb3, 0x32,
    0x7d, 0x31, 0x9c, 0x20, 0x35, 0x1a, 0x8a, 0xee, 0x7f, 0x3e, 0xc0, 0xeb, 0x54, 0x7c, 0x3c, 0x02,
    0xc3, 0x93, 0xc1, 0x3e, 0x41, 0xdd, 0x41, 0xfc, 0xa1, 0xc0, 0xf3, 0xb5, 0x33, 0x60, 0xa2, 0x7d,
    0x2a, 0xae, 0xa7, 0xfe, 0x07, 0x0e,
};

const char Ed25519Text[] =
    "Certificate:\n"
    "    Data:\n"
    "        Version: 3 (0x2)\n"
    "        Serial Number: 3 (0x3)\n"
    "    Signature Algorithm: Ed25519\n"
    "        Issuer: CN=e\n"
    "        Validity\n"
    "            Not Before: Dec 24 22:42:47 2026 GMT\n"
    "            Not After : Dec 21 22:42:47 2036 GMT\n"
    "        Subject: CN=e\n"
    "        Subject Public Key Info:\n"
    "            Public Key Algorithm: Ed25519\n"
    "                Ed25519 Public-Key:\n"
    "                pub:\n"
    "                    d6:04:2f:68:89:85:82:5f:7b:5e:d4:93:4a:63:14:\n"
    "                    ee:0e:e9:2c:be:37:20:70:f5:bf:d7:d4:ba:72:47:\n"
    "                    56:1e\n"
    "        X509v3 extensions:\n"
    "            X509v3 Basic Constraints:\n"
    "                CA:FALSE\n"
    "            X509v3 Key Usage: critical\n"
    "                Digital Signature\n"
    "            X509v3 Subject Key Identifier:\n"
    "                31:C9:A3:85:29:19:9A:67:82:E5:FD:C4:7C:3D:90:A5:BA:38:A0:55\n"
    "    Signature Algorithm: Ed25519\n"
    "         d3:6f:b0:67:9a:04:ba:ed:d5:92:ed:df:a8:38:03:58:87:8f:\n"
    "         64:15:e7:8f:6c:86:b3:32:7d:31:9c:20:35:1a:8a:ee:7f:3e:\n"
    "         c0:eb:54:7c:3c:02:c3:93:c1:3e:41:dd:41:fc:a1:c0:f3:b5:\n"
    "         33:60:a2:7d:2a:ae:a7:fe:07:0e\n";

const unsigned char X25519Certificate[] = {
    0x30, 0x82, 0x01, 0x1b, 0x30, 0x81, 0xce, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x14, 0x11, 0x85,
    0x00, 0xba, 0x02, 0x8f, 0xce, 0x9f, 0x5a, 0x13, 0x01, 0x2f, 0xc7, 0x72, 0x7d, 0x7b, 0x0b, 0x08,
    0xe2, 0x39, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x30, 0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06,
    0x03, 0x55, 0x04, 0x03, 0x0c, 0x01, 0x78, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x32, 0x32,
    0x34, 0x32, 0x32, 0x34, 0x32, 0x34, 0x38, 0x5a, 0x17, 0x0d, 0x33, 0x36, 0x31, 0x32, 0x32, 0x31,
    0x32, 0x32, 0x34, 0x32, 0x34, 0x38, 0x5a, 0x30, 0x0c, 0x31, 0x0a, 0x30, 0x08, 0x06, 0x03, 0x55,
    0x04, 0x03, 0x0c, 0x01, 0x78, 0x30, 0x2a, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x6e, 0x03, 0x21,
    0x00, 0xfa, 0xa6, 0x9a, 0xa0, 0xfd, 0x8e, 0xd6, 0x36, 0xd6, 0x88, 0x55, 0xa0, 0x66, 0xeb, 0x17,
    0x83, 0x15, 0xc1, 0xab, 0x5c, 0xce, 0xd3, 0x14, 0x11, 0x71, 0x96, 0x1f, 0xcd, 0x80, 0xfa, 0x42,
    0x62, 0xa3, 0x42, 0x30, 0x40, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14,
    0xea, 0xff, 0x5f, 0x75, 0x87, 0x6b, 0x15, 0x58, 0xd8, 0x03, 0xf4, 0x41, 0xa5, 0x24, 0x4a, 0x75,
    0x88, 0xcb, 0x05, 0x7a, 0x30, 0x1f, 0x06, 0x03, 0x55, 0x1d, 0x23, 0x04, 0x18, 0x30, 0x16, 0x80,
    0x14, 0x31, 0xc9, 0xa3, 0x85, 0x29, 0x19, 0x9a, 0x67, 0x82, 0xe5, 0xfd, 0xc4, 0x7c, 0x3d, 0x90,
    0xa5, 0xba, 0x38, 0xa0, 0x55, 0x30, 0x05, 0x06, 0x03, 0x2b, 0x65, 0x70, 0x03, 0x41, 0x00, 0x03,
    0x0b, 0xbb, 0xa5, 0xf4, 0xaf, 0xcd, 0x28, 0xef, 0xde, 0x3c, 0x9c, 0x71, 0x81, 0xb4, 0xcd, 0xa2,
    0x03, 0x98, 0x8e, 0x1a, 0x17, 0x72, 0x5b, 0xe8, 0x99, 0xae, 0xfa, 0x7d, 0xed, 0x53, 0x09, 0x98,
    0x06, 0x39, 0x1a, 0x56, 0xa4, 0xdb, 0x54, 0xc0, 0xd1, 0xb0, 0x51, 0x6f, 0x12, 0xea, 0x6e, 0x0d,
    0x7f, 0xa2, 0xe7, 0x78, 0x03, 0xde, 0xfa, 0x1d, 0x42, 0x88, 0x6a, 0x4b, 0x48, 0x4e, 0x05,
};

const char X25519Text[] =
    "Certificate:\n"
    "    Data:\n"
    "        Version: 3 (0x2)\n"
    "        Serial Number:\n"
    "            11:85:00:ba:02:8f:ce:9f:5a:13:01:2f:c7:72:7d:7b:0b:08:e2:39\n"
    "    Signature Algorithm: Ed25519\n"
    "        Issuer: CN=x\n"
    "        Validity\n"
    "            Not Before: Dec 24 22:42:48 2026 GMT\n"
    "            Not After : Dec 21 22:42:48 2036 GMT\n"
    "        Subject: CN=x\n"
    "        Subject Public Key Info:\n"
    "            Public Key Algorithm: X25519\n"
    "                X25519 Public-Key:\n"
    "                pub:\n"
    "                    fa:a6:9a:a0:fd:8e:d6:36:d6:88:55:a0:66:eb:17:\n"
    "                    83:15:c1:ab:5c:ce:d3:14:11:71:96:1f:cd:80:fa:\n"
    "                    42:62\n"
    "        X509v3 extensions:\n"
    "            X509v3 Subject Key Identifier:\n"
    "                EA:FF:5F:75:87:6B:15:58:D8:03:F4:41:A5:24:4A:75:88:CB:05:7A\n"
    "            X509v3 Authority Key Identifier:\n"
    "                keyid:31:C9:A3:85:29:19:9A:67:82:E5:FD:C4:7C:3D:90:A5:BA:38:A0:55\n"
    "\n"
    "    Signature Algorithm: Ed25519\n"
    "         03:0b:bb:a5:f4:af:cd:28:ef:de:3c:9c:71:81:b4:cd:a2:03:\n"
    "         98:8e:1a:17:72:5b:e8:99:ae:fa:7d:ed:53:09:98:06:39:1a:\n"
    "         56:a4:db:54:c0:d1:b0:51:6f:12:ea:6e:0d:7f:a2:e7:78:03:\n"
    "         de:fa:1d:42:88:6a:4b:48:4e:05\n";

LibreSsl3Certificate* Decode(std::span<const unsigned char> input) {
    LibreSsl3Certificate* certificate = DecodeCertificate_nid_no_patch(input);
    Require(certificate != nullptr, "a DER certificate decodes");
    return certificate;
}

std::string Without(std::string text, const char* from, const char* until) {
    const std::size_t begin = text.find(from);
    const std::size_t end = text.find(until, begin);
    Require(begin != std::string::npos && end != std::string::npos, "the section is in the literal");
    return text.erase(begin, end - begin);
}

void CheckDecodedCertificate(std::span<const unsigned char> der, const char* text, bool canAttachKey = true) {
    const int before = liveBlocks;
    LibreSsl3Certificate* certificate = Decode(der);
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, certificate) == 1, "a decoded certificate prints");
    Require(printed == text, "X509_print matches LibreSSL 4.0.0");

    constexpr std::uint64_t NoPubkeyFlag = 1ULL << 7;
    constexpr std::uint64_t NoExtensionsFlag = 1ULL << 8;
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, certificate, 0, 0) == 1, "print_ex prints");
    Require(printed == text, "X509_print_ex matches LibreSSL 4.0.0");
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, certificate, 0, NoPubkeyFlag) == 1, "NO_PUBKEY");
    Require(printed == Without(text, "        Subject Public Key Info:", "        X509v3 extensions:"), "no key");
    printed.clear();
    Require(X509_print_ex_nid_disambig1_nid_postfix(&output.bio, certificate, 0, NoExtensionsFlag) == 1,
        "NO_EXTENSIONS");
    Require(printed == Without(text, "        X509v3 extensions:", "    Signature Algorithm: "), "no extensions");

    if (canAttachKey) {
        auto* mutableCertificate = reinterpret_cast<LibreSsl3X509*>(certificate);
        auto* key = static_cast<LibreSsl3EvpPkey*>(X509_get_pubkey_nid_disambig1_nid_postfix(certificate));
        Require(key != nullptr, "the certificate has a key");
        Require(X509_set_pubkey_nid_postfix(mutableCertificate, key) == 1, "the key attaches");
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
        printed.clear();
        Require(X509_print_nid_postfix(&output.bio, certificate) == 1, "a certificate with an attached key prints");
        Require(printed == text, "an attached key prints as the decoded one");
    }

    FreeCertificate_nid_no_patch(certificate);
    Require(liveBlocks == before, "the decoded certificate check releases all guest allocations");
}

void CheckShortEd25519Key() {
    const int before = liveBlocks;
    LibreSsl3Certificate* certificate = Decode(Ed25519Certificate);
    certificate->certInfo->key->publicKey->length = 31;
    Output output;
    printed.clear();
    Require(X509_print_nid_postfix(&output.bio, certificate) == 1, "a short Ed25519 key prints");
    Require(printed.find("Ed25519\n            Unable to load Public Key\n        X509v3") != std::string::npos,
        "a short Ed25519 key does not load");
    FreeCertificate_nid_no_patch(certificate);
    Require(liveBlocks == before, "the short key check releases all guest allocations");
}

}

int main() {
    InitializeHeap();
    CheckPrintedCertificate();
    CheckModuleNameAttribute();
    CheckNegativeControl();
    CheckVersionZeroAndNegativeSerial();
    CheckVersionAndSerialForms();
    CheckLongSerial();
    CheckEmptySignature();
    CheckNullArguments();
    CheckFailedWrites();
    CheckDecodedCertificate(RsaCertificate, RsaText);
    CheckDecodedCertificate(EcCertificate, EcText);
    CheckDecodedCertificate(Ed25519Certificate, Ed25519Text, false);
    CheckDecodedCertificate(X25519Certificate, X25519Text, false);
    CheckShortEd25519Key();
    CheckPrintExDynamicExtensionHeading();
    CheckPrintExDecodedExtensionHeading();
    Require(liveBlocks == 0, "every guest allocation is released");
    std::printf("X509_print checks passed\n");
    return 0;
}
