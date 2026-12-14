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

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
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

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "PEM_write_bio_X509 threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl PEM_write_bio_X509 tests passed");
    return 0;
}
