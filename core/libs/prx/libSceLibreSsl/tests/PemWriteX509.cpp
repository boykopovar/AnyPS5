#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

using LibreSsl::Bio;
using LibreSsl::BioMethod;

struct Asn1Type {
    std::int32_t type;
    std::int32_t padding;
    const void* value;
};

struct X509Algor {
    const LibreSslAsn1Object* algorithm;
    const Asn1Type* parameter;
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;
bool refuseAllocations = false;

void* APS5_VABI Allocate(std::size_t size) { if (refuseAllocations) return nullptr; void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

std::string captured;

int APS5_VABI CaptureWrite(Bio*, const char* source, int size) {
    captured.append(source, static_cast<std::size_t>(size));
    return size;
}

int APS5_VABI InitializeCapture(Bio* bio) {
    bio->initialized = 1;
    return 1;
}

const BioMethod CaptureMethod{0, "capture", CaptureWrite, nullptr, nullptr, nullptr, nullptr, InitializeCapture, nullptr, nullptr};

template<typename TAction>
void RequireThrows(TAction action, const char* message) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, message);
}

template<typename TAction>
void RequireFault(TAction action, const char* message) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        if (std::string(error.what()).find("faults on") != std::string::npos) return;
    }
    Require(false, message);
}

std::string ExpectedPem(const char* base64) {
    return std::string("-----BEGIN CERTIFICATE-----\n") + base64 + "\n-----END CERTIFICATE-----\n";
}

template<typename T>
T* AllocateOne() {
    auto* value = static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
    Require(value != nullptr, "guest allocation");
    return value;
}

unsigned char* AllocateBytes(const unsigned char* source, std::size_t count) {
    auto* bytes = static_cast<unsigned char*>(calloc_nid_postfix(count, 1));
    Require(bytes != nullptr, "guest bytes");
    std::memcpy(bytes, source, count);
    return bytes;
}

constexpr unsigned char RealTbs[] = {
    0x30, 0x82, 0x01, 0x72, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x14, 0x19,
    0xee, 0x95, 0x75, 0xc7, 0xb9, 0xe7, 0x15, 0xbd, 0x36, 0x46, 0x2d, 0xdd,
    0xa7, 0xdc, 0xdd, 0x63, 0x87, 0x81, 0x0c, 0x30, 0x0d, 0x06, 0x09, 0x2a,
    0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b, 0x05, 0x00, 0x30, 0x27,
    0x31, 0x14, 0x30, 0x12, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x0b, 0x41,
    0x6e, 0x79, 0x50, 0x53, 0x35, 0x20, 0x54, 0x65, 0x73, 0x74, 0x31, 0x0f,
    0x30, 0x0d, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x06, 0x41, 0x6e, 0x79,
    0x50, 0x53, 0x35, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x32, 0x31,
    0x34, 0x31, 0x30, 0x31, 0x34, 0x33, 0x32, 0x5a, 0x17, 0x0d, 0x32, 0x36,
    0x31, 0x32, 0x31, 0x35, 0x31, 0x30, 0x31, 0x34, 0x33, 0x32, 0x5a, 0x30,
    0x27, 0x31, 0x14, 0x30, 0x12, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x0b,
    0x41, 0x6e, 0x79, 0x50, 0x53, 0x35, 0x20, 0x54, 0x65, 0x73, 0x74, 0x31,
    0x0f, 0x30, 0x0d, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x06, 0x41, 0x6e,
    0x79, 0x50, 0x53, 0x35, 0x30, 0x81, 0x9f, 0x30, 0x0d, 0x06, 0x09, 0x2a,
    0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01, 0x05, 0x00, 0x03, 0x81,
    0x8d, 0x00, 0x30, 0x81, 0x89, 0x02, 0x81, 0x81, 0x00, 0xad, 0xf4, 0x30,
    0xd6, 0x15, 0x84, 0xd2, 0x99, 0xba, 0xaf, 0x3e, 0x9a, 0x16, 0xe6, 0x70,
    0x7b, 0x48, 0x30, 0xec, 0xbb, 0x09, 0x00, 0x9f, 0xe9, 0xed, 0x53, 0xd8,
    0x58, 0x00, 0x9b, 0x70, 0x55, 0x7d, 0xb3, 0x6d, 0xec, 0x12, 0x24, 0x1a,
    0xa0, 0x7c, 0xa0, 0x0e, 0xcf, 0x6f, 0xaf, 0x6e, 0x81, 0x39, 0x1b, 0xd9,
    0xa1, 0x68, 0xe2, 0x65, 0x45, 0x9e, 0x0d, 0x4f, 0xd6, 0x9c, 0x57, 0x5e,
    0x65, 0x8b, 0x49, 0x03, 0xd9, 0x65, 0xf7, 0xac, 0x28, 0xfe, 0x39, 0x66,
    0x2c, 0x25, 0x17, 0x60, 0x37, 0x5d, 0x56, 0x18, 0x14, 0xb2, 0xa2, 0x2a,
    0x21, 0x7e, 0x98, 0x91, 0xbb, 0x12, 0x39, 0xd0, 0x5b, 0x24, 0xe6, 0x05,
    0xbd, 0x2a, 0xcf, 0xe7, 0xb2, 0x50, 0xbc, 0xdc, 0x03, 0xa1, 0xe1, 0x04,
    0x6c, 0x49, 0x71, 0xd7, 0xba, 0xb2, 0xc7, 0x7b, 0x68, 0x66, 0xb1, 0x5c,
    0x5d, 0x65, 0xc2, 0x8a, 0x93, 0x02, 0x03, 0x01, 0x00, 0x01, 0xa3, 0x32,
    0x30, 0x30, 0x30, 0x1d, 0x06, 0x03, 0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04,
    0x14, 0xec, 0x48, 0x52, 0xfa, 0x9e, 0xf5, 0xa4, 0xba, 0xfb, 0x00, 0x19,
    0x42, 0x54, 0xe8, 0x1d, 0x13, 0xf6, 0xcd, 0x7c, 0xb9, 0x30, 0x0f, 0x06,
    0x03, 0x55, 0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01,
    0x01, 0xff,
};

