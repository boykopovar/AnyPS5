#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Pkcs7.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

struct ThrowingWrite {
    std::uintptr_t address = 0;
    std::size_t bytes = 0;
    bool armed = false;
    bool fired = false;
};

ThrowingWrite throwingWrite;

void ThrowingHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!throwingWrite.armed || throwingWrite.fired) return;
    if (address != throwingWrite.address || bytes != throwingWrite.bytes) return;
    throwingWrite.fired = true;
    throw std::runtime_error("host write hook");
}

struct ScopedThrowingWrite {
    ScopedThrowingWrite(std::uintptr_t address, std::size_t bytes) {
        throwingWrite = {address, bytes, true, false};
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ThrowingHostWriteHook);
    }
    ~ScopedThrowingWrite() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
        throwingWrite.armed = false;
    }
    ScopedThrowingWrite(const ScopedThrowingWrite&) = delete;
    ScopedThrowingWrite& operator=(const ScopedThrowingWrite&) = delete;
};

struct StraddlePages {
    std::size_t pageSize = HostPageSize();
    unsigned char* pages = nullptr;

    StraddlePages() {
#ifdef _WIN32
        pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(pages != nullptr, "straddle pages");
#else
        void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "straddle pages");
        pages = static_cast<unsigned char*>(mapped);
#endif
    }

    ~StraddlePages() {
#ifdef _WIN32
        static_cast<void>(VirtualFree(pages, 0, MEM_RELEASE));
#else
        static_cast<void>(munmap(pages, pageSize * 2));
#endif
    }

    StraddlePages(const StraddlePages&) = delete;
    StraddlePages& operator=(const StraddlePages&) = delete;

    void ProtectSecondReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(pages + pageSize, pageSize, PAGE_READONLY, &previous) != 0, "straddle protection");
#else
        Require(mprotect(pages + pageSize, pageSize, PROT_READ) == 0, "straddle protection");
#endif
    }

    unsigned char* SlotAddress() const { return pages + pageSize - 6; }
};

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

const std::vector<unsigned char> Certificate = {
    0x30, 0x82, 0x01, 0x7f, 0x30, 0x82, 0x01, 0x24, 0xa0, 0x03, 0x02, 0x01, 0x02, 0x02, 0x14, 0x45,
    0x67, 0xd5, 0x61, 0xd0, 0x9f, 0xa6, 0x82, 0x1f, 0x9d, 0x0b, 0x54, 0x75, 0xb8, 0x7d, 0x89, 0x09,
    0x0d, 0xa3, 0xde, 0x30, 0x0a, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x30,
    0x25, 0x31, 0x14, 0x30, 0x12, 0x06, 0x03, 0x55, 0x04, 0x03, 0x0c, 0x0b, 0x65, 0x78, 0x61, 0x6d,
    0x70, 0x6c, 0x65, 0x2e, 0x63, 0x6f, 0x6d, 0x31, 0x0d, 0x30, 0x0b, 0x06, 0x03, 0x55, 0x04, 0x0a,
    0x0c, 0x04, 0x54, 0x65, 0x73, 0x74, 0x30, 0x1e, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x31, 0x32, 0x36,
    0x31, 0x36, 0x31, 0x34, 0x33, 0x32, 0x5a, 0x17, 0x0d, 0x32, 0x36, 0x31, 0x31, 0x32, 0x37, 0x31,
    0x36, 0x31, 0x34, 0x33, 0x32, 0x5a, 0x30, 0x25, 0x31, 0x14, 0x30, 0x12, 0x06, 0x03, 0x55, 0x04,
    0x03, 0x0c, 0x0b, 0x65, 0x78, 0x61, 0x6d, 0x70, 0x6c, 0x65, 0x2e, 0x63, 0x6f, 0x6d, 0x31, 0x0d,
    0x30, 0x0b, 0x06, 0x03, 0x55, 0x04, 0x0a, 0x0c, 0x04, 0x54, 0x65, 0x73, 0x74, 0x30, 0x59, 0x30,
    0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce,
    0x3d, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00, 0x04, 0x67, 0x5b, 0x08, 0x22, 0x24, 0x58, 0x93, 0xfd,
    0xae, 0x53, 0xe4, 0xc7, 0x63, 0x98, 0x62, 0x11, 0x82, 0xcd, 0xb3, 0x92, 0x24, 0xd5, 0x38, 0xc5,
    0x22, 0x77, 0x1f, 0x9b, 0x9a, 0x18, 0x2d, 0xcf, 0xb2, 0xbd, 0xd1, 0x2e, 0xae, 0xf1, 0x2d, 0x83,
    0x89, 0xbb, 0x78, 0x35, 0xd5, 0xd1, 0x4a, 0xbb, 0x2d, 0x39, 0x48, 0xb3, 0x77, 0xdd, 0x93, 0xea,
    0xab, 0x4d, 0x91, 0x7f, 0xbb, 0x4e, 0x9a, 0x78, 0xa3, 0x32, 0x30, 0x30, 0x30, 0x1d, 0x06, 0x03,
    0x55, 0x1d, 0x0e, 0x04, 0x16, 0x04, 0x14, 0x39, 0x0a, 0x4a, 0x26, 0x60, 0x78, 0x74, 0x60, 0x3a,
    0x57, 0xb6, 0xc0, 0x17, 0x00, 0xd6, 0xab, 0xb0, 0x28, 0x7b, 0x98, 0x30, 0x0f, 0x06, 0x03, 0x55,
    0x1d, 0x13, 0x01, 0x01, 0xff, 0x04, 0x05, 0x30, 0x03, 0x01, 0x01, 0xff, 0x30, 0x0a, 0x06, 0x08,
    0x2a, 0x86, 0x48, 0xce, 0x3d, 0x04, 0x03, 0x02, 0x03, 0x49, 0x00, 0x30, 0x46, 0x02, 0x21, 0x00,
    0xfd, 0x59, 0x59, 0x5d, 0x44, 0xdd, 0x47, 0x68, 0x63, 0xf9, 0x1f, 0x0d, 0x29, 0xb4, 0x68, 0x83,
    0x51, 0xee, 0x67, 0x72, 0x46, 0xe7, 0x43, 0x1d, 0x81, 0xc9, 0xff, 0xea, 0x2e, 0xaf, 0x98, 0x14,
    0x02, 0x21, 0x00, 0x9f, 0x62, 0xf7, 0xd9, 0x5e, 0x87, 0x2e, 0xc0, 0xd2, 0xdc, 0x93, 0x4a, 0x6f,
    0x83, 0x2c, 0x22, 0x60, 0x25, 0xab, 0x70, 0xe9, 0x07, 0xa4, 0x18, 0x62, 0xa0, 0x97, 0x37, 0x46,
    0xe4, 0x38, 0x6e,
};

