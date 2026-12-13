#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 BIO_vfree check failed at line %u\n", location.line());
    std::abort();
}

template <typename TCallback>
void RequireInvalidArgument(TCallback&& callback, std::source_location location = std::source_location::current()) {
    bool threw = false;
    try {
        callback();
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw, location);
}

void CheckReleasesAReference() {
    auto* bio = BIO_new_mem_buf_nid_postfix("abc", 3);
    Require(bio != nullptr);
    Require(bio->references == 1);
    bio->references = 2;

    BIO_vfree_nid_postfix(bio);
    Require(bio->references == 1);

    BIO_vfree_nid_postfix(bio);
}

void CheckAcceptsNull() {
    BIO_vfree_nid_postfix(nullptr);
}

void CheckDigestGuards(const char* name, std::uint32_t expectedSize, const unsigned char* expectedAbc, bool checkFinalizedState) {
    const auto* rawMd = EVP_get_digestbyname_nid_postfix(name);
    Require(rawMd != nullptr);
    const auto* md = static_cast<const LibreSsl3::DigestMethod*>(rawMd);
    auto* ctx = EVP_MD_CTX_new_nid_postfix();
    Require(ctx != nullptr);
    auto* evpCtx = reinterpret_cast<EvpMdContext*>(ctx);
    Require(EVP_DigestInit_nid_postfix(ctx, md) == 1);
    Require(EVP_DigestUpdate_nid_postfix(evpCtx, nullptr, 0) == 1);
    RequireInvalidArgument([&] { EVP_DigestUpdate_nid_postfix(evpCtx, nullptr, 1); });
    Require(EVP_DigestUpdate_nid_postfix(evpCtx, "abc", 3) == 1);
    std::array<unsigned char, 64> digest{};
    std::uint32_t digestLen = 0;
    Require(EVP_DigestFinal_ex_nid_postfix(evpCtx, digest.data(), &digestLen) == 1);
    Require(digestLen == expectedSize);
    if (expectedAbc) Require(std::memcmp(digest.data(), expectedAbc, expectedSize) == 0);
    if (checkFinalizedState) {
        RequireInvalidArgument([&] { md->update(ctx, "a", 1); });
        RequireInvalidArgument([&] { md->finalize(ctx, digest.data()); });
    }
    EVP_MD_CTX_free_nid_postfix(ctx);
}

void CheckExtraDigests() {
    static constexpr std::array<unsigned char, 20> Ripemd160Abc {
        0x8e, 0xb2, 0x08, 0xf7, 0xe0, 0x5d, 0x98, 0x7a, 0x9b, 0x04,
        0x4a, 0x8e, 0x98, 0xc6, 0xb0, 0x87, 0xf1, 0x5a, 0x0b, 0xfc,
    };
    static constexpr std::array<unsigned char, 32> Sha3_256Abc {
        0x3a, 0x98, 0x5d, 0xa7, 0x4f, 0xe2, 0x25, 0xb2, 0x04, 0x5c, 0x17, 0x2d, 0x6b, 0xd3, 0x90, 0xbd,
        0x85, 0x5f, 0x08, 0x6e, 0x3e, 0x9d, 0x52, 0x5b, 0x46, 0xbf, 0xe2, 0x45, 0x11, 0x43, 0x15, 0x32,
    };
    CheckDigestGuards("ripemd160", 20, Ripemd160Abc.data(), false);
    CheckDigestGuards("sha3-224", 28, nullptr, true);
    CheckDigestGuards("sha3-256", 32, Sha3_256Abc.data(), true);
    CheckDigestGuards("sha3-384", 48, nullptr, true);
    CheckDigestGuards("sha3-512", 64, nullptr, true);
}

}

namespace {

void* APS5_VABI HeapAllocate(std::size_t bytes) { return std::malloc(bytes); }
void APS5_VABI HeapFree(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

std::array<void*, 10> HeapApi() {
    return {reinterpret_cast<void*>(HeapAllocate), reinterpret_cast<void*>(HeapFree),
        reinterpret_cast<void*>(HeapCallocate), reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign)};
}

}

int main() {
    std::array<void*, 10> heapApi = HeapApi();
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    CheckAcceptsNull();
    CheckReleasesAReference();
    CheckExtraDigests();
    std::printf("libSceLibreSsl3 BIO_vfree tests passed\n");
    return 0;
}