constexpr unsigned char RealSignature[] = {
    0x80, 0xf9, 0x9b, 0x54, 0x75, 0x70, 0x96, 0xd1, 0x51, 0xb8, 0x5b, 0x04,
    0xe7, 0x0c, 0x8a, 0x1e, 0xde, 0x40, 0x46, 0xd2, 0xdc, 0xa0, 0xbf, 0x3e,
    0x68, 0x17, 0x2b, 0xee, 0xa1, 0xa2, 0xb4, 0xf3, 0xa5, 0xba, 0x3a, 0x81,
    0x1d, 0x63, 0xbe, 0x0d, 0x30, 0x28, 0x6d, 0x98, 0x2a, 0xed, 0x36, 0xb8,
    0xfa, 0x78, 0x41, 0x1a, 0xd4, 0x70, 0x30, 0xa9, 0x26, 0xbc, 0x47, 0x2b,
    0x3a, 0xab, 0x86, 0x70, 0x9a, 0xb9, 0x77, 0xde, 0x8e, 0xdf, 0x27, 0xf7,
    0x4b, 0xd4, 0x80, 0xac, 0xcd, 0x64, 0xc5, 0x99, 0xcf, 0xd4, 0xd8, 0xb7,
    0xea, 0xa3, 0x9a, 0x6f, 0xa2, 0xf8, 0x71, 0x90, 0x8f, 0x75, 0xeb, 0x72,
    0x1b, 0xfd, 0xe7, 0x64, 0xc7, 0xd5, 0x40, 0x12, 0x41, 0xa3, 0x89, 0x04,
    0x4a, 0x10, 0x43, 0xbe, 0x23, 0xff, 0xeb, 0x76, 0xba, 0xa9, 0x3d, 0x5e,
    0x4f, 0x5f, 0xde, 0xd0, 0xf3, 0x12, 0x0b, 0x8b,
};

const char* const RealCertificatePem =
    "-----BEGIN CERTIFICATE-----\n"
    "MIICCTCCAXKgAwIBAgIUGe6Vdce55xW9NkYt3afc3WOHgQwwDQYJKoZIhvcNAQEL\n"
    "BQAwJzEUMBIGA1UEAwwLQW55UFM1IFRlc3QxDzANBgNVBAoMBkFueVBTNTAeFw0y\n"
    "NjEyMTQxMDE0MzJaFw0yNjEyMTUxMDE0MzJaMCcxFDASBgNVBAMMC0FueVBTNSBU\n"
    "ZXN0MQ8wDQYDVQQKDAZBbnlQUzUwgZ8wDQYJKoZIhvcNAQEBBQADgY0AMIGJAoGB\n"
    "AK30MNYVhNKZuq8+mhbmcHtIMOy7CQCf6e1T2FgAm3BVfbNt7BIkGqB8oA7Pb69u\n"
    "gTkb2aFo4mVFng1P1pxXXmWLSQPZZfesKP45ZiwlF2A3XVYYFLKiKiF+mJG7EjnQ\n"
    "WyTmBb0qz+eyULzcA6HhBGxJcde6ssd7aGaxXF1lwoqTAgMBAAGjMjAwMB0GA1Ud\n"
    "DgQWBBTsSFL6nvWkuvsAGUJU6B0T9s18uTAPBgNVHRMBAf8EBTADAQH/MA0GCSqG\n"
    "SIb3DQEBCwUAA4GBAID5m1R1cJbRUbhbBOcMih7eQEbS3KC/PmgXK+6horTzpbo6\n"
    "gR1jvg0wKG2YKu02uPp4QRrUcDCpJrxHKzqrhnCauXfejt8n90vUgKzNZMWZz9TY\n"
    "t+qjmm+i+HGQj3Xrchv952TH1UASQaOJBEoQQ74j/+t2uqk9Xk9f3tDzEguL\n"
    "-----END CERTIFICATE-----\n"
    ;