LibreSsl3Certificate* Decode(const std::vector<unsigned char>& der) {
    LibreSsl::Bio* bio = BIO_new_mem_buf_nid_postfix(der.data(), static_cast<int>(der.size()));
    if (!bio) return nullptr;
    LibreSsl3Certificate* certificate = d2i_X509_bio_nid_postfix(bio, nullptr);
    BIO_free_nid_postfix(bio);
    return certificate;
}

std::vector<unsigned char> Encode(const LibreSsl3Certificate* certificate) {
    unsigned char* encoded = nullptr;
    const int length = i2d_X509_nid_postfix(certificate, &encoded);
    if (length <= 0 || encoded == nullptr) return {};
    std::vector<unsigned char> bytes(encoded, encoded + length);
    free_nid_postfix(encoded);
    return bytes;
}

void Run() {
    const long baseline = allocations;
    LibreSsl3Certificate* certificate = Decode(Certificate);
    Require(certificate != nullptr, "the certificate is decoded");
    Require(certificate->certInfo != nullptr, "the certificate info is decoded");
    Require(certificate->certInfo->serialNumber != nullptr, "the serial number is decoded");
    Require(certificate->certInfo->issuer != nullptr && certificate->certInfo->subject != nullptr, "the names are decoded");
    FreeCertificate_nid_no_patch(certificate);
    Require(allocations == baseline, "the decoded certificate is released");

    LibreSsl3Certificate* first = Decode(Certificate);
    Require(first != nullptr, "the certificate decodes again");
    LibreSsl::Bio* bio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(bio != nullptr, "bio");
    LibreSsl3Certificate* replaced = nullptr;
    Require(d2i_X509_bio_nid_postfix(bio, &replaced) != nullptr, "the output receives the certificate");
    BIO_free_nid_postfix(bio);
    Require(replaced != nullptr && replaced != first, "a new certificate is returned");
    FreeCertificate_nid_no_patch(first);
    FreeCertificate_nid_no_patch(replaced);
    Require(allocations == baseline, "both certificates are released");

    LibreSsl3Certificate* roundTrip = Decode(Certificate);
    Require(roundTrip != nullptr, "the certificate decodes for the re-encoding");
    Require(Encode(roundTrip) == Certificate, "the re-encoded certificate matches the input");
    FreeCertificate_nid_no_patch(roundTrip);
    Require(allocations == baseline, "the re-encoded certificate is released");

    LibreSsl3Certificate* shared = Decode(Certificate);
    Require(shared != nullptr, "the certificate decodes for the replacement");
    Require(X509_up_ref_nid_postfix(reinterpret_cast<LibreSsl3X509*>(shared)) == 1, "a second reference");
    LibreSsl::Bio* again = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(again != nullptr, "bio");
    LibreSsl3Certificate* slot = shared;
    Require(d2i_X509_bio_nid_postfix(again, &slot) != nullptr && slot != shared, "the output is replaced");
    BIO_free_nid_postfix(again);
    Require(Encode(shared) == Certificate, "the referenced certificate survives the replacement");
    again = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(again != nullptr, "bio");
    Require(d2i_X509_bio_nid_postfix(again, &slot) != nullptr, "the sole reference is replaced");
    BIO_free_nid_postfix(again);
    FreeCertificate_nid_no_patch(slot);
    FreeCertificate_nid_no_patch(shared);
    Require(allocations == baseline, "replaced certificates are released");

    std::vector<unsigned char> truncated(Certificate.begin(), Certificate.end() - 1);
    Require(Decode(truncated) == nullptr, "a truncated certificate fails");
    Require(Decode(std::vector<unsigned char>{0x30, 0x00}) == nullptr, "an empty sequence fails");
    Require(allocations == baseline, "failures leave nothing allocated");

    LibreSsl3Certificate* held = Decode(Certificate);
    Require(held != nullptr, "the certificate decodes for the failed replacement");
    Require(X509_up_ref_nid_postfix(reinterpret_cast<LibreSsl3X509*>(held)) == 1, "a second reference");
    const std::vector<unsigned char> empty{0x30, 0x00};
    LibreSsl::Bio* malformed = BIO_new_mem_buf_nid_postfix(empty.data(), static_cast<int>(empty.size()));
    Require(malformed != nullptr, "bio");
    LibreSsl3Certificate* target = held;
    Require(d2i_X509_bio_nid_postfix(malformed, &target) == nullptr, "a malformed certificate fails");
    BIO_free_nid_postfix(malformed);
    Require(target == nullptr, "a failed decode clears the output");
    Require(reinterpret_cast<LibreSsl3X509*>(held)->references == 1, "a failed decode drops the output's reference");
    Require(Encode(held) == Certificate, "the certificate held elsewhere survives the failed decode");
    target = held;
    malformed = BIO_new_mem_buf_nid_postfix(empty.data(), static_cast<int>(empty.size()));
    Require(malformed != nullptr, "bio");
    Require(d2i_X509_bio_nid_postfix(malformed, &target) == nullptr && target == nullptr, "the sole reference is released");
    BIO_free_nid_postfix(malformed);
    Require(allocations == baseline, "a failed decode frees the last reference");

    LibreSsl3Certificate* kept = Decode(Certificate);
    Require(kept != nullptr, "the certificate decodes for the short read");
    const std::vector<unsigned char> shortRead(Certificate.begin(), Certificate.begin() + 10);
    LibreSsl::Bio* partial = BIO_new_mem_buf_nid_postfix(shortRead.data(), static_cast<int>(shortRead.size()));
    Require(partial != nullptr, "bio");
    target = kept;
    Require(d2i_X509_bio_nid_postfix(partial, &target) == nullptr, "a short read fails");
    BIO_free_nid_postfix(partial);
    Require(target == kept && reinterpret_cast<LibreSsl3X509*>(kept)->references == 1, "a failed read leaves the output");
    FreeCertificate_nid_no_patch(kept);
    Require(allocations == baseline, "the kept certificate is released");

    LibreSsl::Bio* guarded = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(guarded != nullptr, "bio for the guarded output");
    bool threw = false;
    try {
        d2i_X509_bio_nid_postfix(guarded, reinterpret_cast<LibreSsl3Certificate**>(std::uintptr_t{0x10}));
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, "an unreadable output pointer is accepted");
    BIO_free_nid_postfix(guarded);
    Require(allocations == baseline, "an unreadable output pointer leaves nothing allocated");

    LibreSsl::Bio* invalid = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(invalid != nullptr, "bio for the invalid previous certificate");
    auto* const bogus = reinterpret_cast<LibreSsl3Certificate*>(std::uintptr_t{0x10});
    LibreSsl3Certificate* bogusSlot = bogus;
    bool rejectedInvalid = false;
    try {
        d2i_X509_bio_nid_postfix(invalid, &bogusSlot);
    } catch (const std::invalid_argument&) {
        rejectedInvalid = true;
    }
    BIO_free_nid_postfix(invalid);
    Require(rejectedInvalid && bogusSlot == bogus, "an invalid previous certificate leaves the slot unchanged");
    Require(allocations == baseline, "an invalid previous certificate leaves nothing allocated");

    LibreSsl3Certificate* readOnlyHeld = Decode(Certificate);
    Require(readOnlyHeld != nullptr, "the certificate decodes for the read-only slot");
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr, "read-only slot page");
    std::memcpy(page, &readOnlyHeld, sizeof(readOnlyHeld));
    DWORD previous = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &previous) != 0, "read-only slot protection");
#else
    void* mapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED, "read-only slot page");
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, &readOnlyHeld, sizeof(readOnlyHeld));
    Require(mprotect(page, pageSize, PROT_READ) == 0, "read-only slot protection");
#endif
    auto* const readOnlySlot = reinterpret_cast<LibreSsl3Certificate**>(page);
    LibreSsl::Bio* readOnly = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(readOnly != nullptr, "bio for the read-only slot");
    bool rejectedReadOnly = false;
    try {
        d2i_X509_bio_nid_postfix(readOnly, readOnlySlot);
    } catch (const std::exception&) {
        rejectedReadOnly = true;
    }
    BIO_free_nid_postfix(readOnly);
    Require(rejectedReadOnly, "a read-only output slot is rejected");
    Require(*readOnlySlot == readOnlyHeld && reinterpret_cast<LibreSsl3X509*>(readOnlyHeld)->references == 1,
            "the read-only slot keeps its certificate reference");
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0, "read-only slot page release");
#else
    Require(munmap(page, pageSize) == 0, "read-only slot page release");
#endif
    FreeCertificate_nid_no_patch(readOnlyHeld);
    Require(allocations == baseline, "the read-only slot certificate is released");

#ifdef _WIN32
    auto* emptyPage = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(emptyPage != nullptr, "read-only empty slot page");
    DWORD emptyPrevious = 0;
    Require(VirtualProtect(emptyPage, pageSize, PAGE_READONLY, &emptyPrevious) != 0, "read-only empty slot protection");