void Run() {
    const long baseline = allocations;
    auto* certificate = AllocateOne<LibreSslX509>();
    auto* info = AllocateOne<LibreSslX509CertInfo>();
    certificate->certificateInfo = info;

    constexpr unsigned char tbsBytes[] = {0x30, 0x03, 0x02, 0x01, 0x01};
    info->enc.enc = AllocateBytes(tbsBytes, sizeof(tbsBytes));
    info->enc.len = static_cast<std::int64_t>(sizeof(tbsBytes));

    auto* algorithm = AllocateOne<LibreSslAsn1Object>();
    constexpr unsigned char oidBytes[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
    algorithm->data = AllocateBytes(oidBytes, sizeof(oidBytes));
    algorithm->length = static_cast<std::int32_t>(sizeof(oidBytes));

    auto* parameter = AllocateOne<Asn1Type>();
    parameter->type = 5;

    auto* algor = AllocateOne<X509Algor>();
    algor->algorithm = algorithm;
    algor->parameter = parameter;
    certificate->signatureAlgorithm = algor;

    auto* signature = AllocateOne<Asn1String>();
    constexpr unsigned char signatureBytes[] = {0x01, 0x02, 0x03, 0x04};
    signature->data = AllocateBytes(signatureBytes, sizeof(signatureBytes));
    signature->length = static_cast<std::int32_t>(sizeof(signatureBytes));
    certificate->signature = signature;

    Bio* bio = BIO_new_nid_postfix(&CaptureMethod);
    Require(bio != nullptr, "bio");

    captured.clear();
    Require(PEM_write_bio_X509_nid_postfix(bio, certificate) == 1, "the certificate is written");
    Require(captured == ExpectedPem("MBswAwIBATANBgkqhkiG9w0BAQEFAAMFAAECAwQ="),
            "the PEM wraps the whole certificate, not only the TBSCertificate");

    algor->parameter = nullptr;
    captured.clear();
    Require(PEM_write_bio_X509_nid_postfix(bio, certificate) == 1, "an absent parameter is written");
    Require(captured == ExpectedPem("MBkwAwIBATALBgkqhkiG9w0BAQEDBQABAgME"),
            "an absent parameter leaves the algorithm identifier without one");
    algor->parameter = parameter;

    parameter->type = 16;
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); },
                  "an unsupported parameter type throws");
    parameter->type = 5;

    certificate->signature = nullptr;
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); }, "an unsigned certificate throws");
    certificate->signature = signature;

    certificate->signatureAlgorithm = nullptr;
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); },
                  "a certificate without a signature algorithm throws");
    certificate->signatureAlgorithm = algor;

    info->enc.modified = 1;
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); },
                  "a certificate without a cached TBSCertificate throws");
    info->enc.modified = 0;

    constexpr unsigned char wrongBytes[] = {0x31, 0x03, 0x02, 0x01, 0x01};
    std::memcpy(info->enc.enc, wrongBytes, sizeof(wrongBytes));
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); },
                  "cached bytes that are not a TBSCertificate throw");
    std::memcpy(info->enc.enc, tbsBytes, sizeof(tbsBytes));

    errno = 71;
    RequireFault([&] { PEM_write_bio_X509_nid_postfix(bio, reinterpret_cast<LibreSslX509*>(std::uintptr_t{0x10})); },
                 "an unreadable certificate faults");
    Require(errno == 71, "a fault keeps errno");

    certificate->certificateInfo = reinterpret_cast<void*>(std::uintptr_t{0x10});
    RequireFault([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); }, "unreadable certificate info faults");
    certificate->certificateInfo = info;

    unsigned char* const cached = info->enc.enc;
    info->enc.enc = reinterpret_cast<unsigned char*>(std::uintptr_t{0x10});
    RequireFault([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); }, "an unreadable cached TBSCertificate faults");
    info->enc.enc = cached;

    certificate->signatureAlgorithm = reinterpret_cast<void*>(std::uintptr_t{0x10});
    RequireFault([&] { PEM_write_bio_X509_nid_postfix(bio, certificate); }, "an unreadable signature algorithm faults");
    certificate->signatureAlgorithm = algor;

    captured.clear();
    Require(PEM_write_bio_X509_nid_postfix(bio, certificate) == 1, "the restored certificate is written");
    Require(captured == ExpectedPem("MBswAwIBATANBgkqhkiG9w0BAQEFAAMFAAECAwQ="), "the restored certificate matches");

    Bio* readOnly = BIO_new_mem_buf_nid_postfix("x", 1);
    Require(readOnly != nullptr, "read-only BIO");
    ERR_clear_error_nid_postfix();
    Require(PEM_write_bio_X509_nid_postfix(readOnly, certificate) == 0, "a read-only BIO fails");
    Require(ERR_get_error_nid_postfix() == 0x20fff07e, "the BIO error comes first");
    Require(ERR_get_error_nid_postfix() == 0x09fff007, "the PEM buffer error follows");
    Require(ERR_get_error_nid_postfix() == 0, "a failed write queues nothing else");
    BIO_free_nid_postfix(readOnly);

    refuseAllocations = true;
    const int refused = PEM_write_bio_X509_nid_postfix(bio, certificate);
    refuseAllocations = false;
    Require(refused == 0, "a failed allocation fails");
    Require(ERR_get_error_nid_postfix() == 0x09fff041, "a failed allocation queues the PEM allocation error");
    Require(ERR_get_error_nid_postfix() == 0, "a failed allocation queues nothing else");

    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(nullptr, certificate); }, "a null BIO throws");
    RequireThrows([&] { PEM_write_bio_X509_nid_postfix(bio, nullptr); }, "a null certificate throws");

    BIO_free_nid_postfix(bio);
    free_nid_postfix(signature->data);
    free_nid_postfix(signature);
    free_nid_postfix(parameter);
    free_nid_postfix(algor);
    free_nid_postfix(const_cast<unsigned char*>(algorithm->data));
    free_nid_postfix(algorithm);
    free_nid_postfix(info->enc.enc);
    free_nid_postfix(info);
    free_nid_postfix(certificate);
    Require(allocations == baseline, "the PEM text and certificate storage are released");
}