#else
    void* emptyMapped = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(emptyMapped != MAP_FAILED, "read-only empty slot page");
    auto* emptyPage = static_cast<unsigned char*>(emptyMapped);
    Require(mprotect(emptyPage, pageSize, PROT_READ) == 0, "read-only empty slot protection");
#endif
    auto* const emptySlot = reinterpret_cast<LibreSsl3Certificate**>(emptyPage);
    LibreSsl::Bio* emptyBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(emptyBio != nullptr, "bio for the read-only empty slot");
    bool rejectedPublication = false;
    try {
        d2i_X509_bio_nid_postfix(emptyBio, emptySlot);
    } catch (const std::exception&) {
        rejectedPublication = true;
    }
    BIO_free_nid_postfix(emptyBio);
    Require(rejectedPublication && *emptySlot == nullptr, "a read-only empty slot is rejected before decoding");
    Require(allocations == baseline, "a read-only empty slot allocates nothing");
#ifdef _WIN32
    Require(VirtualFree(emptyPage, 0, MEM_RELEASE) != 0, "read-only empty slot page release");
#else
    Require(munmap(emptyPage, pageSize) == 0, "read-only empty slot page release");
#endif

    LibreSsl3Certificate* throwingSlot = nullptr;
    LibreSsl::Bio* throwingBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
    Require(throwingBio != nullptr, "bio for the throwing publication");
    bool threwDuringPublication = false;
    try {
        ScopedThrowingWrite hook{reinterpret_cast<std::uintptr_t>(&throwingSlot), sizeof(throwingSlot)};
        d2i_X509_bio_nid_postfix(throwingBio, &throwingSlot);
    } catch (const std::runtime_error&) {
        threwDuringPublication = true;
    }
    BIO_free_nid_postfix(throwingBio);
    Require(threwDuringPublication && throwingSlot == nullptr, "a throwing publication is rejected and leaves the slot empty");
    Require(allocations == baseline, "a throwing publication releases the decoded certificate");

    {
        LibreSsl3Certificate* overlapHeld = Decode(Certificate);
        Require(overlapHeld != nullptr, "the certificate decodes for the overlapping slot");
        auto* const overlap = reinterpret_cast<LibreSsl3X509*>(overlapHeld);
        const std::int32_t savedValid = overlap->valid;
        std::memcpy(reinterpret_cast<unsigned char*>(overlapHeld) + 24, &overlapHeld, sizeof(overlapHeld));
        LibreSsl::Bio* overlapBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
        Require(overlapBio != nullptr, "bio for the overlapping slot");
        bool rejectedOverlap = false;
        try {
            d2i_X509_bio_nid_postfix(
                overlapBio, reinterpret_cast<LibreSsl3Certificate**>(reinterpret_cast<unsigned char*>(overlapHeld) + 24));
        } catch (const std::invalid_argument&) {
            rejectedOverlap = true;
        }
        BIO_free_nid_postfix(overlapBio);
        Require(rejectedOverlap, "an output slot overlapping the reference count is rejected");
        overlap->valid = savedValid;
        overlap->references = 1;
        FreeCertificate_nid_no_patch(overlapHeld);
        Require(allocations == baseline, "the overlapping slot certificate is released");
    }

    {
        StraddlePages straddle;
        auto* const straddleSlot = reinterpret_cast<LibreSsl3Certificate**>(straddle.SlotAddress());
        LibreSsl::Bio* straddleBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
        Require(straddleBio != nullptr, "bio for the writable straddling slot");
        bool accepted = false;
        LibreSsl3Certificate* straddleResult = nullptr;
        try {
            straddleResult = d2i_X509_bio_nid_postfix(straddleBio, straddleSlot);
            accepted = true;
        } catch (const std::exception&) {
            accepted = false;
        }
        BIO_free_nid_postfix(straddleBio);
        LibreSsl3Certificate* slotValue = nullptr;
        std::memcpy(&slotValue, straddle.SlotAddress(), sizeof(slotValue));
        Require(accepted && straddleResult != nullptr && slotValue == straddleResult,
                "a slot spanning two writable pages receives the certificate");
        FreeCertificate_nid_no_patch(straddleResult);
        Require(allocations == baseline, "a slot spanning two writable pages releases the certificate");
    }

    {
        StraddlePages straddle;
        auto* const straddleSlot = reinterpret_cast<LibreSsl3Certificate**>(straddle.SlotAddress());
        straddle.ProtectSecondReadOnly();
        LibreSsl::Bio* straddleBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
        Require(straddleBio != nullptr, "bio for the straddling slot");
        bool rejectedStraddle = false;
        try {
            d2i_X509_bio_nid_postfix(straddleBio, straddleSlot);
        } catch (const std::invalid_argument&) {
            rejectedStraddle = true;
        }
        BIO_free_nid_postfix(straddleBio);
        Require(rejectedStraddle, "a partially writable output slot is rejected");
        std::uintptr_t slotValue = 1;
        std::memcpy(&slotValue, straddle.SlotAddress(), sizeof(slotValue));
        Require(slotValue == 0, "a partially writable output slot is not written");
        Require(allocations == baseline, "a partially writable output slot allocates nothing");
    }

    {
        LibreSsl3Certificate* straddleHeld = Decode(Certificate);
        Require(straddleHeld != nullptr, "the certificate decodes for the occupied straddling slot");
        StraddlePages straddle;
        std::memcpy(straddle.SlotAddress(), &straddleHeld, sizeof(straddleHeld));
        straddle.ProtectSecondReadOnly();
        LibreSsl::Bio* straddleBio = BIO_new_mem_buf_nid_postfix(Certificate.data(), static_cast<int>(Certificate.size()));
        Require(straddleBio != nullptr, "bio for the occupied straddling slot");
        bool rejectedStraddle = false;
        try {
            d2i_X509_bio_nid_postfix(straddleBio, reinterpret_cast<LibreSsl3Certificate**>(straddle.SlotAddress()));
        } catch (const std::invalid_argument&) {
            rejectedStraddle = true;
        }
        BIO_free_nid_postfix(straddleBio);
        Require(rejectedStraddle, "a partially writable occupied output slot is rejected");
        LibreSsl3Certificate* slotValue = nullptr;
        std::memcpy(&slotValue, straddle.SlotAddress(), sizeof(slotValue));
        Require(slotValue == straddleHeld && reinterpret_cast<LibreSsl3X509*>(straddleHeld)->references == 1,
                "a partially writable occupied slot keeps its certificate reference");
        FreeCertificate_nid_no_patch(straddleHeld);
        Require(allocations == baseline, "the straddling slot certificate is released");
    }
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "d2i_X509_bio threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl3 d2i_X509_bio tests passed");
    return 0;
}