void CheckRealCertificate() {
    const long baseline = allocations;
    auto* certificate = AllocateOne<LibreSslX509>();
    auto* info = AllocateOne<LibreSslX509CertInfo>();
    certificate->certificateInfo = info;
    info->enc.enc = AllocateBytes(RealTbs, sizeof(RealTbs));
    info->enc.len = static_cast<std::int64_t>(sizeof(RealTbs));

    auto* algorithm = AllocateOne<LibreSslAsn1Object>();
    constexpr unsigned char realOid[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x0b};
    algorithm->data = AllocateBytes(realOid, sizeof(realOid));
    algorithm->length = static_cast<std::int32_t>(sizeof(realOid));

    auto* parameter = AllocateOne<Asn1Type>();
    parameter->type = 5;

    auto* algor = AllocateOne<X509Algor>();
    algor->algorithm = algorithm;
    algor->parameter = parameter;
    certificate->signatureAlgorithm = algor;

    auto* signature = AllocateOne<Asn1String>();
    signature->data = AllocateBytes(RealSignature, sizeof(RealSignature));
    signature->length = static_cast<std::int32_t>(sizeof(RealSignature));
    certificate->signature = signature;

    Bio* bio = BIO_new_nid_postfix(&CaptureMethod);
    Require(bio != nullptr, "real certificate bio");
    captured.clear();
    Require(PEM_write_bio_X509_nid_postfix(bio, certificate) == 1, "the real certificate is written");
    Require(captured == RealCertificatePem, "the PEM matches the encoding of the certificate itself");
    BIO_free_nid_postfix(bio);
    free_nid_postfix(signature->data);
    free_nid_postfix(signature);
    free_nid_postfix(parameter);
    free_nid_postfix(algor);
    free_nid_postfix(const_cast<unsigned char*>(algorithm->data));
    free_nid_postfix(algorithm);
    free_nid_postfix(info->enc.enc);
    free_nid_postfix(info);
    free_nid_postfix(certificate);
    Require(allocations == baseline, "the real certificate fixtures are released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
        CheckRealCertificate();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "PEM_write_bio_X509 threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl PEM_write_bio_X509 tests passed");
    return 0;
}
